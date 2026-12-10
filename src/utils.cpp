#include "utils.hpp"

#include <wx/bmpbndl.h>
#include <wx/dcmemory.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sys/wait.h>

namespace sysmon::utils {

std::string Trim(std::string_view input) {
    const std::size_t start = input.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos) {
        return {};
    }
    const std::size_t end = input.find_last_not_of(" \t\r\n");
    return std::string(input.substr(start, end - start + 1));
}

std::string ReadFirstLine(const std::string &path) {
    std::ifstream f(path);
    if (!f.good()) {
        return {};
    }
    std::string line;
    std::getline(f, line);
    return Trim(line);
}

wxString FormatBytes(std::uint64_t bytes) {
    static constexpr const char *kUnits[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double val = static_cast<double>(bytes);
    int idx = 0;
    while (val >= 1024.0 && idx < 5) {
        val /= 1024.0;
        ++idx;
    }
    if (idx == 0) {
        return wxString::Format("%llu B", static_cast<unsigned long long>(bytes));
    }
    return wxString::Format("%.2f %s", val, kUnits[idx]);
}

wxString FormatBytesFromKiB(long long kib) {
    if (kib < 0) {
        return "0 B";
    }
    return FormatBytes(static_cast<std::uint64_t>(kib) * 1024ULL);
}

wxString FormatRateKB(double kb_per_sec) {
    if (kb_per_sec < 0.0) {
        kb_per_sec = 0.0;
    }
    if (kb_per_sec >= 1024.0) {
        return wxString::Format("%.2f MB/s", kb_per_sec / 1024.0);
    }
    return wxString::Format("%.1f KB/s", kb_per_sec);
}

wxString FormatUptime(long uptime_seconds) {
    if (uptime_seconds < 0) {
        return "Unknown";
    }
    const long days = uptime_seconds / 86400;
    const long hours = (uptime_seconds % 86400) / 3600;
    const long mins = (uptime_seconds % 3600) / 60;
    if (days > 0) {
        return wxString::Format("%ldd %ldh %ldm", days, hours, mins);
    }
    if (hours > 0) {
        return wxString::Format("%ldh %ldm", hours, mins);
    }
    return wxString::Format("%ldm", mins);
}

wxString FindAppIconPath() {
    const wxString exeDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
    const std::vector<wxString> candidates = {
        // Use high-res PNG for wxWidgets raster rendering (sidebar, dialogs, X11 SetIcons)
        // since assets/sysmon.svg embeds a raster <image> unsupported by wxWidgets's NanoSVG.
        exeDir + "/../share/icons/hicolor/256x256/apps/sysmon.png",
        exeDir + "/assets/sysmon.png",
        exeDir + "/../assets/sysmon.png",
        wxGetCwd() + "/assets/sysmon.png",
        wxGetCwd() + "/docs/sysmon.png",
        "/usr/share/icons/hicolor/256x256/apps/sysmon.png",
        "/usr/share/pixmaps/sysmon.png",
        exeDir + "/../assets/sysmon.ico",
        wxGetCwd() + "/assets/sysmon.ico",
    };
    for (const auto &path : candidates) {
        if (wxFileExists(path)) {
            return path;
        }
    }
    return wxEmptyString;
}

void EnsureWaylandDesktopIcon() {
    namespace fs = std::filesystem;
    std::error_code ec;
    // If already installed system-wide, Wayland compositors find it automatically.
    if (fs::is_regular_file("/usr/share/applications/sysmon.desktop", ec) &&
        (fs::is_regular_file("/usr/share/icons/hicolor/scalable/apps/sysmon.svg", ec) ||
         fs::is_regular_file("/usr/share/icons/hicolor/256x256/apps/sysmon.png", ec))) {
        return;
    }
    const char *home = std::getenv("HOME");
    if (!home || !*home) {
        return;
    }

    const wxString exeDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
    const std::vector<wxString> svg_candidates = {
        exeDir + "/../share/icons/hicolor/scalable/apps/sysmon.svg",
        exeDir + "/assets/sysmon.svg",
        exeDir + "/../assets/sysmon.svg",
        wxGetCwd() + "/assets/sysmon.svg",
        "/usr/share/icons/hicolor/scalable/apps/sysmon.svg",
    };
    wxString icon_src;
    for (const auto &p : svg_candidates) {
        if (wxFileExists(p)) {
            icon_src = p;
            break;
        }
    }
    if (icon_src.IsEmpty()) {
        icon_src = FindAppIconPath();
    }
    if (icon_src.IsEmpty()) {
        return;
    }

    const fs::path data_home = fs::path(home) / ".local" / "share";
    const bool is_svg = icon_src.Lower().EndsWith(".svg");
    const fs::path icon_dir = is_svg ? (data_home / "icons" / "hicolor" / "scalable" / "apps")
                                     : (data_home / "icons" / "hicolor" / "256x256" / "apps");
    const fs::path icon_dst = icon_dir / (is_svg ? "sysmon.svg" : "sysmon.png");
    fs::create_directories(icon_dir, ec);
    if (!fs::is_regular_file(icon_dst, ec)) {
        fs::copy_file(icon_src.ToStdString(), icon_dst, fs::copy_options::overwrite_existing, ec);
    }

    const fs::path apps_dir = data_home / "applications";
    const fs::path desktop_dst = apps_dir / "sysmon.desktop";
    if (!fs::is_regular_file(desktop_dst, ec)) {
        fs::create_directories(apps_dir, ec);
        std::ofstream out(desktop_dst);
        if (out) {
            out << "[Desktop Entry]\n"
                << "Name=SysMon\n"
                << "GenericName=System Monitor\n"
                << "Comment=Linux system monitor\n"
                << "Exec=" << wxStandardPaths::Get().GetExecutablePath().ToStdString() << "\n"
                << "Icon=sysmon\n"
                << "Terminal=false\n"
                << "Type=Application\n"
                << "Categories=System;Monitor;Utility;\n"
                << "StartupWMClass=sysmon\n";
        }
    }
}

wxBitmap LoadCircularBitmap(const wxString &path, int diameter_px) {
    if (path.IsEmpty() || !wxFileExists(path) || diameter_px <= 0) {
        return wxNullBitmap;
    }
    wxImage img;
    if (path.Lower().EndsWith(".svg")) {
        wxLogNull no_log;
        auto bundle = wxBitmapBundle::FromSVGFile(path, wxSize(diameter_px, diameter_px));
        if (!bundle.IsOk()) {
            return wxNullBitmap;
        }
        wxBitmap bmp = bundle.GetBitmap(wxSize(diameter_px, diameter_px));
        if (!bmp.IsOk()) {
            return wxNullBitmap;
        }
        img = bmp.ConvertToImage();
    } else if (!img.LoadFile(path, wxBITMAP_TYPE_ANY) || !img.IsOk()) {
        return wxNullBitmap;
    }

    // Center-crop to square
    const int w = img.GetWidth();
    const int h = img.GetHeight();
    const int side = std::min(w, h);
    if (w != h) {
        img = img.GetSubImage(wxRect((w - side) / 2, (h - side) / 2, side, side));
    }
    img = img.Rescale(diameter_px, diameter_px, wxIMAGE_QUALITY_HIGH);
    if (!img.HasAlpha()) {
        img.InitAlpha();
    }

    // Smooth circular alpha mask
    const double cx = (diameter_px - 1) * 0.5;
    const double cy = (diameter_px - 1) * 0.5;
    const double r = diameter_px * 0.5;
    unsigned char *alpha = img.GetAlpha();
    for (int y = 0; y < diameter_px; ++y) {
        for (int x = 0; x < diameter_px; ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double dist = std::sqrt(dx * dx + dy * dy);
            const std::size_t idx = static_cast<std::size_t>(y) * diameter_px + x;
            if (dist >= r) {
                alpha[idx] = 0;
            } else if (dist > r - 1.2) {
                const double factor = std::clamp((r - dist) / 1.2, 0.0, 1.0);
                alpha[idx] = static_cast<unsigned char>(alpha[idx] * factor);
            }
        }
    }
    return wxBitmap(img);
}

wxIcon LoadAppIcon() {
    const wxString path = FindAppIconPath();
    if (path.IsEmpty()) {
        return wxNullIcon;
    }
    wxBitmap bmp = LoadCircularBitmap(path, 128);
    if (!bmp.IsOk()) {
        return wxNullIcon;
    }
    wxIcon icon;
    icon.CopyFromBitmap(bmp);
    return icon;
}

wxIconBundle LoadAppIconBundle() {
    wxIconBundle bundle;
    const wxString path = FindAppIconPath();
    if (path.IsEmpty()) {
        return bundle;
    }
    constexpr std::array<int, 7> kSizes = {16, 24, 32, 48, 64, 128, 256};
    for (int sz : kSizes) {
        wxBitmap bmp = LoadCircularBitmap(path, sz);
        if (bmp.IsOk()) {
            wxIcon icon;
            icon.CopyFromBitmap(bmp);
            if (icon.IsOk()) {
                bundle.AddIcon(icon);
            }
        }
    }
    return bundle;
}

wxBitmap LoadOsLogoBitmap(const std::string &os_id, const std::string &os_logo_hint,
                          const std::string &distro_name, int size_px) {
    if (size_px <= 0) {
        return wxNullBitmap;
    }

    auto to_lower = [](std::string s) {
        for (char &c : s) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };

    const std::string id_low = to_lower(os_id);
    const std::string logo_low = to_lower(os_logo_hint);

    // 1. Build prioritized list of system icon names for this distro
    std::vector<std::string> icon_names;
    auto push_unique = [&](const std::string &name) {
        if (!name.empty() &&
            std::find(icon_names.begin(), icon_names.end(), name) == icon_names.end()) {
            icon_names.push_back(name);
        }
    };
    push_unique(os_logo_hint);
    push_unique(logo_low);
    if (!id_low.empty()) {
        push_unique(id_low);
        push_unique(id_low + "-logo");
        push_unique(id_low + "-logo-icon");
        push_unique("distributor-logo-" + id_low);
        push_unique("start-here-" + id_low);
    }
    push_unique("distributor-logo");

    static const std::array<std::string, 15> kIconDirs = {
        "/usr/share/icons",
        "/usr/share/pixmaps",
        "/usr/share/icons/hicolor/scalable/apps",
        "/usr/share/icons/hicolor/256x256/apps",
        "/usr/share/icons/hicolor/128x128/apps",
        "/usr/share/icons/hicolor/96x96/apps",
        "/usr/share/icons/hicolor/64x64/apps",
        "/usr/share/icons/hicolor/48x48/apps",
        "/usr/share/icons/hicolor/scalable/places",
        "/usr/share/icons/hicolor/128x128/places",
        "/usr/share/icons/hicolor/64x64/places",
        "/usr/share/icons/breeze/places/64",
        "/usr/share/icons/Papirus/64x64/apps",
        "/usr/share/icons/Adwaita/scalable/places",
        "/usr/share/icons/char-white/apps/16",
    };
    static const std::array<std::string, 4> kExts = {".svg", ".png", ".xpm", ""};

    std::error_code ec;
    for (const auto &name : icon_names) {
        // Direct absolute path check
        if (!name.empty() && name.front() == '/' && std::filesystem::is_regular_file(name, ec)) {
            wxLogNull no_log;
            if (name.ends_with(".svg")) {
                auto bundle = wxBitmapBundle::FromSVGFile(wxString::FromUTF8(name),
                                                          wxSize(size_px, size_px));
                if (bundle.IsOk()) {
                    return bundle.GetBitmap(wxSize(size_px, size_px));
                }
            } else {
                wxImage img;
                if (img.LoadFile(wxString::FromUTF8(name)) && img.IsOk()) {
                    img.Rescale(size_px, size_px, wxIMAGE_QUALITY_HIGH);
                    return wxBitmap(img);
                }
            }
        }

        for (const auto &dir : kIconDirs) {
            if (!std::filesystem::is_directory(dir, ec)) {
                continue;
            }
            for (const auto &ext : kExts) {
                const std::string candidate = dir + "/" + name + ext;
                if (!std::filesystem::is_regular_file(candidate, ec)) {
                    continue;
                }
                wxLogNull no_log;
                if (candidate.ends_with(".svg")) {
                    auto bundle = wxBitmapBundle::FromSVGFile(wxString::FromUTF8(candidate),
                                                              wxSize(size_px, size_px));
                    if (bundle.IsOk()) {
                        return bundle.GetBitmap(wxSize(size_px, size_px));
                    }
                } else {
                    wxImage img;
                    if (img.LoadFile(wxString::FromUTF8(candidate)) && img.IsOk()) {
                        const double scale =
                            std::min(static_cast<double>(size_px) / std::max(1, img.GetWidth()),
                                     static_cast<double>(size_px) / std::max(1, img.GetHeight()));
                        const int nw = std::max(1, static_cast<int>(std::round(img.GetWidth() * scale)));
                        const int nh = std::max(1, static_cast<int>(std::round(img.GetHeight() * scale)));
                        img.Rescale(nw, nh, wxIMAGE_QUALITY_HIGH);
                        return wxBitmap(img);
                    }
                }
            }
        }
    }

    // 2. Fallback: Crisp Apple-HIG distro-branded vector emblem (works on every OS / minimal container)
    wxColour brand(14, 165, 233);  // Default Light Blue
    std::string glyph = "L";
    if (id_low.find("cachy") != std::string::npos) {
        brand = wxColour(0, 170, 136);
        glyph = "C";
    } else if (id_low == "arch" || id_low.find("arch") != std::string::npos) {
        brand = wxColour(23, 147, 209);
        glyph = "A";
    } else if (id_low.find("ubuntu") != std::string::npos) {
        brand = wxColour(233, 84, 32);
        glyph = "U";
    } else if (id_low.find("fedora") != std::string::npos) {
        brand = wxColour(60, 110, 180);
        glyph = "f";
    } else if (id_low.find("debian") != std::string::npos) {
        brand = wxColour(168, 0, 48);
        glyph = "D";
    } else if (id_low.find("mint") != std::string::npos) {
        brand = wxColour(135, 207, 62);
        glyph = "M";
    } else if (id_low.find("manjaro") != std::string::npos) {
        brand = wxColour(53, 191, 92);
        glyph = "M";
    } else if (id_low.find("suse") != std::string::npos) {
        brand = wxColour(115, 186, 37);
        glyph = "S";
    } else if (id_low.find("nix") != std::string::npos) {
        brand = wxColour(82, 119, 195);
        glyph = "N";
    } else if (id_low.find("pop") != std::string::npos) {
        brand = wxColour(72, 185, 199);
        glyph = "P";
    } else if (id_low.find("endeavour") != std::string::npos) {
        brand = wxColour(127, 127, 255);
        glyph = "E";
    } else if (id_low.find("gentoo") != std::string::npos) {
        brand = wxColour(84, 72, 122);
        glyph = "G";
    } else if (id_low.find("alma") != std::string::npos ||
               id_low.find("rocky") != std::string::npos ||
               id_low.find("rhel") != std::string::npos) {
        brand = wxColour(220, 38, 38);
        glyph = id_low.empty() ? "R" : std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(id_low[0]))));
    } else if (!distro_name.empty()) {
        glyph = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(distro_name[0]))));
    }

    wxBitmap bmp(size_px, size_px, 32);
    bmp.UseAlpha();
    wxMemoryDC dc(bmp);
    dc.SetBackground(*wxTRANSPARENT_BRUSH);
    dc.Clear();

    if (auto *gc = wxGraphicsContext::Create(dc)) {
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        const double pad = 4.0;
        const double d = size_px - (2.0 * pad);
        gc->SetBrush(wxBrush(wxColour(brand.Red(), brand.Green(), brand.Blue(), 34)));
        gc->SetPen(wxPen(wxColour(brand.Red(), brand.Green(), brand.Blue(), 160), 2.5));
        gc->DrawEllipse(pad, pad, d, d);

        gc->SetFont(wxFont(wxFontInfo(size_px / 3).Bold().Family(wxFONTFAMILY_SWISS)), brand);
        double tw = 0.0;
        double th = 0.0;
        const wxString txt = wxString::FromUTF8(glyph);
        gc->GetTextExtent(txt, &tw, &th);
        gc->DrawText(txt, (size_px - tw) * 0.5, (size_px - th) * 0.5);
        delete gc;
    }
    dc.SelectObject(wxNullBitmap);
    return bmp;
}

long RunCommand(const wxString &cmd, wxArrayString &stdout_lines) {
    stdout_lines.Clear();
    const std::string shell_cmd = cmd.ToStdString() + " 2>/dev/null";
    FILE *pipe = ::popen(shell_cmd.c_str(), "r");
    if (!pipe) {
        return -1;
    }

    std::string line_buf;
    std::array<char, 4096> chunk{};
    while (std::fgets(chunk.data(), static_cast<int>(chunk.size()), pipe) != nullptr) {
        line_buf.append(chunk.data());
        if (!line_buf.empty() && line_buf.back() == '\n') {
            line_buf.pop_back();
            if (!line_buf.empty() && line_buf.back() == '\r') {
                line_buf.pop_back();
            }
            stdout_lines.Add(wxString::FromUTF8(line_buf));
            line_buf.clear();
        }
    }
    if (!line_buf.empty()) {
        stdout_lines.Add(wxString::FromUTF8(line_buf));
    }

    const int status = ::pclose(pipe);
    if (status == -1) {
        return -1;
    }
    if (WIFEXITED(status)) {
        return static_cast<long>(WEXITSTATUS(status));
    }
    return status;
}

}  // namespace sysmon::utils
