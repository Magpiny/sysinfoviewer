#include "panels/disk_usage_panel.hpp"

#include "utils.hpp"

#include <wx/clipbrd.h>
#include <wx/dirdlg.h>
#include <wx/menu.h>
#include <wx/sizer.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

namespace sysmon::panels {

namespace {

enum {
    ID_DU_SCAN_FOLDER = wxID_HIGHEST + 500,
    ID_DU_OPEN_FM,
    ID_DU_COPY_PATH,
};

std::shared_ptr<chartplus::kernel::ChartSunburst> CreateSunburstChart() {
    chartplus::kernel::ChartConfig cfg;
    cfg.m_title = "Disk Usage Sunburst";
    cfg.m_subtitle = "Concentric rings show top directories and nested space distribution";
    cfg.m_theme_preset = theme::Current().chart_preset;
    cfg.m_show_grid = false;
    cfg.m_highlight_zero_origin = false;
    cfg.m_show_legend = true;

    chartplus::kernel::SunburstOptions opts;
    opts.m_inner_radius_ratio = 0.22;
    opts.m_start_angle_deg = -90.0;
    opts.m_ring_gap_px = 2.0;
    opts.m_pad_angle_deg = 0.7;
    opts.m_show_labels = true;
    opts.m_show_values = false;

    return std::make_shared<chartplus::kernel::ChartSunburst>(cfg, opts);
}

}  // namespace

DiskUsagePanel::DiskUsagePanel(wxWindow *parent) : wxPanel(parent, wxID_ANY) {
    BuildUi();
    ApplyTheme();
    PopulateMounts();

    // Start by scanning the exact entry currently selected in the dropdown
    if (!m_choice_paths.empty()) {
        StartScan(m_choice_paths[0]);
    } else {
        StartScan("/");
    }
}

DiskUsagePanel::~DiskUsagePanel() {
    CancelActiveScan();
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void DiskUsagePanel::BuildUi() {
    auto *root = new wxBoxSizer(wxVERTICAL);

    // Header
    auto *header_row = new wxBoxSizer(wxHORIZONTAL);
    m_header = new theme::HigPageHeader(
        this, "Disk Usage",
        "Interactive Sunburst visualization of storage distribution across partitions and "
        "directories");
    header_row->Add(m_header, 1, wxALIGN_CENTER_VERTICAL);
    m_status_lbl = new wxStaticText(this, wxID_ANY, "Ready");
    m_status_lbl->SetFont(theme::FontSection(11));
    header_row->Add(m_status_lbl, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 16);
    root->Add(header_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 24);
    root->AddSpacer(14);

    // Toolbar
    auto *toolbar = new wxBoxSizer(wxHORIZONTAL);
    m_mount_lbl = new wxStaticText(this, wxID_ANY, "Partition:");
    m_mount_lbl->SetFont(theme::FontBody(10));
    toolbar->Add(m_mount_lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);

    m_mount_choice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(280, -1));
    m_mount_choice->SetFont(theme::FontBody(10));
    m_mount_choice->Bind(wxEVT_CHOICE, &DiskUsagePanel::OnMountSelected, this);
    toolbar->Add(m_mount_choice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);

    auto *btn_browse = new wxButton(this, wxID_ANY, "Browse Folder...");
    btn_browse->SetFont(theme::FontBody(10));
    btn_browse->Bind(wxEVT_BUTTON, &DiskUsagePanel::OnBrowseFolder, this);
    toolbar->Add(btn_browse, 0, wxRIGHT, 8);

    m_btn_up = new wxButton(this, wxID_ANY, "Up");
    m_btn_up->SetFont(theme::FontBody(10));
    m_btn_up->Bind(wxEVT_BUTTON, &DiskUsagePanel::OnUpFolder, this);
    toolbar->Add(m_btn_up, 0, wxRIGHT, 8);

    m_btn_rescan = new wxButton(this, wxID_ANY, "Rescan");
    m_btn_rescan->SetFont(theme::FontBody(10));
    m_btn_rescan->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { RefreshNow(); });
    toolbar->Add(m_btn_rescan, 0, wxRIGHT, 8);

    m_btn_cancel = new wxButton(this, wxID_ANY, "Cancel");
    m_btn_cancel->SetFont(theme::FontBody(10));
    m_btn_cancel->Enable(false);
    m_btn_cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CancelActiveScan(); });
    toolbar->Add(m_btn_cancel, 0);

    root->Add(toolbar, 0, wxEXPAND | wxLEFT | wxRIGHT, 24);
    root->AddSpacer(14);

    // Responsive Split: Left Sunburst Card (60%) + Right Breakdown Card (40%)
    auto *split = new wxBoxSizer(wxHORIZONTAL);

    m_chart_card = new theme::HigCardPanel(
        this, "Storage Distribution Sunburst",
        "Inner ring: top-level folders  |  Outer rings: nested subdirectories");
    m_sunburst_chart = CreateSunburstChart();
    m_sunburst_ctrl = new wxChartPlusCtrl(m_chart_card, wxID_ANY, wxDefaultPosition,
                                          wxSize(360, 340), wxCP_DEFAULT_STYLE);
    m_sunburst_ctrl->SetMinSize(wxSize(260, 260));
    m_sunburst_ctrl->SetChart(m_sunburst_chart);
    m_chart_card->Body()->Add(m_sunburst_ctrl, 1, wxEXPAND);
    split->Add(m_chart_card, 3, wxEXPAND | wxRIGHT, 14);

    m_list_card = new theme::HigCardPanel(
        this, "Directory Breakdown", "Double-click any folder to drill down into its Sunburst");
    m_kpi_lbl = new wxStaticText(m_list_card, wxID_ANY, "Scanning...");
    m_kpi_lbl->SetFont(theme::FontBody(10));
    m_list_card->Body()->Add(m_kpi_lbl, 0, wxEXPAND | wxBOTTOM, 10);

    m_list = new wxListCtrl(m_list_card, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                            wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_HRULES | wxBORDER_NONE);
    m_list->SetFont(theme::FontBody(10));
    m_list->InsertColumn(0, "Folder / File", wxLIST_FORMAT_LEFT, 175);
    m_list->InsertColumn(1, "Size", wxLIST_FORMAT_RIGHT, 90);
    m_list->InsertColumn(2, "Share", wxLIST_FORMAT_RIGHT, 70);
    m_list->InsertColumn(3, "Items", wxLIST_FORMAT_RIGHT, 70);

    m_list->Bind(wxEVT_LIST_ITEM_ACTIVATED, &DiskUsagePanel::OnItemActivated, this);
    m_list->Bind(wxEVT_CONTEXT_MENU, &DiskUsagePanel::OnContextMenu, this);

    m_list_card->Body()->Add(m_list, 1, wxEXPAND);
    split->Add(m_list_card, 2, wxEXPAND);

    root->Add(split, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 24);
    SetSizer(root);
}

void DiskUsagePanel::ApplyTheme() {
    const auto &p = theme::Current();
    SetBackgroundColour(p.canvas_bg);
    if (m_header) m_header->ApplyTheme();
    if (m_chart_card) m_chart_card->ApplyTheme();
    if (m_list_card) m_list_card->ApplyTheme();
    if (m_mount_lbl) m_mount_lbl->SetForegroundColour(p.text_secondary);
    if (m_status_lbl) m_status_lbl->SetForegroundColour(p.accent);
    if (m_kpi_lbl) m_kpi_lbl->SetForegroundColour(p.text_secondary);

    if (m_sunburst_chart && m_sunburst_ctrl) {
        auto cfg = m_sunburst_chart->GetConfig();
        cfg.m_theme_preset = p.chart_preset;
        m_sunburst_chart->SetConfig(cfg);
        m_sunburst_ctrl->RefreshChart();
    }
    RepaintListTheme();
    Refresh(true);
}

void DiskUsagePanel::RepaintListTheme() {
    if (!m_list) return;
    const auto &p = theme::Current();
    m_list->SetBackgroundColour(p.card_bg);
    m_list->SetForegroundColour(p.text_primary);
    const long count = m_list->GetItemCount();
    for (long i = 0; i < count; ++i) {
        m_list->SetItemTextColour(i, p.text_primary);
        m_list->SetItemBackgroundColour(i, (i % 2 == 1) ? p.row_alt : p.card_bg);
    }
}

void DiskUsagePanel::PopulateMounts() {
    m_mounts = telemetry::ReadRealMounts();
    m_mount_choice->Clear();
    m_choice_paths.clear();

    // Offer Home (~) first as a fast, always-readable default
    if (const char *home = std::getenv("HOME"); home && *home) {
        std::error_code ec;
        if (std::filesystem::is_directory(home, ec)) {
            m_mount_choice->Append(wxString::Format("Home (%s)", wxString::FromUTF8(home)));
            m_choice_paths.emplace_back(home);
        }
    }

    for (const auto &m : m_mounts) {
        wxString label = wxString::Format("%s  [%s - %s / %s (%.0f%%)]",
                                          wxString::FromUTF8(m.mount_point),
                                          wxString::FromUTF8(m.fs_type),
                                          utils::FormatBytes(m.used_bytes),
                                          utils::FormatBytes(m.total_bytes), m.used_pct);
        m_mount_choice->Append(label);
        m_choice_paths.push_back(m.mount_point);
    }

    // Keep dropdown synchronized with m_current_path if already set
    int sel = 0;
    if (!m_current_path.empty()) {
        for (std::size_t i = 0; i < m_choice_paths.size(); ++i) {
            if (m_choice_paths[i] == m_current_path) {
                sel = static_cast<int>(i);
                break;
            }
        }
    }
    if (!m_choice_paths.empty()) {
        m_mount_choice->SetSelection(sel);
    }
}

void DiskUsagePanel::RefreshNow() {
    PopulateMounts();
    if (!m_current_path.empty()) {
        StartScan(m_current_path);
    }
}

void DiskUsagePanel::CancelActiveScan() {
    m_cancel_flag.store(true, std::memory_order_relaxed);
}

void DiskUsagePanel::StartScan(const std::string &path) {
    CancelActiveScan();
    if (m_worker.joinable()) {
        m_worker.join();
    }

    m_current_path = path;
    m_cancel_flag.store(false, std::memory_order_relaxed);
    const std::uint64_t gen = m_scan_gen.fetch_add(1, std::memory_order_relaxed) + 1;

    m_status_lbl->SetLabel("Scanning " + wxString::FromUTF8(path) + "...");
    m_btn_cancel->Enable(true);
    m_btn_up->Enable(path != "/");

    m_worker = std::jthread([this, path, gen]() {
        const auto t0 = std::chrono::steady_clock::now();
        auto result = telemetry::ScanDiskUsage(path, m_cancel_flag);
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsed_ms =
            std::chrono::duration<double, std::milli>(t1 - t0).count();
        CallAfter([this, gen, res = std::move(result), elapsed_ms]() mutable {
            ApplyScanResult(gen, std::move(res), elapsed_ms);
        });
    });
}

void DiskUsagePanel::ApplyScanResult(std::uint64_t gen, telemetry::DiskUsageScanResult result,
                                     double elapsed_ms) {
    if (gen != m_scan_gen.load(std::memory_order_relaxed)) {
        return;
    }

    m_btn_cancel->Enable(false);
    m_current_children = result.direct_children;

    wxString kpi;
    kpi << "Path: " << wxString::FromUTF8(result.root_path) << "\n"
        << "Scanned: " << utils::FormatBytes(result.scanned_bytes)
        << "   |   Items: " << wxString::Format("%llu",
                                                static_cast<unsigned long long>(result.total_items))
        << "\n"
        << "Partition Free: " << utils::FormatBytes(result.fs_free_bytes) << " / "
        << utils::FormatBytes(result.fs_total_bytes);
    m_kpi_lbl->SetLabel(kpi);

    if (result.permission_denied) {
        m_status_lbl->SetLabel("Permission denied");
    } else if (result.cancelled) {
        m_status_lbl->SetLabel("Scan cancelled");
    } else {
        const wxString dur = elapsed_ms >= 1000.0
                                 ? wxString::Format("%.2f s", elapsed_ms / 1000.0)
                                 : wxString::Format("%.0f ms", elapsed_ms);
        m_status_lbl->SetLabel(wxString::Format("Scanned %s in %s",
                                                utils::FormatBytes(result.scanned_bytes), dur));
    }

    std::unordered_map<std::string, std::uint64_t> child_sum_by_parent;
    std::unordered_set<std::string> has_children;
    for (const auto &n : result.sunburst_nodes) {
        if (!n.parent_id.empty()) {
            has_children.insert(n.parent_id);
            child_sum_by_parent[n.parent_id] += n.size_bytes;
        }
    }

    std::vector<chartplus::kernel::SunburstNodeSpec> specs;
    specs.reserve(result.sunburst_nodes.size() + 16);

    std::size_t top_color_idx = 0;
    constexpr double kBytesPerMiB = 1024.0 * 1024.0;

    for (const auto &n : result.sunburst_nodes) {
        chartplus::kernel::SunburstNodeSpec spec;
        spec.m_id = n.id;
        spec.m_parent_id = n.parent_id;
        spec.m_label = n.name + " (" + utils::FormatBytes(n.size_bytes).ToStdString() + ")";
        spec.m_visible = true;

        if (n.parent_id.empty()) {
            spec.m_custom_color =
                theme::kSunburstPalette[top_color_idx % theme::kSunburstPalette.size()];
            ++top_color_idx;
        }

        if (has_children.contains(n.id)) {
            spec.m_value = 0.0;
            specs.push_back(std::move(spec));

            const std::uint64_t sub_sum = child_sum_by_parent[n.id];
            if (n.size_bytes > sub_sum + 4096U) {
                const std::uint64_t rem = n.size_bytes - sub_sum;
                chartplus::kernel::SunburstNodeSpec other_spec;
                other_spec.m_id = n.id + "__other";
                other_spec.m_parent_id = n.id;
                other_spec.m_label = "Other (" + utils::FormatBytes(rem).ToStdString() + ")";
                other_spec.m_value = std::max(0.01, static_cast<double>(rem) / kBytesPerMiB);
                other_spec.m_visible = true;
                specs.push_back(std::move(other_spec));
            }
        } else {
            spec.m_value = std::max(0.01, static_cast<double>(n.size_bytes) / kBytesPerMiB);
            specs.push_back(std::move(spec));
        }
    }

    if (specs.empty()) {
        chartplus::kernel::SunburstNodeSpec empty_spec;
        empty_spec.m_id = "empty";
        empty_spec.m_parent_id = "";
        empty_spec.m_label = result.permission_denied ? "Permission Denied" : "Empty Directory (0 B)";
        empty_spec.m_value = 1.0;
        empty_spec.m_custom_color = theme::Current().chart_track;
        specs.push_back(std::move(empty_spec));
    }

    chartplus::kernel::ChartConfig cfg = m_sunburst_chart->GetConfig();
    cfg.m_title = "Disk Usage - " + result.root_path;
    cfg.m_subtitle = result.permission_denied
                         ? "Access denied (requires elevated privileges)"
                         : ("Total scanned: " + utils::FormatBytes(result.scanned_bytes).ToStdString());
    cfg.m_theme_preset = theme::Current().chart_preset;
    m_sunburst_chart->SetConfig(cfg);
    (void)m_sunburst_chart->SetNodes(specs);
    m_sunburst_ctrl->RefreshChart();

    const auto &pal = theme::Current();
    m_list->Freeze();
    m_list->DeleteAllItems();
    if (m_current_children.empty()) {
        const wxString notice = result.permission_denied
                                    ? "Permission denied (cannot read folder)"
                                    : "Empty folder (0 B)";
        const long row = m_list->InsertItem(0, notice);
        m_list->SetItem(row, 1, "0 B");
        m_list->SetItem(row, 2, "0.0%");
        m_list->SetItem(row, 3, "0");
        m_list->SetItemTextColour(row, pal.text_muted);
        m_list->SetItemBackgroundColour(row, pal.card_bg);
    } else {
        const double denom =
            result.scanned_bytes > 0 ? static_cast<double>(result.scanned_bytes) : 1.0;
        for (std::size_t i = 0; i < m_current_children.size(); ++i) {
            const auto &c = m_current_children[i];
            const wxString display_name = wxString::FromUTF8(c.name) + (c.is_dir ? "/" : "");
            const long row = m_list->InsertItem(static_cast<long>(i), display_name);
            m_list->SetItem(row, 1, utils::FormatBytes(c.size_bytes));
            const double pct = (static_cast<double>(c.size_bytes) / denom) * 100.0;
            m_list->SetItem(row, 2, wxString::Format("%.1f%%", pct));
            m_list->SetItem(row, 3,
                            wxString::Format("%llu", static_cast<unsigned long long>(c.item_count)));
            m_list->SetItemTextColour(row, pal.text_primary);
            m_list->SetItemBackgroundColour(row, (i % 2 == 1) ? pal.row_alt : pal.card_bg);
        }
    }
    m_list->Thaw();
}

void DiskUsagePanel::OnMountSelected(wxCommandEvent &) {
    const int sel = m_mount_choice->GetSelection();
    if (sel >= 0 && static_cast<std::size_t>(sel) < m_choice_paths.size()) {
        StartScan(m_choice_paths[static_cast<std::size_t>(sel)]);
    }
}

void DiskUsagePanel::OnBrowseFolder(wxCommandEvent &) {
    wxDirDialog dlg(this, "Choose Directory to Analyze", wxString::FromUTF8(m_current_path),
                    wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dlg.ShowModal() == wxID_OK) {
        StartScan(dlg.GetPath().ToStdString());
    }
}

void DiskUsagePanel::OnUpFolder(wxCommandEvent &) {
    std::filesystem::path p(m_current_path);
    if (p.has_parent_path() && p.parent_path() != p) {
        StartScan(p.parent_path().string());
    }
}

void DiskUsagePanel::OnItemActivated(wxListEvent &evt) {
    const long idx = evt.GetIndex();
    if (idx < 0 || static_cast<std::size_t>(idx) >= m_current_children.size()) {
        return;
    }
    const auto &node = m_current_children[static_cast<std::size_t>(idx)];
    if (node.is_dir && !node.full_path.empty()) {
        StartScan(node.full_path);
    }
}

void DiskUsagePanel::OnContextMenu(wxContextMenuEvent &) {
    const long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_current_children.size()) {
        return;
    }
    const auto &node = m_current_children[static_cast<std::size_t>(sel)];

    wxMenu menu;
    if (node.is_dir) {
        menu.Append(ID_DU_SCAN_FOLDER, "Scan This Folder");
    }
    menu.Append(ID_DU_OPEN_FM, "Open in File Manager");
    menu.Append(ID_DU_COPY_PATH, "Copy Full Path");

    menu.Bind(wxEVT_MENU,
              [this, path = node.full_path](wxCommandEvent &) { StartScan(path); },
              ID_DU_SCAN_FOLDER);
    menu.Bind(wxEVT_MENU,
              [path = node.full_path](wxCommandEvent &) {
                  wxLaunchDefaultApplication(wxString::FromUTF8(path));
              },
              ID_DU_OPEN_FM);
    menu.Bind(wxEVT_MENU,
              [path = node.full_path](wxCommandEvent &) {
                  if (wxTheClipboard->Open()) {
                      wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(path)));
                      wxTheClipboard->Close();
                  }
              },
              ID_DU_COPY_PATH);

    PopupMenu(&menu);
}

}  // namespace sysmon::panels
