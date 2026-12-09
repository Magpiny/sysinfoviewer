#pragma once

#include "telemetry.hpp"
#include "theme.hpp"

#include <wx/hyperlink.h>
#include <wx/listctrl.h>
#include <wx/panel.h>
#include <wx/srchctrl.h>
#include <wx/stattext.h>

#include <atomic>
#include <thread>
#include <vector>

namespace sysmon::panels {

class AppsPanel final : public wxPanel {
public:
    explicit AppsPanel(wxWindow *parent);
    ~AppsPanel() override;

    void RefreshNow();
    void ApplyTheme();

private:
    void BuildUi();
    void PopulateTable();
    void SortData();
    void UpdateInspector(long row_idx);
    void ShowSelectedDetails();

    void OnColumnClick(wxListEvent &evt);
    void OnItemSelected(wxListEvent &evt);
    void OnItemActivated(wxListEvent &evt);
    void OnListLeftUp(wxMouseEvent &evt);
    void OnContextMenu(wxContextMenuEvent &evt);

    theme::HigPageHeader *m_header{nullptr};
    theme::HigCardPanel *m_card{nullptr};
    theme::HigCardPanel *m_inspector_card{nullptr};
    wxSearchCtrl *m_search{nullptr};
    wxStaticText *m_summary{nullptr};
    wxListCtrl *m_list{nullptr};

    wxStaticText *m_insp_meta{nullptr};
    wxHyperlinkCtrl *m_insp_url{nullptr};

    std::vector<telemetry::InstalledAppInfo> m_all_apps;
    std::vector<telemetry::InstalledAppInfo> m_filtered_apps;
    wxString m_manager_name{"detecting..."};
    int m_sort_col{0};
    bool m_sort_asc{true};

    std::atomic<bool> m_loading{false};
    std::thread m_worker;
};

}  // namespace sysmon::panels
