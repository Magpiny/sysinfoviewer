#include "panels/apps_panel.hpp"

#include <wx/button.h>
#include <wx/clipbrd.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>

#include <algorithm>

namespace sysmon::panels {

namespace {

enum {
    ID_APP_DETAILS = wxID_HIGHEST + 600,
    ID_APP_COPY_NAME,
    ID_APP_OPEN_URL,
};

constexpr int kColUrl = 7;

bool IsHttpUrl(const wxString &url) {
    return url.StartsWith("http://") || url.StartsWith("https://");
}

}  // namespace

AppsPanel::AppsPanel(wxWindow *parent) : wxPanel(parent, wxID_ANY) {
    BuildUi();
    ApplyTheme();
    RefreshNow();
}

AppsPanel::~AppsPanel() {
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void AppsPanel::BuildUi() {
    auto *root = new wxBoxSizer(wxVERTICAL);

    auto *header_row = new wxBoxSizer(wxHORIZONTAL);
    m_header = new theme::HigPageHeader(
        this, "Installed Applications",
        "Browse packages with clickable URLs, install reasons, licenses, sizes, and dependencies");
    header_row->Add(m_header, 1, wxALIGN_CENTER_VERTICAL);
    m_summary = new wxStaticText(this, wxID_ANY, "Scanning packages...");
    m_summary->SetFont(theme::FontSection(11));
    header_row->Add(m_summary, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 16);
    root->Add(header_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 24);
    root->AddSpacer(14);

    // Toolbar
    auto *toolbar = new wxBoxSizer(wxHORIZONTAL);
    m_search = new wxSearchCtrl(this, wxID_ANY, "", wxDefaultPosition, wxSize(340, -1));
    m_search->SetFont(theme::FontBody(10));
    m_search->ShowSearchButton(true);
    m_search->ShowCancelButton(true);
    m_search->SetDescriptiveText("Search by name, license, dependency, reason, or URL...");
    m_search->Bind(wxEVT_TEXT, [this](wxCommandEvent &) { PopulateTable(); });
    m_search->Bind(wxEVT_SEARCHCTRL_CANCEL_BTN, [this](wxCommandEvent &) {
        m_search->Clear();
        PopulateTable();
    });
    toolbar->Add(m_search, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);

    auto *btn_refresh = new wxButton(this, wxID_ANY, "Refresh Packages");
    btn_refresh->SetFont(theme::FontBody(10));
    btn_refresh->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { RefreshNow(); });
    toolbar->Add(btn_refresh, 0);

    root->Add(toolbar, 0, wxEXPAND | wxLEFT | wxRIGHT, 24);
    root->AddSpacer(12);

    // Main Table Card
    m_card = new theme::HigCardPanel(this);
    m_list = new wxListCtrl(m_card, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                            wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_HRULES | wxBORDER_NONE);
    m_list->SetFont(theme::FontBody(10));

    m_list->InsertColumn(0, "Package Name", wxLIST_FORMAT_LEFT, 180);
    m_list->InsertColumn(1, "Version", wxLIST_FORMAT_LEFT, 120);
    m_list->InsertColumn(2, "Arch", wxLIST_FORMAT_LEFT, 80);
    m_list->InsertColumn(3, "Size", wxLIST_FORMAT_RIGHT, 90);
    m_list->InsertColumn(4, "Install Reason", wxLIST_FORMAT_LEFT, 145);
    m_list->InsertColumn(5, "License", wxLIST_FORMAT_LEFT, 115);
    m_list->InsertColumn(6, "Dependencies", wxLIST_FORMAT_LEFT, 190);
    m_list->InsertColumn(7, "URL (Click to Open)", wxLIST_FORMAT_LEFT, 210);
    m_list->InsertColumn(8, "Description", wxLIST_FORMAT_LEFT, 250);

    m_list->Bind(wxEVT_LIST_COL_CLICK, &AppsPanel::OnColumnClick, this);
    m_list->Bind(wxEVT_LIST_ITEM_SELECTED, &AppsPanel::OnItemSelected, this);
    m_list->Bind(wxEVT_LIST_ITEM_ACTIVATED, &AppsPanel::OnItemActivated, this);
    m_list->Bind(wxEVT_LEFT_UP, &AppsPanel::OnListLeftUp, this);
    m_list->Bind(wxEVT_CONTEXT_MENU, &AppsPanel::OnContextMenu, this);

    m_card->Body()->Add(m_list, 1, wxEXPAND | wxTOP, 8);
    root->Add(m_card, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 14);

    // Bottom Clickable Inspector Strip
    m_inspector_card = new theme::HigCardPanel(this);
    auto *insp_row = new wxBoxSizer(wxHORIZONTAL);
    m_insp_meta = new wxStaticText(
        m_inspector_card, wxID_ANY,
        "Select any package above to inspect its full metadata or click its URL to open.");
    m_insp_meta->SetFont(theme::FontBody(10));
    insp_row->Add(m_insp_meta, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);

    m_insp_url = new wxHyperlinkCtrl(m_inspector_card, wxID_ANY, "", "");
    m_insp_url->SetFont(theme::FontSection(10));
    m_insp_url->Hide();
    insp_row->Add(m_insp_url, 0, wxALIGN_CENTER_VERTICAL);

    m_inspector_card->Body()->Add(insp_row, 0, wxEXPAND | wxTOP, 8);
    root->Add(m_inspector_card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 24);

    SetSizer(root);
}

void AppsPanel::ApplyTheme() {
    const auto &p = theme::Current();
    SetBackgroundColour(p.canvas_bg);
    if (m_header) m_header->ApplyTheme();
    if (m_card) m_card->ApplyTheme();
    if (m_inspector_card) m_inspector_card->ApplyTheme();
    if (m_summary) m_summary->SetForegroundColour(p.accent);
    if (m_insp_meta) m_insp_meta->SetForegroundColour(p.text_secondary);
    if (m_insp_url) {
        m_insp_url->SetBackgroundColour(p.card_bg);
        m_insp_url->SetNormalColour(p.accent);
        m_insp_url->SetHoverColour(p.accent_soft);
        m_insp_url->SetVisitedColour(p.accent);
    }
    if (m_list) {
        m_list->SetBackgroundColour(p.card_bg);
        m_list->SetForegroundColour(p.text_primary);
        PopulateTable();
    }
    Refresh(true);
}

void AppsPanel::RefreshNow() {
    if (m_loading.exchange(true)) {
        return;
    }
    if (m_worker.joinable()) {
        m_worker.join();
    }
    m_summary->SetLabel("Loading packages...");
    m_worker = std::thread([this]() {
        wxString mgr;
        auto apps = telemetry::ReadInstalledApps(mgr);
        CallAfter([this, apps = std::move(apps), mgr]() mutable {
            m_all_apps = std::move(apps);
            m_manager_name = mgr;
            m_loading.store(false);
            PopulateTable();
        });
    });
}

void AppsPanel::SortData() {
    std::stable_sort(m_filtered_apps.begin(), m_filtered_apps.end(),
                     [this](const telemetry::InstalledAppInfo &a,
                            const telemetry::InstalledAppInfo &b) {
                         int cmp = 0;
                         switch (m_sort_col) {
                             case 0: cmp = a.name.CmpNoCase(b.name); break;
                             case 1: cmp = a.version.CmpNoCase(b.version); break;
                             case 2: cmp = a.architecture.CmpNoCase(b.architecture); break;
                             case 3: cmp = a.size.CmpNoCase(b.size); break;
                             case 4: cmp = a.install_reason.CmpNoCase(b.install_reason); break;
                             case 5: cmp = a.licenses.CmpNoCase(b.licenses); break;
                             case 6: cmp = a.depends_on.CmpNoCase(b.depends_on); break;
                             case 7: cmp = a.url.CmpNoCase(b.url); break;
                             case 8: cmp = a.description.CmpNoCase(b.description); break;
                             default: break;
                         }
                         return m_sort_asc ? (cmp < 0) : (cmp > 0);
                     });
}

void AppsPanel::PopulateTable() {
    const auto &pal = theme::Current();
    const wxString query = m_search->GetValue().Lower().Trim(true).Trim(false);
    m_filtered_apps.clear();
    m_filtered_apps.reserve(m_all_apps.size());

    for (const auto &app : m_all_apps) {
        if (query.IsEmpty() || app.name.Lower().Contains(query) ||
            app.description.Lower().Contains(query) || app.version.Lower().Contains(query) ||
            app.architecture.Lower().Contains(query) || app.licenses.Lower().Contains(query) ||
            app.install_reason.Lower().Contains(query) || app.depends_on.Lower().Contains(query) ||
            app.url.Lower().Contains(query)) {
            m_filtered_apps.push_back(app);
        }
    }

    SortData();

    m_list->Freeze();
    m_list->DeleteAllItems();
    for (std::size_t i = 0; i < m_filtered_apps.size(); ++i) {
        const auto &a = m_filtered_apps[i];
        const long row = m_list->InsertItem(static_cast<long>(i), a.name);
        m_list->SetItem(row, 1, a.version);
        m_list->SetItem(row, 2, a.architecture);
        m_list->SetItem(row, 3, a.size);
        m_list->SetItem(row, 4, a.install_reason);
        m_list->SetItem(row, 5, a.licenses);
        m_list->SetItem(row, 6, a.depends_on);
        m_list->SetItem(row, 7, a.url);
        m_list->SetItem(row, 8, a.description);
        m_list->SetItemTextColour(row, pal.text_primary);
        m_list->SetItemBackgroundColour(row, (i % 2 == 1) ? pal.row_alt : pal.card_bg);
    }
    m_list->Thaw();

    m_summary->SetLabel(wxString::Format("%zu / %zu packages  (%s)", m_filtered_apps.size(),
                                         m_all_apps.size(), m_manager_name));
}

void AppsPanel::UpdateInspector(long row_idx) {
    if (row_idx < 0 || static_cast<std::size_t>(row_idx) >= m_filtered_apps.size()) {
        return;
    }
    const auto &a = m_filtered_apps[static_cast<std::size_t>(row_idx)];
    wxString deps = a.depends_on;
    if (deps.Length() > 110) {
        deps = deps.Left(107) + "...";
    }
    wxString summary;
    summary << a.name << " " << a.version
            << "   |   Arch: "
            << (a.architecture.IsEmpty() ? wxString("N/A") : a.architecture)
            << "   |   Size: " << (a.size.IsEmpty() ? wxString("N/A") : a.size)
            << "   |   Reason: "
            << (a.install_reason.IsEmpty() ? wxString("N/A") : a.install_reason)
            << "   |   License: " << (a.licenses.IsEmpty() ? wxString("N/A") : a.licenses) << "\n"
            << "Deps: " << (deps.IsEmpty() ? wxString("None") : deps);
    m_insp_meta->SetLabel(summary);

    if (IsHttpUrl(a.url)) {
        m_insp_url->SetLabel(a.url);
        m_insp_url->SetURL(a.url);
        m_insp_url->Show();
    } else {
        m_insp_url->Hide();
    }
    m_inspector_card->Layout();
    Layout();
}

void AppsPanel::OnColumnClick(wxListEvent &evt) {
    const int col = evt.GetColumn();
    if (col == m_sort_col) {
        m_sort_asc = !m_sort_asc;
    } else {
        m_sort_col = col;
        m_sort_asc = true;
    }
    PopulateTable();
}

void AppsPanel::OnItemSelected(wxListEvent &evt) {
    UpdateInspector(evt.GetIndex());
}

void AppsPanel::OnListLeftUp(wxMouseEvent &evt) {
    evt.Skip();
    int flags = 0;
    long subitem = -1;
    const long row = m_list->HitTest(evt.GetPosition(), flags, &subitem);
    if (row < 0 || static_cast<std::size_t>(row) >= m_filtered_apps.size()) {
        return;
    }
    // Check if the click landed inside the URL column
    int col_x = 0;
    for (int c = 0; c < kColUrl; ++c) {
        col_x += m_list->GetColumnWidth(c);
    }
    const int url_w = m_list->GetColumnWidth(kColUrl);
    const int click_x = evt.GetPosition().x + m_list->GetScrollPos(wxHORIZONTAL);
    if (click_x >= col_x && click_x <= col_x + url_w) {
        const wxString &url = m_filtered_apps[static_cast<std::size_t>(row)].url;
        if (IsHttpUrl(url)) {
            wxLaunchDefaultBrowser(url);
        }
    }
}

void AppsPanel::ShowSelectedDetails() {
    const long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filtered_apps.size()) {
        return;
    }
    const auto &a = m_filtered_apps[static_cast<std::size_t>(sel)];
    const wxString dot = wxString::FromUTF8("  \xE2\x80\xA2  ");
    const wxString subtitle =
        wxString("Version ") + a.version + dot + a.architecture + dot + m_manager_name;

    const std::vector<theme::DetailRow> rows = {
        {"Installed Size", a.size, false},
        {"Install Date", a.install_date, false},
        {"Install Reason", a.install_reason, false},
        {"License", a.licenses, false},
        {"Homepage", a.url, true},
    };
    std::vector<theme::DetailBlock> blocks;
    if (!a.description.IsEmpty()) {
        blocks.push_back({"Description", a.description, false});
    }
    if (!a.depends_on.IsEmpty()) {
        blocks.push_back({"Dependencies", a.depends_on, true});
    }

    theme::ShowDetailDialog(this, "Package Details - " + a.name, a.name, subtitle, rows, blocks);
}

void AppsPanel::OnItemActivated(wxListEvent &) {
    ShowSelectedDetails();
}

void AppsPanel::OnContextMenu(wxContextMenuEvent &) {
    const long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filtered_apps.size()) {
        return;
    }
    const auto &a = m_filtered_apps[static_cast<std::size_t>(sel)];

    wxMenu menu;
    menu.Append(ID_APP_DETAILS, "Package Details");
    menu.Append(ID_APP_COPY_NAME, "Copy Package Name");
    if (IsHttpUrl(a.url)) {
        menu.Append(ID_APP_OPEN_URL, "Open Project URL");
    }

    menu.Bind(wxEVT_MENU, [this](wxCommandEvent &) { ShowSelectedDetails(); }, ID_APP_DETAILS);
    menu.Bind(wxEVT_MENU,
              [name = a.name](wxCommandEvent &) {
                  if (wxTheClipboard->Open()) {
                      wxTheClipboard->SetData(new wxTextDataObject(name));
                      wxTheClipboard->Close();
                  }
              },
              ID_APP_COPY_NAME);
    menu.Bind(wxEVT_MENU,
              [url = a.url](wxCommandEvent &) { wxLaunchDefaultBrowser(url); },
              ID_APP_OPEN_URL);

    PopupMenu(&menu);
}

}  // namespace sysmon::panels
