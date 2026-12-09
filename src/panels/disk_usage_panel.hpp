#pragma once

#include "telemetry.hpp"
#include "theme.hpp"

#include <chartplus/kernel/chart_sunburst.hpp>
#include <chartplus/ui/wx/chartplus_wx.hpp>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/listctrl.h>
#include <wx/panel.h>
#include <wx/stattext.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace sysmon::panels {

class DiskUsagePanel final : public wxPanel {
public:
    explicit DiskUsagePanel(wxWindow *parent);
    ~DiskUsagePanel() override;

    void RefreshNow();
    void ApplyTheme();

private:
    void BuildUi();
    void PopulateMounts();
    void StartScan(const std::string &path);
    void CancelActiveScan();
    void ApplyScanResult(std::uint64_t gen, telemetry::DiskUsageScanResult result,
                         double elapsed_ms);
    void RepaintListTheme();

    void OnMountSelected(wxCommandEvent &evt);
    void OnBrowseFolder(wxCommandEvent &evt);
    void OnUpFolder(wxCommandEvent &evt);
    void OnItemActivated(wxListEvent &evt);
    void OnContextMenu(wxContextMenuEvent &evt);

    theme::HigPageHeader *m_header{nullptr};
    theme::HigCardPanel *m_chart_card{nullptr};
    theme::HigCardPanel *m_list_card{nullptr};
    wxStaticText *m_mount_lbl{nullptr};
    wxChoice *m_mount_choice{nullptr};
    wxButton *m_btn_up{nullptr};
    wxButton *m_btn_rescan{nullptr};
    wxButton *m_btn_cancel{nullptr};
    wxStaticText *m_status_lbl{nullptr};
    wxStaticText *m_kpi_lbl{nullptr};

    wxChartPlusCtrl *m_sunburst_ctrl{nullptr};
    std::shared_ptr<chartplus::kernel::ChartSunburst> m_sunburst_chart;
    wxListCtrl *m_list{nullptr};

    std::vector<telemetry::MountPointInfo> m_mounts;
    std::vector<std::string> m_choice_paths;
    std::vector<telemetry::DiskUsageNode> m_current_children;
    std::string m_current_path;

    std::atomic<bool> m_cancel_flag{false};
    std::atomic<std::uint64_t> m_scan_gen{0};
    std::jthread m_worker;
};

}  // namespace sysmon::panels
