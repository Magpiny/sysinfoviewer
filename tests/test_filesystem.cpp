#include "telemetry.hpp"
#include "test_framework.hpp"

#include <wx/init.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;
using namespace sysmon;

namespace {

struct ScopedTempDir {
    fs::path path;
    explicit ScopedTempDir(const std::string &tag) {
        path = fs::temp_directory_path() /
               ("sysmon_test_" + tag + "_" + std::to_string(::getpid()));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteBytes(const fs::path &p, std::size_t size) {
    std::ofstream out(p, std::ios::binary);
    std::string buf(size, 'A');
    out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
}

std::uint64_t ActualDiskBytes(const fs::path &p) {
    struct stat st{};
    if (::lstat(p.c_str(), &st) != 0) return 0;
    return st.st_blocks > 0 ? static_cast<std::uint64_t>(st.st_blocks) * 512ULL
                            : static_cast<std::uint64_t>(st.st_size);
}

}  // namespace

SYSMON_TEST(ScanDiskUsageNestedTreeAndConservation) {
    ScopedTempDir tmp("nested");
    fs::create_directories(tmp.path / "alpha" / "sub1");
    fs::create_directories(tmp.path / "alpha" / "sub2");
    fs::create_directories(tmp.path / "beta");

    WriteBytes(tmp.path / "alpha" / "sub1" / "f1.bin", 64 * 1024);
    WriteBytes(tmp.path / "alpha" / "sub2" / "f2.bin", 32 * 1024);
    WriteBytes(tmp.path / "alpha" / "direct.bin", 16 * 1024);
    WriteBytes(tmp.path / "beta" / "b1.bin", 48 * 1024);
    WriteBytes(tmp.path / "rootfile.bin", 8 * 1024);

    const std::uint64_t expected_total =
        ActualDiskBytes(tmp.path / "alpha" / "sub1" / "f1.bin") +
        ActualDiskBytes(tmp.path / "alpha" / "sub2" / "f2.bin") +
        ActualDiskBytes(tmp.path / "alpha" / "direct.bin") +
        ActualDiskBytes(tmp.path / "beta" / "b1.bin") +
        ActualDiskBytes(tmp.path / "rootfile.bin");

    std::atomic<bool> cancel{false};
    const auto res = telemetry::ScanDiskUsage(tmp.path.string(), cancel);

    EXPECT_FALSE(res.cancelled);
    EXPECT_EQ(res.scanned_bytes, expected_total);
    EXPECT_EQ(res.direct_children.size(), std::size_t{3});
    // Sorted descending: alpha > beta > rootfile.bin
    EXPECT_EQ(res.direct_children[0].name, std::string("alpha"));
    EXPECT_EQ(res.direct_children[1].name, std::string("beta"));
    EXPECT_EQ(res.direct_children[2].name, std::string("rootfile.bin"));

    // Regression: EVERY sunburst node (including parents!) must have non-zero size_bytes
    std::unordered_map<std::string, std::uint64_t> node_sizes;
    std::unordered_map<std::string, std::uint64_t> child_sums;
    for (const auto &n : res.sunburst_nodes) {
        EXPECT_TRUE(n.size_bytes > 0);
        node_sizes[n.id] = n.size_bytes;
        if (!n.parent_id.empty()) {
            child_sums[n.parent_id] += n.size_bytes;
        }
    }
    // Conservation invariant: every expanded parent's children sum to the parent's size_bytes
    for (const auto &[pid, csum] : child_sums) {
        EXPECT_EQ(csum, node_sizes[pid]);
    }
}

SYSMON_TEST(ScanDiskUsageHardlinkDeduplication) {
    ScopedTempDir tmp("hardlink");
    const fs::path orig = tmp.path / "original.bin";
    const fs::path link_copy = tmp.path / "hardlinked.bin";
    WriteBytes(orig, 128 * 1024);
    EXPECT_EQ(::link(orig.c_str(), link_copy.c_str()), 0);

    std::atomic<bool> cancel{false};
    const auto res = telemetry::ScanDiskUsage(tmp.path.string(), cancel);
    EXPECT_EQ(res.scanned_bytes, ActualDiskBytes(orig));
}

SYSMON_TEST(ScanDiskUsageSymlinkLoopSafety) {
    ScopedTempDir tmp("symlink");
    fs::create_directories(tmp.path / "child");
    WriteBytes(tmp.path / "child" / "data.bin", 16 * 1024);
    std::error_code ec;
    fs::create_directory_symlink(tmp.path, tmp.path / "child" / "loop_back", ec);

    std::atomic<bool> cancel{false};
    const auto res = telemetry::ScanDiskUsage(tmp.path.string(), cancel);
    EXPECT_FALSE(res.cancelled);
    EXPECT_EQ(res.scanned_bytes, ActualDiskBytes(tmp.path / "child" / "data.bin"));
}

SYSMON_TEST(ScanDiskUsageCancellationAndEmptyEdgeCases) {
    ScopedTempDir tmp("cancel");
    WriteBytes(tmp.path / "file.bin", 32 * 1024);

    std::atomic<bool> cancel{true};
    const auto cancelled_res = telemetry::ScanDiskUsage(tmp.path.string(), cancel);
    EXPECT_TRUE(cancelled_res.cancelled);

    ScopedTempDir empty_dir("empty");
    std::atomic<bool> no_cancel{false};
    const auto empty_res = telemetry::ScanDiskUsage(empty_dir.path.string(), no_cancel);
    EXPECT_EQ(empty_res.scanned_bytes, std::uint64_t{0});
    EXPECT_TRUE(empty_res.sunburst_nodes.empty());

    const auto missing_res =
        telemetry::ScanDiskUsage("/nonexistent_sysmon_test_path_xyz", no_cancel);
    EXPECT_EQ(missing_res.scanned_bytes, std::uint64_t{0});
}

SYSMON_TEST(MountsAndStorageDevicesSanity) {
    const auto mounts = telemetry::ReadRealMounts();
    EXPECT_FALSE(mounts.empty());
    std::unordered_set<std::string> seen_devs;
    for (const auto &m : mounts) {
        EXPECT_LE(m.used_bytes, m.total_bytes);
        EXPECT_GE(m.used_pct, 0.0);
        EXPECT_LE(m.used_pct, 100.0);
        EXPECT_EQ(::access(m.mount_point.c_str(), R_OK | X_OK), 0);
        if (m.device.rfind("/dev/", 0) == 0) {
            EXPECT_TRUE(seen_devs.insert(m.device).second);
        }
    }

    const auto primary = telemetry::ReadPrimaryDiskSnapshot();
    EXPECT_GE(primary.used_pct, 0.0);
    EXPECT_LE(primary.used_pct, 100.0);

    const auto drives = telemetry::ReadStorageDevices();
    EXPECT_FALSE(drives.empty());
    for (const auto &d : drives) {
        EXPECT_LE(d.used_bytes, d.total_bytes);
        EXPECT_GE(d.used_pct, 0.0);
        EXPECT_LE(d.used_pct, 100.0);
        for (const auto &mp : d.mount_points) {
            EXPECT_TRUE(mp.find("\\x0a") == std::string::npos);
        }
    }
}

int main() {
    wxInitializer wx_init;
    return sysmon::test::RunAll("SysMon Filesystem & Disk Usage Tests");
}
