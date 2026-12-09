#include "telemetry.hpp"
#include "test_framework.hpp"
#include "utils.hpp"

#include <chartplus/geometry/viewport.hpp>
#include <chartplus/kernel/chart_pie.hpp>
#include <chartplus/kernel/chart_sunburst.hpp>
#include <chartplus/render/frame_list.hpp>
#include <wx/init.h>

#include <array>
#include <limits>
#include <thread>

using namespace sysmon;

SYSMON_TEST(RegressionMountLabelFormatSafety) {
    // Regression for wxFormatString::AsWChar() crash with non-ASCII format strings
    const wxString formatted = wxString::Format("%s  [%s - %s / %s (%.0f%%)]",
                                                wxString::FromUTF8("/mnt/data"),
                                                wxString::FromUTF8("btrfs"),
                                                utils::FormatBytes(50ULL * 1024 * 1024 * 1024),
                                                utils::FormatBytes(200ULL * 1024 * 1024 * 1024),
                                                25.0);
    EXPECT_STR_CONTAINS(formatted.ToStdString(), "/mnt/data");
    EXPECT_STR_CONTAINS(formatted.ToStdString(), "btrfs");
}

SYSMON_TEST(RegressionInstalledAppsBackgroundThread) {
    // Regression: ReadInstalledApps on a worker std::thread must never hang
    wxString mgr;
    std::vector<telemetry::InstalledAppInfo> apps;
    std::thread worker([&]() { apps = telemetry::ReadInstalledApps(mgr); });
    worker.join();
    EXPECT_FALSE(mgr.IsEmpty());
}

SYSMON_TEST(EdgeCaseLargeByteFormattingAndMissingFile) {
    const wxString huge = utils::FormatBytes(std::numeric_limits<std::uint64_t>::max());
    EXPECT_FALSE(huge.IsEmpty());
    EXPECT_EQ(utils::ReadFirstLine("/nonexistent/sysmon/path/xyz"), std::string(""));
}

SYSMON_TEST(RegressionRadialChartsBuildCleanly) {
    chartplus::kernel::ChartConfig cfg;
    cfg.m_theme_preset = chartplus::kernel::ThemePreset::CLINICAL_LIGHT;
    cfg.m_show_grid = false;
    cfg.m_highlight_zero_origin = false;

    chartplus::kernel::PieChartOptions pie_opts;
    pie_opts.m_inner_radius_ratio = 0.62;
    chartplus::kernel::ChartPie pie(cfg, pie_opts);
    std::array<chartplus::kernel::PieSliceSpec, 2> slices = {{
        {"Active", 42.0, std::nullopt, false, true},
        {"Idle", 58.0, std::nullopt, false, true},
    }};
    EXPECT_TRUE(pie.SetSlices(slices).has_value());

    const auto vp = chartplus::geometry::Viewport::Create(400.0, 300.0);
    EXPECT_TRUE(vp.has_value());
    chartplus::render::FrameList pie_frame(*vp);
    EXPECT_TRUE(pie.BuildFrame(*vp, pie_frame).has_value());
    EXPECT_FALSE(pie_frame.Commands().empty());

    chartplus::kernel::SunburstOptions sb_opts;
    chartplus::kernel::ChartSunburst sb(cfg, sb_opts);
    EXPECT_TRUE(sb.AddNode({.m_id = "r0", .m_parent_id = "", .m_label = "home", .m_value = 0.0})
                    .has_value());
    EXPECT_TRUE(sb.AddNode({.m_id = "r1", .m_parent_id = "r0", .m_label = "src", .m_value = 50.0})
                    .has_value());
    chartplus::render::FrameList sb_frame(*vp);
    EXPECT_TRUE(sb.BuildFrame(*vp, sb_frame).has_value());
    EXPECT_FALSE(sb_frame.Commands().empty());
}

int main() {
    wxInitializer wx_init;
    return sysmon::test::RunAll("SysMon Regression & Edge-Case Tests");
}
