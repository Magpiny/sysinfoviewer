#include "telemetry.hpp"

#include "utils.hpp"

#include <alsa/asoundlib.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <limits.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <wx/display.h>
#include <wx/tokenzr.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_set>

namespace sysmon::telemetry {

namespace fs = std::filesystem;

namespace {

bool ParseProcStatLine(const std::string &line, unsigned long long &idle_all,
                       unsigned long long &total_all) {
    std::istringstream iss(line);
    std::string label;
    unsigned long long user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0,
                       steal = 0;
    if (!(iss >> label >> user >> nice >> sys >> idle)) {
        return false;
    }
    iss >> iowait >> irq >> softirq >> steal;
    idle_all = idle + iowait;
    total_all = user + nice + sys + idle + iowait + irq + softirq + steal;
    return true;
}

std::string FindRootMountSource() {
    std::ifstream mounts("/proc/mounts");
    std::string line;
    while (std::getline(mounts, line)) {
        std::istringstream iss(line);
        std::string source, target;
        iss >> source >> target;
        if (target == "/") {
            return source;
        }
    }
    return {};
}

std::string ResolveParentDiskName(const std::string &leaf_dev) {
    const std::string sys_path = "/sys/class/block/" + leaf_dev;
    char resolved[PATH_MAX] = {};
    if (realpath(sys_path.c_str(), resolved) == nullptr) {
        return leaf_dev;
    }
    const std::string real_path(resolved);
    if (fs::exists(real_path + "/partition")) {
        const std::size_t last_slash = real_path.find_last_of('/');
        if (last_slash != std::string::npos) {
            const std::string parent = real_path.substr(0, last_slash);
            const std::size_t parent_slash = parent.find_last_of('/');
            if (parent_slash != std::string::npos) {
                return parent.substr(parent_slash + 1);
            }
        }
    }
    return leaf_dev;
}

std::map<wxString, wxString> ParseLsblkLine(const wxString &line) {
    std::map<wxString, wxString> result;
    std::size_t pos = 0;
    while (pos < line.length()) {
        const std::size_t eq = line.find('=', pos);
        if (eq == wxString::npos) {
            break;
        }
        wxString key = line.substr(pos, eq - pos).Trim(true).Trim(false);
        if (eq + 1 < line.length() && line[eq + 1] == '"') {
            const std::size_t end_q = line.find('"', eq + 2);
            if (end_q == wxString::npos) {
                break;
            }
            wxString val = line.substr(eq + 2, end_q - (eq + 2));
            val.Replace("\\x0a", "\n");
            result[key] = val;
            pos = end_q + 1;
        } else {
            std::size_t sp = line.find(' ', eq + 1);
            if (sp == wxString::npos) {
                sp = line.length();
            }
            result[key] = line.substr(eq + 1, sp - (eq + 1));
            pos = sp + 1;
        }
        while (pos < line.length() && (line[pos] == ' ' || line[pos] == '\t')) {
            ++pos;
        }
    }
    return result;
}

bool GetEdidFromDrm(std::vector<unsigned char> &edid_data) {
    for (int i = 0; i < 8; ++i) {
        const std::string path = "/dev/dri/card" + std::to_string(i);
        const int fd = open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        drmModeRes *res = drmModeGetResources(fd);
        if (!res) {
            close(fd);
            continue;
        }
        bool found = false;
        for (int j = 0; j < res->count_connectors && !found; ++j) {
            drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[j]);
            if (!conn) {
                continue;
            }
            if (conn->connection == DRM_MODE_CONNECTED) {
                for (int k = 0; k < conn->count_props && !found; ++k) {
                    drmModePropertyRes *prop = drmModeGetProperty(fd, conn->props[k]);
                    if (!prop) {
                        continue;
                    }
                    if (std::strcmp(prop->name, "EDID") == 0) {
                        drmModePropertyBlobRes *blob =
                            drmModeGetPropertyBlob(fd, conn->prop_values[k]);
                        if (blob && blob->length >= 128) {
                            const auto *bytes = static_cast<const unsigned char *>(blob->data);
                            edid_data.assign(bytes, bytes + blob->length);
                            found = true;
                        }
                        if (blob) {
                            drmModeFreePropertyBlob(blob);
                        }
                    }
                    drmModeFreeProperty(prop);
                }
            }
            drmModeFreeConnector(conn);
        }
        drmModeFreeResources(res);
        close(fd);
        if (found) {
            return true;
        }
    }
    return false;
}

}  // namespace

// ============================================================================
// CPU Sampler
// ============================================================================
CpuSnapshot CpuSampler::Sample() {
    CpuSnapshot snap;

    // Static + frequency info from /proc/cpuinfo
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::string line;
    int threads = 0;
    int cores_per_pkg = 0;
    double mhz_sum = 0.0;
    int mhz_count = 0;
    while (std::getline(cpuinfo, line)) {
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string key = utils::Trim(std::string_view(line).substr(0, colon));
        const std::string val = utils::Trim(std::string_view(line).substr(colon + 1));
        if (key == "processor") {
            ++threads;
        } else if (key == "cpu cores" && cores_per_pkg == 0) {
            try {
                cores_per_pkg = std::stoi(val);
            } catch (...) {
            }
        } else if (key == "cpu MHz") {
            try {
                mhz_sum += std::stod(val);
                ++mhz_count;
            } catch (...) {
            }
        } else if (key == "model name" && snap.model_name.empty()) {
            snap.model_name = val;
        } else if (key == "vendor_id" && snap.vendor_id.empty()) {
            snap.vendor_id = val;
        }
    }
    snap.logical_threads = std::max(1, threads);
    snap.physical_cores = cores_per_pkg > 0 ? cores_per_pkg : snap.logical_threads;
    snap.avg_mhz = mhz_count > 0 ? (mhz_sum / mhz_count) : 0.0;

    struct utsname uts{};
    if (uname(&uts) == 0) {
        snap.architecture = uts.machine;
    }

    // Load average
    const std::string load_raw = utils::ReadFirstLine("/proc/loadavg");
    if (!load_raw.empty()) {
        std::istringstream iss(load_raw);
        std::string l1, l5, l15;
        if (iss >> l1 >> l5 >> l15) {
            snap.load_avg = l1 + " / " + l5 + " / " + l15;
        }
    }

    // Utilization from /proc/stat
    std::ifstream stat_file("/proc/stat");
    std::vector<CoreTicks> cur_cores;
    CoreTicks cur_total{};
    while (std::getline(stat_file, line)) {
        if (line.rfind("cpu ", 0) == 0) {
            ParseProcStatLine(line, cur_total.idle, cur_total.total);
        } else if (line.rfind("cpu", 0) == 0 && line.size() > 3 && std::isdigit(line[3])) {
            CoreTicks ct{};
            if (ParseProcStatLine(line, ct.idle, ct.total)) {
                cur_cores.push_back(ct);
            }
        }
    }

    if (m_initialized) {
        const unsigned long long d_total =
            cur_total.total > m_prev_total.total ? (cur_total.total - m_prev_total.total) : 0ULL;
        const unsigned long long d_idle =
            cur_total.idle > m_prev_total.idle ? (cur_total.idle - m_prev_total.idle) : 0ULL;
        if (d_total > 0) {
            snap.total_usage_pct =
                std::clamp(100.0 * static_cast<double>(d_total - d_idle) / d_total, 0.0, 100.0);
        }

        snap.per_core_pct.resize(cur_cores.size(), 0.0);
        for (std::size_t i = 0; i < cur_cores.size() && i < m_prev_cores.size(); ++i) {
            const unsigned long long dt = cur_cores[i].total > m_prev_cores[i].total
                                              ? (cur_cores[i].total - m_prev_cores[i].total)
                                              : 0ULL;
            const unsigned long long di = cur_cores[i].idle > m_prev_cores[i].idle
                                              ? (cur_cores[i].idle - m_prev_cores[i].idle)
                                              : 0ULL;
            if (dt > 0) {
                snap.per_core_pct[i] =
                    std::clamp(100.0 * static_cast<double>(dt - di) / dt, 0.0, 100.0);
            }
        }
    } else {
        snap.per_core_pct.assign(cur_cores.size(), 0.0);
        m_initialized = true;
    }

    m_prev_total = cur_total;
    m_prev_cores = std::move(cur_cores);
    return snap;
}

// ============================================================================
// Memory (/proc/meminfo)
// ============================================================================
MemorySnapshot ReadMemorySnapshot() {
    MemorySnapshot snap;
    std::ifstream meminfo("/proc/meminfo");
    std::string line;
    std::uint64_t mem_total_kb = 0, mem_free_kb = 0, mem_avail_kb = 0;
    std::uint64_t buffers_kb = 0, cached_kb = 0, sreclaim_kb = 0;
    std::uint64_t swap_total_kb = 0, swap_free_kb = 0;

    while (std::getline(meminfo, line)) {
        std::istringstream iss(line);
        std::string key;
        std::uint64_t val = 0;
        if (!(iss >> key >> val)) {
            continue;
        }
        if (key == "MemTotal:") {
            mem_total_kb = val;
        } else if (key == "MemFree:") {
            mem_free_kb = val;
        } else if (key == "MemAvailable:") {
            mem_avail_kb = val;
        } else if (key == "Buffers:") {
            buffers_kb = val;
        } else if (key == "Cached:") {
            cached_kb = val;
        } else if (key == "SReclaimable:") {
            sreclaim_kb = val;
        } else if (key == "SwapTotal:") {
            swap_total_kb = val;
        } else if (key == "SwapFree:") {
            swap_free_kb = val;
        }
    }

    snap.total_bytes = mem_total_kb * 1024ULL;
    snap.free_bytes = mem_free_kb * 1024ULL;
    snap.available_bytes = mem_avail_kb > 0 ? (mem_avail_kb * 1024ULL) : snap.free_bytes;
    snap.cached_bytes = (buffers_kb + cached_kb + sreclaim_kb) * 1024ULL;
    snap.used_bytes = snap.total_bytes > snap.available_bytes
                          ? (snap.total_bytes - snap.available_bytes)
                          : 0ULL;
    snap.swap_total_bytes = swap_total_kb * 1024ULL;
    snap.swap_used_bytes =
        swap_total_kb > swap_free_kb ? ((swap_total_kb - swap_free_kb) * 1024ULL) : 0ULL;
    if (snap.total_bytes > 0) {
        snap.used_pct =
            100.0 * static_cast<double>(snap.used_bytes) / static_cast<double>(snap.total_bytes);
    }
    return snap;
}

// ============================================================================
// Primary Disk
// ============================================================================
PrimaryDiskSnapshot ReadPrimaryDiskSnapshot() {
    PrimaryDiskSnapshot snap;
    const std::string mount_src = FindRootMountSource();
    if (!mount_src.empty()) {
        std::string leaf = mount_src;
        if (leaf.rfind("/dev/", 0) == 0) {
            leaf = leaf.substr(5);
        }
        snap.disk_name = ResolveParentDiskName(leaf);
    }

    // Prefer whole-disk telemetry across all partitions/subvolumes on the primary physical drive
    const auto drives = ReadStorageDevices();
    const StorageDeviceInfo *chosen = nullptr;
    for (const auto &d : drives) {
        if (!snap.disk_name.empty() && d.name == snap.disk_name) {
            chosen = &d;
            break;
        }
    }
    if (!chosen) {
        for (const auto &d : drives) {
            if (std::find(d.mount_points.begin(), d.mount_points.end(), "/") !=
                d.mount_points.end()) {
                chosen = &d;
                break;
            }
        }
    }
    if (!chosen && !drives.empty()) {
        chosen = &drives.front();
    }

    if (chosen && chosen->total_bytes > 0) {
        snap.disk_name = chosen->name;
        snap.vendor = chosen->vendor;
        snap.model = chosen->model;
        snap.capacity_bytes = chosen->total_bytes;
        snap.used_bytes = chosen->used_bytes;
        snap.free_bytes = chosen->free_bytes;
        snap.used_pct = chosen->used_pct;
        return snap;
    }

    // Fallback: sysfs + root statvfs (e.g. minimal containers without lsblk disks)
    if (!snap.disk_name.empty()) {
        const std::string base = "/sys/block/" + snap.disk_name;
        snap.vendor = utils::ReadFirstLine(base + "/device/vendor");
        snap.model = utils::ReadFirstLine(base + "/device/model");
        if (snap.model.empty()) {
            snap.model = snap.disk_name;
        }
        const std::string size_str = utils::ReadFirstLine(base + "/size");
        if (!size_str.empty()) {
            try {
                snap.capacity_bytes = std::stoull(size_str) * 512ULL;
            } catch (...) {
            }
        }
    }

    struct statvfs st{};
    if (statvfs("/", &st) == 0) {
        const std::uint64_t fs_total = static_cast<std::uint64_t>(st.f_blocks) * st.f_frsize;
        const std::uint64_t fs_free = static_cast<std::uint64_t>(st.f_bfree) * st.f_frsize;
        snap.used_bytes = fs_total > fs_free ? (fs_total - fs_free) : 0ULL;
        if (snap.capacity_bytes < fs_total) {
            snap.capacity_bytes = fs_total;
        }
    }
    snap.free_bytes =
        snap.capacity_bytes > snap.used_bytes ? (snap.capacity_bytes - snap.used_bytes) : 0ULL;
    if (snap.capacity_bytes > 0) {
        snap.used_pct =
            100.0 * static_cast<double>(snap.used_bytes) / static_cast<double>(snap.capacity_bytes);
    }
    return snap;
}

// ============================================================================
// OS Information
// ============================================================================
OsSnapshot ReadOsSnapshot() {
    OsSnapshot snap;
    auto strip_quotes = [](std::string val) {
        val = utils::Trim(val);
        if (val.size() >= 2 && ((val.front() == '"' && val.back() == '"') ||
                                (val.front() == '\'' && val.back() == '\''))) {
            val = val.substr(1, val.size() - 2);
        }
        return val;
    };

    std::ifstream osrel("/etc/os-release");
    std::string line;
    while (std::getline(osrel, line)) {
        if (line.rfind("PRETTY_NAME=", 0) == 0) {
            snap.distro_name = strip_quotes(line.substr(12));
        } else if (line.rfind("ID=", 0) == 0) {
            snap.os_id = strip_quotes(line.substr(3));
        } else if (line.rfind("ID_LIKE=", 0) == 0) {
            snap.os_id_like = strip_quotes(line.substr(8));
        } else if (line.rfind("LOGO=", 0) == 0) {
            snap.os_logo = strip_quotes(line.substr(5));
        }
    }
    if (snap.distro_name.empty()) {
        snap.distro_name = "Linux";
    }

    struct utsname uts{};
    if (uname(&uts) == 0) {
        snap.kernel_release = std::string(uts.sysname) + " " + uts.release;
        snap.architecture = uts.machine;
        snap.hostname = uts.nodename;
    }

    for (const char *var : {"XDG_CURRENT_DESKTOP", "DESKTOP_SESSION", "GDMSESSION"}) {
        if (const char *val = std::getenv(var); val && val[0] != '\0') {
            snap.desktop_env = val;
            break;
        }
    }
    if (snap.desktop_env.empty()) {
        snap.desktop_env = "Unknown";
    }

    if (const char *u = std::getenv("USER"); u && u[0] != '\0') {
        snap.username = u;
    } else {
        snap.username = "unknown";
    }

    struct sysinfo si{};
    if (sysinfo(&si) == 0) {
        snap.uptime_seconds = si.uptime;
    }
    return snap;
}

// ============================================================================
// Battery + UPower
// ============================================================================
BatterySnapshot ReadBatterySnapshot(bool query_upower) {
    BatterySnapshot snap;
    const std::string base = "/sys/class/power_supply/";
    for (const char *cand : {"BAT0", "BAT1", "battery", "BATT"}) {
        const std::string path = base + cand + "/";
        if (fs::exists(path) && utils::ReadFirstLine(path + "type") == "Battery") {
            snap.present = true;
            snap.sysfs_path = path;
            break;
        }
    }
    if (!snap.present) {
        return snap;
    }

    auto read_dbl = [&](const std::string &name) -> double {
        const std::string s = utils::ReadFirstLine(snap.sysfs_path + name);
        if (s.empty()) {
            return 0.0;
        }
        try {
            return std::stod(s);
        } catch (...) {
            return 0.0;
        }
    };

    snap.state = utils::ReadFirstLine(snap.sysfs_path + "status");
    if (snap.state.empty()) {
        snap.state = "Unknown";
    }
    snap.technology = utils::ReadFirstLine(snap.sysfs_path + "technology");
    snap.capacity_level = utils::ReadFirstLine(snap.sysfs_path + "capacity_level");
    snap.percentage = static_cast<int>(read_dbl("capacity"));
    snap.cycle_count = static_cast<int>(read_dbl("cycle_count"));
    snap.voltage_v = read_dbl("voltage_now") / 1e6;
    snap.voltage_min_design_v = read_dbl("voltage_min_design") / 1e6;

    const double e_now = read_dbl("energy_now");
    if (e_now > 0.0) {
        snap.energy_now_wh = e_now / 1e6;
        snap.energy_full_wh = read_dbl("energy_full") / 1e6;
        snap.energy_design_wh = read_dbl("energy_full_design") / 1e6;
    } else {
        const double v = snap.voltage_v > 0.0 ? snap.voltage_v : 11.1;
        snap.energy_now_wh = (read_dbl("charge_now") / 1e6) * v;
        snap.energy_full_wh = (read_dbl("charge_full") / 1e6) * v;
        snap.energy_design_wh = (read_dbl("charge_full_design") / 1e6) * v;
    }

    const double p_now = read_dbl("power_now");
    if (p_now > 0.0) {
        snap.power_rate_w = p_now / 1e6;
    } else {
        snap.power_rate_w = (read_dbl("current_now") / 1e6) * snap.voltage_v;
    }

    if (snap.energy_design_wh > 0.0) {
        snap.health_pct =
            static_cast<int>(std::round((snap.energy_full_wh / snap.energy_design_wh) * 100.0));
    }

    if (snap.power_rate_w > 0.01) {
        const double hours = (snap.state == "Charging")
                                 ? (snap.energy_full_wh - snap.energy_now_wh) / snap.power_rate_w
                                 : snap.energy_now_wh / snap.power_rate_w;
        if (hours > 0.0 && hours < 200.0) {
            const int h = static_cast<int>(hours);
            const int m = static_cast<int>((hours - h) * 60.0);
            snap.time_remaining = wxString::Format("%d h %02d min", h, m).ToStdString();
        }
    }

    if (query_upower) {
        wxArrayString devs;
        if (utils::RunCommand("upower -e", devs) == 0) {
            wxString bat_dev;
            for (const auto &d : devs) {
                if (d.Contains("BAT") || d.Contains("battery")) {
                    bat_dev = d;
                    break;
                }
            }
            wxArrayString info;
            if (!bat_dev.IsEmpty() && utils::RunCommand("upower -i " + bat_dev, info) == 0) {
                auto extract = [&](const wxString &key) -> std::string {
                    for (const auto &l : info) {
                        const int idx = l.Find(key);
                        if (idx != wxNOT_FOUND) {
                            return l.Mid(idx + key.Len()).Trim(false).Trim().ToStdString();
                        }
                    }
                    return {};
                };
                if (auto v = extract("vendor:"); !v.empty()) {
                    snap.vendor = v;
                }
                if (auto m = extract("model:"); !m.empty()) {
                    snap.model = m;
                }
                if (auto s = extract("serial:"); !s.empty()) {
                    snap.serial = s;
                }
                auto t = extract("time to empty:");
                if (t.empty()) {
                    t = extract("time to full:");
                }
                if (!t.empty()) {
                    snap.time_remaining = t;
                }
            }
        }
    }
    return snap;
}

// ============================================================================
// Processes
// ============================================================================
std::vector<ProcessInfo> ReadProcessList() {
    std::vector<ProcessInfo> list;
    wxArrayString output;
    (void)utils::RunCommand("ps -eo pid,user,pcpu,pmem,rss,time,comm,args --sort=-pcpu", output);
    for (std::size_t i = 1; i < output.GetCount(); ++i) {
        wxStringTokenizer tok(output[i], " ", wxTOKEN_STRTOK);
        wxArrayString fields;
        while (tok.HasMoreTokens()) {
            fields.Add(tok.GetNextToken());
        }
        if (fields.size() < 7) {
            continue;
        }
        ProcessInfo p;
        p.pid = wxAtol(fields[0]);
        p.user = fields[1];
        fields[2].ToDouble(&p.cpu_pct);
        fields[3].ToDouble(&p.ram_pct);
        fields[4].ToLongLong(&p.rss_kib);
        p.cpu_time = fields[5];
        p.name = fields[6];
        if (fields.size() > 7) {
            wxArrayString parts;
            for (std::size_t k = 7; k < fields.size(); ++k) {
                parts.Add(fields[k]);
            }
            p.command = wxJoin(parts, ' ');
        } else {
            p.command = p.name;
        }
        list.push_back(std::move(p));
    }
    return list;
}

// ============================================================================
// Network Sampler
// ============================================================================
NetworkSnapshot NetworkSampler::Sample() {
    NetworkSnapshot snap;

    struct ifaddrs *ifaddr = nullptr;
    if (getifaddrs(&ifaddr) == 0 && ifaddr != nullptr) {
        char host[NI_MAXHOST] = {};
        for (auto *ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
                continue;
            }
            if (std::strcmp(ifa->ifa_name, "lo") == 0) {
                continue;
            }
            if (getnameinfo(ifa->ifa_addr, sizeof(struct sockaddr_in), host, NI_MAXHOST, nullptr, 0,
                            NI_NUMERICHOST) == 0) {
                snap.interface_name = ifa->ifa_name;
                snap.ip_address = host;
                snap.online = !snap.ip_address.empty() && snap.ip_address != "0.0.0.0";

                const int fd = socket(AF_INET, SOCK_DGRAM, 0);
                if (fd >= 0) {
                    struct ifreq ifr{};
                    std::strncpy(ifr.ifr_name, ifa->ifa_name, IFNAMSIZ - 1);
                    if (ioctl(fd, SIOCGIFHWADDR, &ifr) == 0) {
                        const auto *mac =
                            reinterpret_cast<const unsigned char *>(ifr.ifr_hwaddr.sa_data);
                        char buf[18] = {};
                        std::snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0],
                                      mac[1], mac[2], mac[3], mac[4], mac[5]);
                        snap.mac_address = buf;
                    }
                    close(fd);
                }
                break;
            }
        }
        freeifaddrs(ifaddr);
    }

    if (!snap.interface_name.empty()) {
        std::ifstream dev("/proc/net/dev");
        std::string line;
        while (std::getline(dev, line)) {
            const std::size_t pos = line.find(snap.interface_name + ":");
            if (pos != std::string::npos) {
                std::istringstream iss(line.substr(pos + snap.interface_name.size() + 1));
                std::uint64_t rx = 0, tx = 0, dummy = 0;
                iss >> rx;
                for (int i = 0; i < 7; ++i) {
                    iss >> dummy;
                }
                iss >> tx;
                snap.rx_bytes = rx;
                snap.tx_bytes = tx;
                break;
            }
        }
    }

    // Default gateway
    std::ifstream route("/proc/net/route");
    std::string line;
    while (std::getline(route, line)) {
        std::istringstream iss(line);
        std::string iface, dest, gw;
        if (iss >> iface >> dest >> gw && dest == "00000000") {
            unsigned int gw_addr = 0;
            if (std::sscanf(gw.c_str(), "%X", &gw_addr) == 1) {
                struct in_addr addr{};
                addr.s_addr = gw_addr;
                snap.gateway = inet_ntoa(addr);
                break;
            }
        }
    }
    if (snap.gateway.empty()) {
        snap.gateway = "Not found";
    }

    if (m_initialized && snap.interface_name == m_prev_iface) {
        if (snap.tx_bytes >= m_prev_tx) {
            snap.upload_kbps = static_cast<double>(snap.tx_bytes - m_prev_tx) / 1024.0;
        }
        if (snap.rx_bytes >= m_prev_rx) {
            snap.download_kbps = static_cast<double>(snap.rx_bytes - m_prev_rx) / 1024.0;
        }
    }
    m_prev_tx = snap.tx_bytes;
    m_prev_rx = snap.rx_bytes;
    m_prev_iface = snap.interface_name;
    m_initialized = true;
    return snap;
}

// ============================================================================
// Display & EDID
// ============================================================================
DisplaySnapshot ReadDisplaySnapshot() {
    DisplaySnapshot snap;
    snap.desktop_env = ReadOsSnapshot().desktop_env;

    try {
        snap.display_count = wxDisplay::GetCount();
    } catch (...) {
        snap.display_count = 0;
    }

    // DRM sysfs preferred resolution
    const fs::path drm("/sys/class/drm");
    if (fs::exists(drm)) {
        auto prio = [](const std::string &name) -> int {
            if (name.find("eDP") != std::string::npos) {
                return 0;
            }
            if (name.find("HDMI") != std::string::npos) {
                return 1;
            }
            if (name.find("DP") != std::string::npos) {
                return 2;
            }
            return 3;
        };
        struct Conn {
            fs::path path;
            int p;
        };
        std::vector<Conn> conns;
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator(drm, ec)) {
            const std::string name = entry.path().filename().string();
            if (name.find('-') == std::string::npos) {
                continue;
            }
            if (utils::ReadFirstLine((entry.path() / "status").string()) == "connected") {
                conns.push_back({entry.path(), prio(name)});
            }
        }
        std::sort(conns.begin(), conns.end(), [](const Conn &a, const Conn &b) {
            return a.p < b.p;
        });
        if (!conns.empty()) {
            snap.resolution = utils::ReadFirstLine((conns[0].path / "modes").string());
        }
    }

    if (snap.resolution.empty() && snap.display_count > 0) {
        wxDisplay disp(0u);
        const wxRect r = disp.GetGeometry();
        snap.resolution = wxString::Format("%dx%d", r.width, r.height).ToStdString();
    }

    if (snap.display_count > 0) {
        try {
            wxDisplay disp(0u);
            const wxVideoMode mode = disp.GetCurrentMode();
            if (mode.GetDepth() > 0) {
                snap.color_depth = mode.GetDepth();
            }
        } catch (...) {
        }
    }

    // Backlight brightness
    const fs::path bl("/sys/class/backlight");
    if (fs::exists(bl)) {
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator(bl, ec)) {
            if (!entry.is_directory(ec)) {
                continue;
            }
            std::ifstream fc(entry.path() / "brightness");
            std::ifstream fm(entry.path() / "max_brightness");
            long cur = 0, mx = 0;
            if ((fc >> cur) && (fm >> mx) && mx > 0) {
                snap.brightness_pct = static_cast<int>(100.0 * cur / mx);
                break;
            }
        }
    }

    // EDID parsing via libdrm
    std::vector<unsigned char> edid;
    if (GetEdidFromDrm(edid) && edid.size() >= 128) {
        static constexpr unsigned char kMagic[8] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        if (std::memcmp(edid.data(), kMagic, 8) == 0) {
            char mfr[4] = {
                static_cast<char>(((edid[8] >> 2) & 0x1F) + 'A' - 1),
                static_cast<char>((((edid[8] & 0x03) << 3) | ((edid[9] >> 5) & 0x07)) + 'A' - 1),
                static_cast<char>((edid[9] & 0x1F) + 'A' - 1),
                '\0',
            };
            snap.manufacturer = mfr;
            if (edid[21] > 0 && edid[22] > 0) {
                const double w_mm = edid[21] * 10.0;
                const double h_mm = edid[22] * 10.0;
                const double diag = std::sqrt(w_mm * w_mm + h_mm * h_mm) / 25.4;
                snap.screen_size_inches = wxString::Format("%.1f\"", diag).ToStdString();
            }
            for (int i = 54; i + 17 < 128; i += 18) {
                const std::uint16_t pclk_raw = static_cast<std::uint16_t>(edid[i]) |
                                               (static_cast<std::uint16_t>(edid[i + 1]) << 8);
                if (pclk_raw > 0 && snap.refresh_rate_hz.empty()) {
                    const std::uint32_t pclk = pclk_raw * 10000U;
                    const std::uint32_t h_act =
                        edid[i + 2] | ((static_cast<std::uint32_t>(edid[i + 4] >> 4)) << 8);
                    const std::uint32_t h_blk =
                        edid[i + 3] | ((static_cast<std::uint32_t>(edid[i + 4] & 0x0F)) << 8);
                    const std::uint32_t v_act =
                        edid[i + 5] | ((static_cast<std::uint32_t>(edid[i + 7] >> 4)) << 8);
                    const std::uint32_t v_blk =
                        edid[i + 6] | ((static_cast<std::uint32_t>(edid[i + 7] & 0x0F)) << 8);
                    if ((h_act + h_blk) > 0 && (v_act + v_blk) > 0) {
                        const double hz = static_cast<double>(pclk) /
                                          (static_cast<double>(h_act + h_blk) * (v_act + v_blk));
                        snap.refresh_rate_hz = wxString::Format("%.2f Hz", hz).ToStdString();
                    }
                }
                if (edid[i] == 0 && edid[i + 1] == 0 && edid[i + 2] == 0 && snap.model.empty() &&
                    (edid[i + 3] == 0xFC || edid[i + 3] == 0xFE)) {
                    std::string nm;
                    for (int j = i + 5; j < i + 18; ++j) {
                        if (edid[j] == 0x0A) {
                            break;
                        }
                        if (edid[j] >= 0x20 && edid[j] <= 0x7E) {
                            nm += static_cast<char>(edid[j]);
                        }
                    }
                    snap.model = utils::Trim(nm);
                }
            }
        }
    }
    return snap;
}

// ============================================================================
// Physical Storage Devices
// ============================================================================
std::vector<StorageDeviceInfo> ReadStorageDevices() {
    std::vector<StorageDeviceInfo> devices;
    wxArrayString output;
    const long rc = utils::RunCommand(
        "lsblk -b -P -o NAME,PKNAME,TYPE,MODEL,VENDOR,SIZE,ROTA,RM,MOUNTPOINTS,FSUSED,FSTYPE,TRAN",
        output);

    if (rc == 0 && !output.IsEmpty()) {
        struct BlockRow {
            wxString name, pk, type, model, vendor, fstype, tran;
            long long size{0};
            long long fsused{-1};
            bool rota{false};
            bool rm{false};
            wxArrayString mounts;
        };
        std::vector<BlockRow> rows;
        for (const auto &line : output) {
            auto kv = ParseLsblkLine(line);
            BlockRow r;
            r.name = kv["NAME"];
            r.pk = kv["PKNAME"];
            r.type = kv["TYPE"];
            r.model = kv["MODEL"].Trim(true).Trim(false);
            r.vendor = kv["VENDOR"].Trim(true).Trim(false);
            r.fstype = kv["FSTYPE"];
            r.tran = kv["TRAN"].Lower();
            kv["SIZE"].ToLongLong(&r.size);
            if (!kv["FSUSED"].IsEmpty()) {
                kv["FSUSED"].ToLongLong(&r.fsused);
            }
            r.rota = (kv["ROTA"] == "1");
            r.rm = (kv["RM"] == "1");
            wxString mpts = kv["MOUNTPOINTS"];
            mpts.Replace("\\x0a", "\n");
            wxStringTokenizer mtok(mpts, "\n");
            while (mtok.HasMoreTokens()) {
                wxString m = mtok.GetNextToken().Trim(true).Trim(false);
                if (!m.IsEmpty() && m != "[SWAP]") {
                    r.mounts.Add(m);
                }
            }
            rows.push_back(std::move(r));
        }

        for (const auto &row : rows) {
            if (row.type != "disk") {
                continue;
            }
            if (row.name.StartsWith("zram") || row.name.StartsWith("loop") ||
                row.name.StartsWith("ram") || row.name.StartsWith("dm-")) {
                continue;
            }
            StorageDeviceInfo dev;
            dev.name = row.name.ToStdString();
            dev.dev_path = "/dev/" + dev.name;
            dev.vendor = row.vendor.ToStdString();
            dev.model = row.model.ToStdString();
            dev.transport = row.tran.ToStdString();
            dev.rotational = row.rota;
            dev.removable = row.rm;
            dev.total_bytes = row.size > 0 ? static_cast<std::uint64_t>(row.size) : 0ULL;

            if (dev.transport == "nvme" || row.name.StartsWith("nvme")) {
                dev.device_type = "NVMe SSD";
            } else if (row.name.StartsWith("mmcblk")) {
                dev.device_type = "SD / MMC";
            } else if (dev.removable || dev.transport == "usb") {
                dev.device_type = "USB Drive";
            } else if (dev.rotational) {
                dev.device_type = "HDD";
            } else {
                dev.device_type = "SATA SSD";
            }
            if (dev.model.empty()) {
                dev.model = utils::ReadFirstLine("/sys/block/" + dev.name + "/device/model");
            }
            if (dev.model.empty()) {
                dev.model = dev.device_type;
            }

            std::uint64_t used_sum = 0;
            std::set<std::string> seen_parts, mounts_set, fs_set;
            std::function<void(const wxString &)> collect = [&](const wxString &parent) {
                for (const auto &ch : rows) {
                    if (ch.pk != parent) {
                        continue;
                    }
                    if (!ch.fstype.IsEmpty() && ch.fstype != "crypto_LUKS") {
                        fs_set.insert(ch.fstype.ToStdString());
                    }
                    for (const auto &m : ch.mounts) {
                        mounts_set.insert(m.ToStdString());
                    }
                    if (seen_parts.insert(ch.name.ToStdString()).second) {
                        if (ch.fsused > 0) {
                            used_sum += static_cast<std::uint64_t>(ch.fsused);
                        } else if (!ch.mounts.IsEmpty()) {
                            struct statvfs st{};
                            if (statvfs(ch.mounts[0].mb_str(), &st) == 0) {
                                const std::uint64_t tot =
                                    static_cast<std::uint64_t>(st.f_blocks) * st.f_frsize;
                                const std::uint64_t fr =
                                    static_cast<std::uint64_t>(st.f_bfree) * st.f_frsize;
                                if (tot > fr) {
                                    used_sum += (tot - fr);
                                }
                            }
                        }
                    }
                    collect(ch.name);
                }
            };
            collect(row.name);

            dev.used_bytes = std::min(used_sum, dev.total_bytes);
            dev.free_bytes =
                dev.total_bytes > dev.used_bytes ? (dev.total_bytes - dev.used_bytes) : 0ULL;
            if (dev.total_bytes > 0) {
                dev.used_pct = 100.0 * static_cast<double>(dev.used_bytes) /
                               static_cast<double>(dev.total_bytes);
            }
            dev.mount_points.assign(mounts_set.begin(), mounts_set.end());
            dev.fs_types.assign(fs_set.begin(), fs_set.end());
            devices.push_back(std::move(dev));
        }
    }

    if (devices.empty()) {
        struct statvfs st{};
        if (statvfs("/", &st) == 0) {
            StorageDeviceInfo fallback;
            fallback.name = "rootfs";
            fallback.dev_path = "/dev/root";
            fallback.model = "Root Filesystem";
            fallback.device_type = "Primary Storage";
            fallback.total_bytes = static_cast<std::uint64_t>(st.f_blocks) * st.f_frsize;
            fallback.free_bytes = static_cast<std::uint64_t>(st.f_bfree) * st.f_frsize;
            fallback.used_bytes = fallback.total_bytes > fallback.free_bytes
                                      ? (fallback.total_bytes - fallback.free_bytes)
                                      : 0ULL;
            if (fallback.total_bytes > 0) {
                fallback.used_pct = 100.0 * static_cast<double>(fallback.used_bytes) /
                                    static_cast<double>(fallback.total_bytes);
            }
            fallback.mount_points.push_back("/");
            devices.push_back(std::move(fallback));
        }
    }
    return devices;
}

// ============================================================================
// ALSA Audio Devices
// ============================================================================
std::vector<AudioDeviceInfo> ReadAudioDevices() {
    std::vector<AudioDeviceInfo> devices;
    int card_num = -1;
    while (snd_card_next(&card_num) >= 0 && card_num >= 0) {
        char card_id[32] = {};
        std::snprintf(card_id, sizeof(card_id), "hw:%d", card_num);
        snd_ctl_t *ctl = nullptr;
        if (snd_ctl_open(&ctl, card_id, 0) < 0) {
            continue;
        }
        snd_ctl_card_info_t *cinfo = nullptr;
        snd_ctl_card_info_alloca(&cinfo);
        std::string card_name = card_id;
        if (snd_ctl_card_info(ctl, cinfo) >= 0) {
            card_name = snd_ctl_card_info_get_name(cinfo);
        }

        int dev_num = -1;
        while (snd_ctl_pcm_next_device(ctl, &dev_num) >= 0 && dev_num >= 0) {
            for (int playback = 0; playback <= 1; ++playback) {
                snd_pcm_info_t *pinfo = nullptr;
                snd_pcm_info_alloca(&pinfo);
                snd_pcm_info_set_device(pinfo, dev_num);
                snd_pcm_info_set_subdevice(pinfo, 0);
                snd_pcm_info_set_stream(
                    pinfo, playback ? SND_PCM_STREAM_PLAYBACK : SND_PCM_STREAM_CAPTURE);
                if (snd_ctl_pcm_info(ctl, pinfo) < 0) {
                    continue;
                }
                AudioDeviceInfo info;
                info.name = wxString::Format("%s (Card %d, Dev %d)", card_name, card_num, dev_num)
                                .ToStdString();
                info.description = snd_pcm_info_get_name(pinfo);
                info.is_playback = (playback != 0);

                snd_pcm_t *pcm = nullptr;
                char dev_id[64] = {};
                std::snprintf(dev_id, sizeof(dev_id), "hw:%d,%d", card_num, dev_num);
                if (snd_pcm_open(&pcm, dev_id,
                                 playback ? SND_PCM_STREAM_PLAYBACK : SND_PCM_STREAM_CAPTURE,
                                 SND_PCM_NONBLOCK) >= 0) {
                    snd_pcm_hw_params_t *hw = nullptr;
                    snd_pcm_hw_params_alloca(&hw);
                    snd_pcm_hw_params_any(pcm, hw);
                    unsigned int ch = 0;
                    snd_pcm_hw_params_get_channels_max(hw, &ch);
                    info.channels = ch;
                    unsigned int rate = 48000;
                    int dir = 0;
                    snd_pcm_hw_params_get_rate(hw, &rate, &dir);
                    info.sample_rate = rate;

                    snd_pcm_format_mask_t *mask = nullptr;
                    snd_pcm_format_mask_alloca(&mask);
                    snd_pcm_hw_params_get_format_mask(hw, mask);
                    if (snd_pcm_format_mask_test(mask, SND_PCM_FORMAT_FLOAT)) {
                        info.sample_format = "32-bit Float";
                    } else if (snd_pcm_format_mask_test(mask, SND_PCM_FORMAT_S32)) {
                        info.sample_format = "32-bit PCM";
                    } else if (snd_pcm_format_mask_test(mask, SND_PCM_FORMAT_S24)) {
                        info.sample_format = "24-bit PCM";
                    } else if (snd_pcm_format_mask_test(mask, SND_PCM_FORMAT_S16)) {
                        info.sample_format = "16-bit PCM";
                    } else {
                        info.sample_format = "Unknown";
                    }
                    snd_pcm_close(pcm);
                }
                devices.push_back(std::move(info));
            }
        }
        snd_ctl_close(ctl);
    }
    return devices;
}

// ============================================================================
// Motherboard & GPU
// ============================================================================
MotherboardSnapshot ReadMotherboardSnapshot() {
    MotherboardSnapshot snap;
    const std::string base = "/sys/devices/virtual/dmi/id/";
    snap.vendor = utils::ReadFirstLine(base + "board_vendor");
    snap.model = utils::ReadFirstLine(base + "board_name");
    snap.version = utils::ReadFirstLine(base + "board_version");
    snap.bios_version = utils::ReadFirstLine(base + "bios_version");
    snap.bios_date = utils::ReadFirstLine(base + "bios_date");
    return snap;
}

GpuSnapshot ReadGpuSnapshot() {
    GpuSnapshot snap;
    wxArrayString lspci;
    if (utils::RunCommand("lspci", lspci) == 0) {
        for (const auto &l : lspci) {
            if (l.Contains("VGA") || l.Contains("Display") || l.Contains("3D") ||
                l.Contains("GPU")) {
                snap.name = l.AfterFirst(':').AfterFirst(':').Trim(false).ToStdString();
                break;
            }
        }
    }
    for (const char *card : {"card0", "card1", "card2"}) {
        const std::string base = std::string("/sys/class/drm/") + card + "/device/";
        if (!fs::exists(base)) {
            continue;
        }
        const std::string vid = utils::ReadFirstLine(base + "vendor");
        if (vid == "0x1002") {
            snap.vendor = "AMD";
        } else if (vid == "0x10de") {
            snap.vendor = "NVIDIA";
        } else if (vid == "0x8086") {
            snap.vendor = "Intel";
        } else if (!vid.empty()) {
            snap.vendor = vid;
        }

        char buf[PATH_MAX] = {};
        const ssize_t len = readlink((base + "driver").c_str(), buf, sizeof(buf) - 1);
        if (len > 0) {
            buf[len] = '\0';
            const std::string drv(buf);
            const std::size_t sl = drv.find_last_of('/');
            snap.driver = (sl != std::string::npos) ? drv.substr(sl + 1) : drv;
        }

        const std::string vram_raw = utils::ReadFirstLine(base + "mem_info_vram_total");
        if (!vram_raw.empty()) {
            try {
                snap.vram = utils::FormatBytes(std::stoull(vram_raw)).ToStdString();
            } catch (...) {
            }
        }
        break;
    }
    return snap;
}

// ============================================================================
// Cross-Distro Installed Applications (pacman / dpkg-query / rpm)
// ============================================================================
std::vector<InstalledAppInfo> ReadInstalledApps(wxString &detected_manager) {
    std::vector<InstalledAppInfo> apps;
    wxArrayString out;

    // 1. Arch / CachyOS / Manjaro (pacman)
    if (utils::RunCommand("LC_ALL=C pacman -Qi", out) == 0 && !out.IsEmpty()) {
        detected_manager = "pacman";
        InstalledAppInfo cur;
        for (const auto &line : out) {
            if (line.StartsWith("Name ")) {
                if (!cur.name.IsEmpty()) {
                    cur.source_manager = "pacman";
                    apps.push_back(std::move(cur));
                    cur = InstalledAppInfo{};
                }
                cur.name = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Version ")) {
                cur.version = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Description ")) {
                cur.description = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Architecture ")) {
                cur.architecture = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Licenses ")) {
                cur.licenses = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Installed Size ")) {
                cur.size = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Install Reason ")) {
                cur.install_reason = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Depends On ")) {
                cur.depends_on = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("Install Date ")) {
                cur.install_date = line.AfterFirst(':').Trim(true).Trim(false);
            } else if (line.StartsWith("URL ")) {
                cur.url = line.AfterFirst(':').Trim(true).Trim(false);
            }
        }
        if (!cur.name.IsEmpty()) {
            cur.source_manager = "pacman";
            apps.push_back(std::move(cur));
        }
        return apps;
    }

    // 2. Debian / Ubuntu / Linux Mint / Pop!_OS (dpkg-query + optional apt-mark)
    if (utils::RunCommand(
            "LC_ALL=C dpkg-query -W -f='${db:Status-Abbrev}\\037${Package}\\037${Version}\\037"
            "${Architecture}\\037${Installed-Size}\\037${Depends}\\037${Homepage}\\037"
            "${binary:Summary}\\n'",
            out) == 0 &&
        !out.IsEmpty()) {
        detected_manager = "dpkg";

        std::unordered_set<std::string> manual_pkgs;
        wxArrayString manual_out;
        if (utils::RunCommand("LC_ALL=C apt-mark showmanual", manual_out) == 0) {
            for (const auto &m : manual_out) {
                const std::string pkg = utils::Trim(m.ToStdString());
                if (!pkg.empty()) {
                    manual_pkgs.insert(pkg);
                }
            }
        }

        for (const auto &line : out) {
            wxArrayString cols = wxSplit(line, '\x1f');
            if (cols.size() < 8) {
                continue;
            }
            const wxString status = cols[0].Trim(true).Trim(false);
            if (!status.StartsWith("ii")) {
                continue;
            }
            InstalledAppInfo app;
            app.name = cols[1].Trim(true).Trim(false);
            app.version = cols[2].Trim(true).Trim(false);
            app.architecture = cols[3].Trim(true).Trim(false);
            if (app.architecture.IsEmpty()) {
                app.architecture = "all";
            }
            long long kb = 0;
            if (cols[4].Trim(true).Trim(false).ToLongLong(&kb) && kb > 0) {
                app.size = utils::FormatBytesFromKiB(kb);
            } else {
                app.size = "0 B";
            }
            app.depends_on = cols[5].Trim(true).Trim(false);
            if (app.depends_on.IsEmpty()) {
                app.depends_on = "None";
            }
            app.url = cols[6].Trim(true).Trim(false);
            app.description = cols[7].Trim(true).Trim(false);
            app.licenses = "See /usr/share/doc";
            if (!manual_pkgs.empty()) {
                app.install_reason = manual_pkgs.contains(app.name.ToStdString())
                                         ? "Explicitly installed"
                                         : "Installed as a dependency";
            } else {
                app.install_reason = "Installed";
            }
            app.source_manager = "dpkg";
            apps.push_back(std::move(app));
        }
        return apps;
    }

    // 3. Fedora / RHEL / AlmaLinux / Rocky / openSUSE (rpm)
    if (utils::RunCommand(
            "LC_ALL=C rpm -qa --qf '%{NAME}\\037%{VERSION}-%{RELEASE}\\037%{ARCH}\\037"
            "%{SIZE}\\037%{LICENSE}\\037%{URL}\\037%{INSTALLTIME:date}\\037%{SUMMARY}\\n'",
            out) == 0 &&
        !out.IsEmpty()) {
        detected_manager = "rpm";
        for (const auto &line : out) {
            wxArrayString cols = wxSplit(line, '\x1f');
            if (cols.size() < 8) {
                continue;
            }
            auto clean_none = [](wxString s) {
                s = s.Trim(true).Trim(false);
                return (s == "(none)") ? wxString("") : s;
            };
            InstalledAppInfo app;
            app.name = cols[0].Trim(true).Trim(false);
            app.version = cols[1].Trim(true).Trim(false);
            app.architecture = clean_none(cols[2]);
            if (app.architecture.IsEmpty()) {
                app.architecture = "noarch";
            }
            unsigned long long bytes = 0;
            cols[3].Trim(true).Trim(false).ToULongLong(&bytes);
            app.size = utils::FormatBytes(bytes);
            app.licenses = clean_none(cols[4]);
            app.url = clean_none(cols[5]);
            app.install_date = clean_none(cols[6]);
            app.description = clean_none(cols[7]);
            app.install_reason = "Installed (rpm)";
            app.source_manager = "rpm";
            apps.push_back(std::move(app));
        }
        return apps;
    }

    detected_manager = "none";
    return apps;
}

// ============================================================================
// Mounted Partitions & Hierarchical Sunburst Disk Usage Scanner
// ============================================================================
std::vector<MountPointInfo> ReadRealMounts() {
    static const std::set<std::string> kSkipFs = {
        "proc",      "sysfs",     "devtmpfs",  "devpts",     "tmpfs",      "cgroup",
        "cgroup2",   "pstore",    "efivarfs",  "bpf",        "tracefs",    "debugfs",
        "securityfs","configfs",  "fusectl",   "hugetlbfs",  "mqueue",     "autofs",
        "ramfs",     "squashfs",  "overlay",   "nsfs",       "rpc_pipefs", "binfmt_misc",
        "fuse.portal","fuse.gvfsd-fuse", "fuse.fuse-overlayfs",
    };

    auto decode_mount_path = [](std::string p) {
        std::size_t pos = 0;
        while ((pos = p.find("\\040", pos)) != std::string::npos) {
            p.replace(pos, 4, " ");
            pos += 1;
        }
        return p;
    };

    std::vector<MountPointInfo> raw_mounts;
    std::set<std::string> seen_targets;
    std::ifstream f("/proc/mounts");
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream iss(line);
        std::string dev, target, fstype;
        if (!(iss >> dev >> target >> fstype)) {
            continue;
        }
        target = decode_mount_path(target);
        if (kSkipFs.contains(fstype) || target.rfind("/proc", 0) == 0 ||
            target.rfind("/sys", 0) == 0 || target.rfind("/dev", 0) == 0 ||
            target.rfind("/run", 0) == 0 || target.rfind("/snap", 0) == 0) {
            continue;
        }
        if (!seen_targets.insert(target).second) {
            continue;
        }
        // Only expose readable mounts in the partition selector (avoids blank root-only /boot, /root)
        if (::access(target.c_str(), R_OK | X_OK) != 0) {
            continue;
        }
        struct statvfs st{};
        if (statvfs(target.c_str(), &st) != 0 || st.f_blocks == 0) {
            continue;
        }
        MountPointInfo mp;
        mp.device = dev;
        mp.mount_point = target;
        mp.fs_type = fstype;
        mp.total_bytes = static_cast<std::uint64_t>(st.f_blocks) * st.f_frsize;
        mp.free_bytes = static_cast<std::uint64_t>(st.f_bfree) * st.f_frsize;
        mp.used_bytes = mp.total_bytes > mp.free_bytes ? (mp.total_bytes - mp.free_bytes) : 0ULL;
        if (mp.total_bytes > 0) {
            mp.used_pct =
                100.0 * static_cast<double>(mp.used_bytes) / static_cast<double>(mp.total_bytes);
        }
        raw_mounts.push_back(std::move(mp));
    }

    // Sort so "/" and shorter top-level paths come first before deduplicating Btrfs subvolumes
    std::sort(raw_mounts.begin(), raw_mounts.end(),
              [](const MountPointInfo &a, const MountPointInfo &b) {
                  if (a.mount_point == "/") return true;
                  if (b.mount_point == "/") return false;
                  if (a.mount_point.size() != b.mount_point.size()) {
                      return a.mount_point.size() < b.mount_point.size();
                  }
                  return a.total_bytes > b.total_bytes;
              });

    // Deduplicate same block device (e.g. Btrfs subvolumes /@srv, /@log, /@cache on /dev/nvme0n1p1)
    std::vector<MountPointInfo> mounts;
    std::set<std::string> seen_devices;
    for (auto &mp : raw_mounts) {
        if (mp.device.rfind("/dev/", 0) == 0 && !seen_devices.insert(mp.device).second) {
            continue;
        }
        mounts.push_back(std::move(mp));
    }

    std::sort(mounts.begin(), mounts.end(), [](const MountPointInfo &a, const MountPointInfo &b) {
        if (a.mount_point == "/") return true;
        if (b.mount_point == "/") return false;
        if (a.mount_point == "/home") return true;
        if (b.mount_point == "/home") return false;
        return a.total_bytes > b.total_bytes;
    });

    // Container fallback (e.g. Docker/Podman overlayfs root) so partition list is never empty
    if (mounts.empty()) {
        struct statvfs st{};
        if (::access("/", R_OK | X_OK) == 0 && statvfs("/", &st) == 0 && st.f_blocks > 0) {
            MountPointInfo fallback;
            fallback.device = "rootfs";
            fallback.mount_point = "/";
            fallback.fs_type = "overlay";
            fallback.total_bytes = static_cast<std::uint64_t>(st.f_blocks) * st.f_frsize;
            fallback.free_bytes = static_cast<std::uint64_t>(st.f_bfree) * st.f_frsize;
            fallback.used_bytes = fallback.total_bytes > fallback.free_bytes
                                      ? (fallback.total_bytes - fallback.free_bytes)
                                      : 0ULL;
            if (fallback.total_bytes > 0) {
                fallback.used_pct = 100.0 * static_cast<double>(fallback.used_bytes) /
                                    static_cast<double>(fallback.total_bytes);
            }
            mounts.push_back(std::move(fallback));
        }
    }
    return mounts;
}

DiskUsageScanResult ScanDiskUsage(const std::string &root_path,
                                  const std::atomic<bool> &cancel_flag) {
    DiskUsageScanResult result;
    result.root_path = root_path;

    struct stat root_st{};
    if (lstat(root_path.c_str(), &root_st) != 0) {
        return result;
    }
    const dev_t root_dev = root_st.st_dev;

    struct statvfs vfs{};
    if (statvfs(root_path.c_str(), &vfs) == 0) {
        result.fs_total_bytes = static_cast<std::uint64_t>(vfs.f_blocks) * vfs.f_frsize;
        result.fs_free_bytes = static_cast<std::uint64_t>(vfs.f_bfree) * vfs.f_frsize;
    }

    if (::access(root_path.c_str(), R_OK | X_OK) != 0) {
        result.permission_denied = true;
        return result;
    }

    if (cancel_flag.load(std::memory_order_relaxed)) {
        result.cancelled = true;
        return result;
    }

    struct TempTree {
        std::string name;
        std::string full_path;
        std::uint64_t own_files_bytes{0};
        std::uint64_t direct_items{0};
        std::atomic<std::uint64_t> deep_bytes{0};
        std::atomic<std::uint64_t> deep_items{0};
        std::uint64_t total_bytes{0};
        std::uint64_t item_count{0};
        bool is_dir{true};
        std::vector<std::unique_ptr<TempTree>> children;
    };

    struct DirCloser {
        void operator()(DIR *dp) const noexcept {
            if (dp != nullptr) {
                ::closedir(dp);
            }
        }
    };
    using UniqueDir = std::unique_ptr<DIR, DirCloser>;

    // Sharded hardlink deduplication so multi-link files (Flatpak/OSTree/Git) are counted once
    // without global lock contention; single-link files bypass locking completely.
    constexpr std::size_t kHardlinkShards = 64;
    struct HardlinkShard {
        std::mutex mtx;
        std::unordered_set<ino_t> seen;
    };
    std::array<HardlinkShard, kHardlinkShards> hardlink_shards;

    auto is_new_hardlink = [&](ino_t ino) -> bool {
        const std::size_t idx =
            (static_cast<std::uint64_t>(ino) * 11400714819323198485ULL) >> 58;
        auto &shard = hardlink_shards[idx];
        std::lock_guard lock(shard.mtx);
        return shard.seen.insert(ino).second;
    };

    auto stat_disk_bytes = [](const struct stat &st) noexcept -> std::uint64_t {
        return st.st_blocks > 0 ? static_cast<std::uint64_t>(st.st_blocks) * 512ULL
                                : static_cast<std::uint64_t>(st.st_size);
    };

    auto join_child_path = [](const std::string &parent, const char *name) -> std::string {
        std::string out;
        const bool needs_slash = !parent.empty() && parent.back() != '/';
        const std::size_t nlen = std::strlen(name);
        out.reserve(parent.size() + (needs_slash ? 1U : 0U) + nlen);
        out.append(parent);
        if (needs_slash) {
            out.push_back('/');
        }
        out.append(name, nlen);
        return out;
    };

    struct ScanTask {
        std::string path;
        TempTree *target{nullptr};
        int depth{0};
    };

    const unsigned hw_threads = std::thread::hardware_concurrency();
    const std::size_t max_workers =
        static_cast<std::size_t>(std::clamp(hw_threads == 0 ? 4U : hw_threads, 2U, 16U));
    const std::size_t split_threshold = max_workers * 4U;

    std::mutex queue_mtx;
    std::condition_variable queue_cv;
    std::deque<ScanTask> task_queue;
    std::atomic<std::size_t> active_tasks{0};
    bool queue_done{false};

    auto enqueue_batch = [&](std::vector<ScanTask> &batch) {
        if (batch.empty()) {
            return;
        }
        active_tasks.fetch_add(batch.size(), std::memory_order_relaxed);
        {
            std::lock_guard lock(queue_mtx);
            for (auto &t : batch) {
                task_queue.push_back(std::move(t));
            }
        }
        queue_cv.notify_all();
    };

    // Fast deep-subtree walker (depth >= 3): zero TempTree allocations, reuses a single path
    // buffer, closes DIR* before recursing (at most 1 FD per thread), and splits large shallow
    // subtrees onto the shared queue when workers are available.
    std::function<void(std::string &, int, TempTree *, std::uint64_t &, std::uint64_t &)>
        walk_deep = [&](std::string &path_buf, int depth, TempTree *owner,
                        std::uint64_t &acc_bytes, std::uint64_t &acc_items) {
            if (cancel_flag.load(std::memory_order_relaxed)) [[unlikely]] {
                return;
            }
            const int dirfd = ::open(path_buf.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (dirfd < 0) {
                return;
            }
            UniqueDir dp(::fdopendir(dirfd));
            if (!dp) {
                ::close(dirfd);
                return;
            }

            std::vector<std::string> subdirs;
            std::uint32_t entry_tick = 0;
            while (struct dirent *de = ::readdir(dp.get())) {
                if ((++entry_tick & 63U) == 0U && cancel_flag.load(std::memory_order_relaxed))
                    [[unlikely]] {
                    return;
                }
                const char *name = de->d_name;
                if (name[0] == '.' &&
                    (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
                    continue;
                }
                const unsigned char dtype = de->d_type;
                if (dtype == DT_LNK || dtype == DT_FIFO || dtype == DT_SOCK || dtype == DT_CHR ||
                    dtype == DT_BLK) {
                    continue;
                }

                struct stat st{};
                if (::fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
                    continue;
                }
                if (st.st_dev != root_dev) {
                    continue;
                }
                if (S_ISLNK(st.st_mode)) {
                    continue;
                }
                if (S_ISREG(st.st_mode)) [[likely]] {
                    if (st.st_nlink > 1 && !is_new_hardlink(st.st_ino)) {
                        continue;
                    }
                    acc_bytes += stat_disk_bytes(st);
                    acc_items += 1;
                } else if (S_ISDIR(st.st_mode)) {
                    acc_items += 1;
                    subdirs.emplace_back(name);
                }
            }
            // Close FD before recursing so each worker holds at most 1 open directory FD
            dp.reset();

            if (subdirs.empty()) {
                return;
            }

            // Fan out subdirs at depth 3..4 onto the work queue if we have multiple subdirs
            // and the queue isn't already saturated.
            if (depth <= 4 && subdirs.size() > 1) {
                bool should_split = false;
                {
                    std::lock_guard lock(queue_mtx);
                    should_split = task_queue.size() < split_threshold;
                }
                if (should_split) {
                    std::vector<ScanTask> batch;
                    batch.reserve(subdirs.size() - 1);
                    for (std::size_t i = 1; i < subdirs.size(); ++i) {
                        batch.push_back(
                            {join_child_path(path_buf, subdirs[i].c_str()), owner, depth + 1});
                    }
                    enqueue_batch(batch);
                    // Process the first subdir inline to avoid queue round-trip overhead
                    const std::size_t base_len = path_buf.size();
                    if (base_len == 0 || path_buf.back() != '/') {
                        path_buf.push_back('/');
                    }
                    path_buf.append(subdirs[0]);
                    walk_deep(path_buf, depth + 1, owner, acc_bytes, acc_items);
                    path_buf.resize(base_len);
                    return;
                }
            }

            const std::size_t base_len = path_buf.size();
            const bool need_slash = (base_len == 0 || path_buf.back() != '/');
            for (const auto &sub : subdirs) {
                if (cancel_flag.load(std::memory_order_relaxed)) [[unlikely]] {
                    break;
                }
                if (need_slash) {
                    path_buf.push_back('/');
                }
                path_buf.append(sub);
                walk_deep(path_buf, depth + 1, owner, acc_bytes, acc_items);
                path_buf.resize(base_len);
            }
        };

    // Scans a single directory at depth 0..2, populating node->children and returning child tasks.
    auto scan_shallow_dir = [&](const std::string &dir_path, TempTree *node, int depth,
                                std::vector<ScanTask> &out_tasks) {
        if (cancel_flag.load(std::memory_order_relaxed)) [[unlikely]] {
            return;
        }
        const int dirfd = ::open(dir_path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (dirfd < 0) {
            return;
        }
        UniqueDir dp(::fdopendir(dirfd));
        if (!dp) {
            ::close(dirfd);
            return;
        }

        std::uint64_t own_bytes = 0;
        std::uint64_t direct_items = 0;
        std::uint32_t entry_tick = 0;

        while (struct dirent *de = ::readdir(dp.get())) {
            if ((++entry_tick & 63U) == 0U && cancel_flag.load(std::memory_order_relaxed))
                [[unlikely]] {
                return;
            }
            const char *name = de->d_name;
            if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
                continue;
            }
            const unsigned char dtype = de->d_type;
            if (dtype == DT_LNK || dtype == DT_FIFO || dtype == DT_SOCK || dtype == DT_CHR ||
                dtype == DT_BLK) {
                continue;
            }

            struct stat st{};
            if (::fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
                continue;
            }
            if (st.st_dev != root_dev || S_ISLNK(st.st_mode)) {
                continue;
            }

            if (S_ISREG(st.st_mode)) {
                if (st.st_nlink > 1 && !is_new_hardlink(st.st_ino)) {
                    continue;
                }
                const std::uint64_t sz = stat_disk_bytes(st);
                own_bytes += sz;
                direct_items += 1;
                if (depth == 0) {
                    auto file_child = std::make_unique<TempTree>();
                    file_child->name = name;
                    file_child->full_path = join_child_path(dir_path, name);
                    file_child->total_bytes = sz;
                    file_child->item_count = 1;
                    file_child->is_dir = false;
                    node->children.push_back(std::move(file_child));
                }
            } else if (S_ISDIR(st.st_mode)) {
                auto dir_child = std::make_unique<TempTree>();
                dir_child->name = name;
                dir_child->full_path = join_child_path(dir_path, name);
                dir_child->is_dir = true;
                TempTree *child_ptr = dir_child.get();
                std::string child_path = dir_child->full_path;
                node->children.push_back(std::move(dir_child));
                out_tasks.push_back({std::move(child_path), child_ptr, depth + 1});
            }
        }
        node->own_files_bytes = own_bytes;
        node->direct_items = direct_items;
    };

    TempTree root_tree;
    root_tree.name = root_path;
    root_tree.full_path = root_path;

    // Scan depth 0 directly on the calling thread; only spawn worker threads if there are subdirs
    std::vector<ScanTask> initial_tasks;
    scan_shallow_dir(root_path, &root_tree, 0, initial_tasks);

    if (!initial_tasks.empty() && !cancel_flag.load(std::memory_order_relaxed)) {
        enqueue_batch(initial_tasks);

        const std::size_t num_workers = std::min(max_workers, std::max<std::size_t>(2U, initial_tasks.size()));
        std::vector<std::jthread> workers;
        workers.reserve(num_workers);

        auto worker_fn = [&]() {
            std::vector<ScanTask> local_batch;
            while (true) {
                ScanTask task;
                {
                    std::unique_lock lock(queue_mtx);
                    queue_cv.wait(lock, [&]() {
                        return !task_queue.empty() || queue_done ||
                               cancel_flag.load(std::memory_order_relaxed);
                    });
                    if (task_queue.empty()) {
                        if (queue_done || cancel_flag.load(std::memory_order_relaxed)) {
                            break;
                        }
                        continue;
                    }
                    task = std::move(task_queue.front());
                    task_queue.pop_front();
                }

                if (!cancel_flag.load(std::memory_order_relaxed)) {
                    if (task.depth < 3) {
                        local_batch.clear();
                        scan_shallow_dir(task.path, task.target, task.depth, local_batch);
                        if (!local_batch.empty()) {
                            enqueue_batch(local_batch);
                        }
                    } else {
                        std::uint64_t acc_bytes = 0;
                        std::uint64_t acc_items = 0;
                        std::string path_buf = std::move(task.path);
                        walk_deep(path_buf, task.depth, task.target, acc_bytes, acc_items);
                        if (acc_bytes > 0) {
                            task.target->deep_bytes.fetch_add(acc_bytes, std::memory_order_relaxed);
                        }
                        if (acc_items > 0) {
                            task.target->deep_items.fetch_add(acc_items, std::memory_order_relaxed);
                        }
                    }
                }

                if (active_tasks.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                    std::lock_guard lock(queue_mtx);
                    queue_done = true;
                    queue_cv.notify_all();
                }
            }
        };

        for (std::size_t i = 0; i < num_workers; ++i) {
            workers.emplace_back(worker_fn);
        }
        // std::jthread destructor automatically joins all workers here
    }

    // Bottom-up aggregation over the tiny depth 0..3 skeleton tree
    std::function<void(TempTree &)> finalize_tree = [&](TempTree &node) {
        std::uint64_t total_b = node.own_files_bytes + node.deep_bytes.load(std::memory_order_relaxed);
        std::uint64_t total_i = node.direct_items + node.deep_items.load(std::memory_order_relaxed);
        std::vector<std::unique_ptr<TempTree>> kept_children;
        kept_children.reserve(node.children.size());

        for (auto &ch : node.children) {
            if (ch->is_dir) {
                finalize_tree(*ch);
                total_b += ch->total_bytes;
                total_i += ch->item_count + 1;
                if (ch->total_bytes > 0) {
                    kept_children.push_back(std::move(ch));
                }
            } else {
                kept_children.push_back(std::move(ch));
            }
        }
        node.total_bytes = total_b;
        node.item_count = total_i;
        node.children = std::move(kept_children);
    };

    finalize_tree(root_tree);

    result.cancelled = cancel_flag.load(std::memory_order_relaxed);
    result.scanned_bytes = root_tree.total_bytes;
    result.total_items = root_tree.item_count;

    // Sort direct children descending for the ranked table
    std::sort(root_tree.children.begin(), root_tree.children.end(),
              [](const std::unique_ptr<TempTree> &a, const std::unique_ptr<TempTree> &b) {
                  return a->total_bytes > b->total_bytes;
              });

    for (const auto &ch : root_tree.children) {
        DiskUsageNode dn;
        dn.name = ch->name;
        dn.full_path = ch->full_path;
        dn.size_bytes = ch->total_bytes;
        dn.item_count = ch->item_count;
        dn.depth = 0;
        dn.is_dir = ch->is_dir;
        result.direct_children.push_back(std::move(dn));
    }

    // Build a clean, readable 3-ring sunburst hierarchy (top branches + aggregated "Other")
    std::size_t next_id = 0;
    auto make_id = [&]() -> std::string { return "n" + std::to_string(++next_id); };

    std::function<void(const TempTree &, const std::string &, int, std::size_t)> emit_ring =
        [&](const TempTree &parent_tree, const std::string &parent_id, int ring,
            std::size_t max_slices) {
            std::vector<const TempTree *> dirs;
            for (const auto &c : parent_tree.children) {
                if (c->total_bytes > 0) {
                    dirs.push_back(c.get());
                }
            }
            std::sort(dirs.begin(), dirs.end(), [](const TempTree *a, const TempTree *b) {
                return a->total_bytes > b->total_bytes;
            });

            std::uint64_t other_bytes = 0;
            std::uint64_t other_items = 0;
            const std::uint64_t min_threshold =
                result.scanned_bytes > 0 ? (result.scanned_bytes / 120ULL) : 0ULL;

            std::size_t kept = 0;
            for (const TempTree *ch : dirs) {
                if (kept >= max_slices || (kept >= 3 && ch->total_bytes < min_threshold)) {
                    other_bytes += ch->total_bytes;
                    other_items += ch->item_count;
                    continue;
                }
                ++kept;
                const std::string cid = make_id();
                const bool expand_children = (ring < 2) && ch->is_dir && !ch->children.empty();

                DiskUsageNode node;
                node.id = cid;
                node.parent_id = parent_id;
                node.name = ch->name;
                node.full_path = ch->full_path;
                // Always store the true subtree size so labels display accurate totals
                node.size_bytes = ch->total_bytes;
                node.item_count = ch->item_count;
                node.depth = ring;
                node.is_dir = ch->is_dir;
                result.sunburst_nodes.push_back(node);

                if (expand_children) {
                    emit_ring(*ch, cid, ring + 1, ring == 0 ? 5U : 4U);
                    // Preserve direct files inside expanded folders so children sum to total_bytes
                    if (ch->own_files_bytes > 0) {
                        DiskUsageNode files_leaf;
                        files_leaf.id = make_id();
                        files_leaf.parent_id = cid;
                        files_leaf.name = "(files)";
                        files_leaf.full_path = ch->full_path;
                        files_leaf.size_bytes = ch->own_files_bytes;
                        files_leaf.depth = ring + 1;
                        files_leaf.is_dir = false;
                        result.sunburst_nodes.push_back(std::move(files_leaf));
                    }
                }
            }

            if (other_bytes > 0) {
                DiskUsageNode other;
                other.id = make_id();
                other.parent_id = parent_id;
                other.name = "Other";
                other.full_path = parent_tree.full_path;
                other.size_bytes = other_bytes;
                other.item_count = other_items;
                other.depth = ring;
                other.is_dir = true;
                result.sunburst_nodes.push_back(std::move(other));
            }
        };

    emit_ring(root_tree, "", 0, 7U);
    return result;
}

}  // namespace sysmon::telemetry
