#include "telemetry.hpp"
#include "test_framework.hpp"

#include <wx/init.h>

#include <chrono>
#include <cmath>
#include <thread>
#include <unistd.h>

using namespace sysmon;

SYSMON_TEST(NetworkSamplerDeltaRates) {
    telemetry::NetworkSampler sampler;
    const auto n1 = sampler.Sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto n2 = sampler.Sample();

    EXPECT_TRUE(std::isfinite(n1.upload_kbps));
    EXPECT_TRUE(std::isfinite(n1.download_kbps));
    EXPECT_TRUE(std::isfinite(n2.upload_kbps));
    EXPECT_TRUE(std::isfinite(n2.download_kbps));
    EXPECT_GE(n2.upload_kbps, 0.0);
    EXPECT_GE(n2.download_kbps, 0.0);
    EXPECT_FALSE(n2.interface_name.empty());
}

SYSMON_TEST(ProcessListContainsSelf) {
    const auto procs = telemetry::ReadProcessList();
    EXPECT_FALSE(procs.empty());

    const long self_pid = static_cast<long>(::getpid());
    bool found_self = false;
    for (const auto &p : procs) {
        EXPECT_GE(p.cpu_pct, 0.0);
        EXPECT_GE(p.ram_pct, 0.0);
        EXPECT_GE(p.rss_kib, 0LL);
        if (p.pid == self_pid) {
            found_self = true;
        }
    }
    EXPECT_TRUE(found_self);
}

SYSMON_TEST(HardwareProbesDoNotCrash) {
    const auto mobo = telemetry::ReadMotherboardSnapshot();
    const auto gpu = telemetry::ReadGpuSnapshot();
    const auto bat = telemetry::ReadBatterySnapshot(false);
    const auto audio = telemetry::ReadAudioDevices();

    EXPECT_FALSE(gpu.vendor.empty());
    EXPECT_GE(bat.percentage, 0);
    EXPECT_LE(bat.percentage, 100);
    (void)mobo;
    (void)audio;
}

int main() {
    wxInitializer wx_init;
    return sysmon::test::RunAll("SysMon Network & Telemetry Tests");
}
