#include "panels/processes_panel.hpp"

#include "utils.hpp"

#include <wx/bmpbndl.h>
#include <wx/button.h>
#include <wx/clipbrd.h>
#include <wx/dcmemory.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace sysmon::panels {

namespace {

enum {
    ID_CTX_TERM = wxID_HIGHEST + 400,
    ID_CTX_KILL,
    ID_CTX_DETAILS,
    ID_CTX_COPY_PID,
    ID_CTX_COPY_CMD,
};

constexpr int kIconSize = 20;

std::string ToLowerAscii(std::string s) {
    for (char &c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string ExtractBasename(std::string_view token) {
    if (token.empty()) return {};
    if (token.front() == '"' || token.front() == '\'') {
        token.remove_prefix(1);
    }
    if (!token.empty() && (token.back() == '"' || token.back() == '\'')) {
        token.remove_suffix(1);
    }
    const std::size_t slash = token.find_last_of('/');
    if (slash != std::string_view::npos) {
        token = token.substr(slash + 1);
    }
    return ToLowerAscii(std::string(token));
}

wxBitmap LoadIconBitmapFromPath(const std::string &path, int size_px = kIconSize) {
    if (path.empty() || size_px <= 0) {
        return wxNullBitmap;
    }
    wxLogNull no_log;
    if (path.ends_with(".svg")) {
        auto bundle =
            wxBitmapBundle::FromSVGFile(wxString::FromUTF8(path), wxSize(size_px, size_px));
        if (bundle.IsOk()) {
            return bundle.GetBitmap(wxSize(size_px, size_px));
        }
        return wxNullBitmap;
    }
    wxImage img;
    if (img.LoadFile(wxString::FromUTF8(path)) && img.IsOk()) {
        if (img.GetWidth() != size_px || img.GetHeight() != size_px) {
            img.Rescale(size_px, size_px, wxIMAGE_QUALITY_HIGH);
        }
        return wxBitmap(img);
    }
    return wxNullBitmap;
}

std::string ExtractParentDirName(std::string_view full_path) {
    if (full_path.empty()) return {};
    if (full_path.front() == '"' || full_path.front() == '\'') full_path.remove_prefix(1);
    if (!full_path.empty() && (full_path.back() == '"' || full_path.back() == '\'')) {
        full_path.remove_suffix(1);
    }
    const std::size_t last = full_path.find_last_of('/');
    if (last == std::string_view::npos || last == 0) return {};
    const std::string_view parent_view = full_path.substr(0, last);
    const std::size_t prev = parent_view.find_last_of('/');
    const std::string_view dir =
        (prev == std::string_view::npos) ? parent_view : parent_view.substr(prev + 1);
    return ToLowerAscii(std::string(dir));
}

wxBitmap MakeFallbackMonogram(const std::string &name, int size_px = kIconSize) {
    wxBitmap bmp(size_px, size_px, 32);
    bmp.UseAlpha();
    wxMemoryDC dc(bmp);
    dc.SetBackground(*wxTRANSPARENT_BRUSH);
    dc.Clear();

    static const std::array<wxColour, 8> kBadgeColors = {
        wxColour(37, 99, 235),  wxColour(14, 165, 233), wxColour(16, 185, 129),
        wxColour(139, 92, 246), wxColour(20, 184, 166), wxColour(245, 158, 11),
        wxColour(99, 102, 241), wxColour(71, 85, 105),
    };
    std::size_t h = 0;
    for (char c : name) {
        h = h * 31 + static_cast<unsigned char>(c);
    }
    const wxColour fill = kBadgeColors[h % kBadgeColors.size()];

    if (auto *gc = wxGraphicsContext::Create(dc)) {
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        gc->SetBrush(wxBrush(fill));
        gc->SetPen(*wxTRANSPARENT_PEN);
        const double pad = std::max(1.0, size_px * 0.04);
        gc->DrawEllipse(pad, pad, size_px - 2.0 * pad, size_px - 2.0 * pad);

        const char ch = !name.empty() ? static_cast<char>(std::toupper(static_cast<unsigned char>(name[0]))) : '?';
        const wxString letter(ch);
        const int font_pt = std::max(9, static_cast<int>(std::round(size_px * 0.42)));
        gc->SetFont(wxFont(wxFontInfo(font_pt).Bold().Family(wxFONTFAMILY_SWISS)), *wxWHITE);
        double tw = 0.0, th = 0.0;
        gc->GetTextExtent(letter, &tw, &th);
        gc->DrawText(letter, (size_px - tw) * 0.5, (size_px - th) * 0.5);
        delete gc;
    }
    dc.SelectObject(wxNullBitmap);
    return bmp;
}

}  // namespace

ProcessesPanel::ProcessesPanel(wxWindow *parent) : wxPanel(parent, wxID_ANY), m_timer(this) {
    IndexSystemIcons();
    IndexDesktopEntries();
    BuildUi();
    ApplyTheme();
    RefreshNow();

    Bind(wxEVT_TIMER, [this](wxTimerEvent &) {
        if (IsShownOnScreen() && m_auto_refresh->GetValue()) {
            RefreshNow();
        }
    }, m_timer.GetId());
    m_timer.Start(3000);
}

ProcessesPanel::~ProcessesPanel() {
    m_timer.Stop();
}

void ProcessesPanel::IndexSystemIcons() {
    std::vector<std::filesystem::path> dirs = {
        "/usr/share/icons/hicolor/48x48/apps",
        "/usr/share/icons/hicolor/32x32/apps",
        "/usr/share/icons/hicolor/24x24/apps",
        "/usr/share/icons/hicolor/64x64/apps",
        "/usr/share/icons/hicolor/128x128/apps",
        "/usr/share/icons/hicolor/256x256/apps",
        "/usr/share/icons/hicolor/scalable/apps",
        "/usr/share/pixmaps",
        "/usr/share/icons",
        "/usr/share/icons/breeze/apps/48",
        "/usr/share/icons/breeze/apps/32",
        "/usr/share/icons/breeze/apps/64",
        "/usr/share/icons/breeze-dark/apps/48",
        "/usr/share/icons/Papirus/48x48/apps",
        "/usr/share/icons/Papirus/64x64/apps",
        "/usr/share/icons/Adwaita/scalable/apps",
        "/var/lib/flatpak/exports/share/icons/hicolor/48x48/apps",
        "/var/lib/flatpak/exports/share/icons/hicolor/64x64/apps",
        "/var/lib/flatpak/exports/share/icons/hicolor/scalable/apps",
    };
    if (const char *home = std::getenv("HOME"); home && *home) {
        const std::filesystem::path h(home);
        dirs.push_back(h / ".local/share/icons/hicolor/48x48/apps");
        dirs.push_back(h / ".local/share/icons/hicolor/64x64/apps");
        dirs.push_back(h / ".local/share/icons/hicolor/128x128/apps");
        dirs.push_back(h / ".local/share/icons/hicolor/256x256/apps");
        dirs.push_back(h / ".local/share/icons/hicolor/scalable/apps");
        dirs.push_back(h / ".local/share/icons");
    }

    std::error_code ec;
    for (const auto &dir : dirs) {
        if (!std::filesystem::is_directory(dir, ec)) {
            continue;
        }
        for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec || !entry.is_regular_file(ec)) {
                continue;
            }
            const std::string ext = ToLowerAscii(entry.path().extension().string());
            if (ext != ".png" && ext != ".svg" && ext != ".xpm") {
                continue;
            }
            const std::string stem = ToLowerAscii(entry.path().stem().string());
            const std::string full = entry.path().string();
            m_system_icon_files.try_emplace(stem, full);
            // Also index reverse-DNS suffix (e.g. org.kde.konsole -> konsole)
            if (const std::size_t dot = stem.find_last_of('.'); dot != std::string::npos && dot + 1 < stem.size()) {
                m_system_icon_files.try_emplace(stem.substr(dot + 1), full);
            }
        }
    }
}

void ProcessesPanel::IndexDesktopEntries() {
    std::vector<std::filesystem::path> dirs = {
        "/usr/share/applications",
        "/usr/local/share/applications",
        "/var/lib/flatpak/exports/share/applications",
        "/var/lib/snapd/desktop/applications",
    };
    if (const char *home = std::getenv("HOME"); home && *home) {
        dirs.emplace_back(std::filesystem::path(home) / ".local/share/applications");
    }

    auto register_key = [&](const std::string &raw, const std::string &icon) {
        if (raw.empty()) return;
        m_desktop_icon_map.try_emplace(raw, icon);
        // Also index first token before '-' or ' ' (e.g. brave-origin -> brave, code-oss -> code)
        if (const std::size_t sep = raw.find_first_of("- "); sep != std::string::npos && sep >= 3) {
            m_desktop_icon_map.try_emplace(raw.substr(0, sep), icon);
        }
        // Reverse-DNS last component (e.g. com.brave.browser -> browser, org.kde.dolphin -> dolphin)
        if (const std::size_t dot = raw.find_last_of('.'); dot != std::string::npos && dot + 1 < raw.size()) {
            const std::string tail = raw.substr(dot + 1);
            if (tail.size() >= 3) {
                m_desktop_icon_map.try_emplace(tail, icon);
            }
        }
    };

    std::error_code ec;
    for (const auto &dir : dirs) {
        if (!std::filesystem::is_directory(dir, ec)) {
            continue;
        }
        for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec || !entry.is_regular_file(ec) || entry.path().extension() != ".desktop") {
                continue;
            }
            std::ifstream in(entry.path());
            if (!in) continue;

            std::string line, icon, exec_bin, app_name, wm_class;
            bool in_desktop_entry = false;
            while (std::getline(in, line)) {
                if (!line.empty() && line.front() == '[') {
                    in_desktop_entry = (line.rfind("[Desktop Entry]", 0) == 0);
                    continue;
                }
                if (!in_desktop_entry) continue;
                if (icon.empty() && line.rfind("Icon=", 0) == 0) {
                    icon = utils::Trim(line.substr(5));
                } else if (exec_bin.empty() && line.rfind("Exec=", 0) == 0) {
                    std::string ex = utils::Trim(line.substr(5));
                    std::size_t pos = 0;
                    while (pos < ex.size()) {
                        const std::size_t sp = ex.find(' ', pos);
                        const std::string tok =
                            (sp == std::string::npos) ? ex.substr(pos) : ex.substr(pos, sp - pos);
                        if (tok == "env" || tok.find('=') != std::string::npos) {
                            if (sp == std::string::npos) break;
                            pos = sp + 1;
                            continue;
                        }
                        exec_bin = ExtractBasename(tok);
                        break;
                    }
                } else if (app_name.empty() && line.rfind("Name=", 0) == 0) {
                    app_name = ToLowerAscii(utils::Trim(line.substr(5)));
                } else if (wm_class.empty() && line.rfind("StartupWMClass=", 0) == 0) {
                    wm_class = ToLowerAscii(utils::Trim(line.substr(15)));
                }
            }
            if (icon.empty()) continue;

            const std::string stem = ToLowerAscii(entry.path().stem().string());
            register_key(exec_bin, icon);
            register_key(wm_class, icon);
            register_key(app_name, icon);
            register_key(stem, icon);
        }
    }
}

std::string ProcessesPanel::ResolveProcessIconPath(const wxString &proc_name,
                                                   const wxString &command) const {
    const std::string key = ToLowerAscii(proc_name.ToStdString());
    const std::string cmd_str = command.ToStdString();
    const std::size_t sp = cmd_str.find(' ');
    const std::string first_tok = (sp == std::string::npos) ? cmd_str : cmd_str.substr(0, sp);
    const std::string cmd_base = ExtractBasename(first_tok);
    const std::string parent_dir = ExtractParentDirName(first_tok);

    auto strip_suffix = [](const std::string &s) -> std::string {
        static const std::array<std::string, 7> kSuf = {
            "-bin", "-stable", "-beta", "-nightly", "-browser", "-wrapper", ".bin",
        };
        for (const auto &suf : kSuf) {
            if (s.size() > suf.size() && s.ends_with(suf)) {
                return s.substr(0, s.size() - suf.size());
            }
        }
        return {};
    };

    std::vector<std::string> candidates;
    auto push_cand = [&](const std::string &c) {
        if (!c.empty() && c != "usr" && c != "bin" && c != "lib" && c != "opt" &&
            std::find(candidates.begin(), candidates.end(), c) == candidates.end()) {
            candidates.push_back(c);
        }
    };
    push_cand(parent_dir);
    push_cand(key);
    push_cand(cmd_base);
    push_cand(strip_suffix(key));
    push_cand(strip_suffix(cmd_base));
    push_cand(strip_suffix(parent_dir));
    if (const std::size_t dash = key.find('-'); dash != std::string::npos && dash >= 3) {
        push_cand(key.substr(0, dash));
    }

    std::string resolved_path;
    std::error_code ec;

    auto resolve_icon_name = [&](const std::string &icon_name) -> std::string {
        if (icon_name.empty()) return {};
        if (icon_name.front() == '/' && std::filesystem::is_regular_file(icon_name, ec)) {
            return icon_name;
        }
        const std::string low = ToLowerAscii(icon_name);
        if (auto it = m_system_icon_files.find(low); it != m_system_icon_files.end()) {
            return it->second;
        }
        return {};
    };

    // 1. Check .desktop entries
    for (const auto &c : candidates) {
        if (auto it = m_desktop_icon_map.find(c); it != m_desktop_icon_map.end()) {
            resolved_path = resolve_icon_name(it->second);
            if (!resolved_path.empty()) break;
        }
    }

    // 2. Direct match against all indexed system icon files
    if (resolved_path.empty()) {
        for (const auto &c : candidates) {
            resolved_path = resolve_icon_name(c);
            if (!resolved_path.empty()) break;
        }
    }

    // 3. Check executable's own install directory (e.g. /opt/brave-origin/product_logo_128.png)
    if (resolved_path.empty() && !first_tok.empty() && first_tok.front() == '/') {
        const std::filesystem::path exe_dir = std::filesystem::path(first_tok).parent_path();
        for (const char *local_icon :
             {"product_logo_128.png", "product_logo_64.png", "product_logo_48.png",
              "product_logo_32.png", "icon.png", "app.png"}) {
            const auto p = exe_dir / local_icon;
            if (std::filesystem::is_regular_file(p, ec)) {
                resolved_path = p.string();
                break;
            }
        }
    }
    return resolved_path;
}

int ProcessesPanel::ResolveProcessIcon(const wxString &proc_name, const wxString &command) {
    const std::string key = ToLowerAscii(proc_name.ToStdString());
    const std::string cmd_str = command.ToStdString();
    const std::size_t sp = cmd_str.find(' ');
    const std::string first_tok = (sp == std::string::npos) ? cmd_str : cmd_str.substr(0, sp);
    const std::string parent_dir = ExtractParentDirName(first_tok);

    const std::string cache_key = key + "|" + parent_dir;
    if (auto it = m_icon_idx_cache.find(cache_key); it != m_icon_idx_cache.end()) {
        return it->second;
    }

    const std::string resolved_path = ResolveProcessIconPath(proc_name, command);
    wxBitmap bmp = LoadIconBitmapFromPath(resolved_path, kIconSize);
    if (!bmp.IsOk()) {
        bmp = MakeFallbackMonogram(key, kIconSize);
    }

    const int idx = m_icons->Add(bmp);
    m_icon_idx_cache.emplace(cache_key, idx);
    return idx;
}

wxBitmap ProcessesPanel::ResolveProcessDialogLogo(const wxString &proc_name,
                                                  const wxString &command) const {
    constexpr int kDialogLogoSize = 68;
    const std::string resolved_path = ResolveProcessIconPath(proc_name, command);
    wxBitmap bmp = LoadIconBitmapFromPath(resolved_path, kDialogLogoSize);
    if (!bmp.IsOk()) {
        bmp = MakeFallbackMonogram(ToLowerAscii(proc_name.ToStdString()), kDialogLogoSize);
    }
    return bmp;
}

void ProcessesPanel::BuildUi() {
    auto *root = new wxBoxSizer(wxVERTICAL);

    // Header
    auto *header_row = new wxBoxSizer(wxHORIZONTAL);
    m_header = new theme::HigPageHeader(
        this, "Processes",
        "See running apps and background tasks, search them, or close unresponsive ones");
    header_row->Add(m_header, 1, wxALIGN_CENTER_VERTICAL);
    m_summary = new wxStaticText(this, wxID_ANY, "Loading...");
    m_summary->SetFont(theme::FontSection(11));
    header_row->Add(m_summary, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 16);
    root->Add(header_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 24);
    root->AddSpacer(14);

    // Toolbar
    auto *toolbar = new wxBoxSizer(wxHORIZONTAL);
    m_search = new wxSearchCtrl(this, wxID_ANY, "", wxDefaultPosition, wxSize(300, -1));
    m_search->SetFont(theme::FontBody(10));
    m_search->ShowSearchButton(true);
    m_search->ShowCancelButton(true);
    m_search->SetDescriptiveText("Filter by name, PID, user, or command...");
    m_search->Bind(wxEVT_TEXT, [this](wxCommandEvent &) { PopulateTable(); });
    m_search->Bind(wxEVT_SEARCHCTRL_CANCEL_BTN, [this](wxCommandEvent &) {
        m_search->Clear();
        PopulateTable();
    });
    toolbar->Add(m_search, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);

    m_auto_refresh = new wxCheckBox(this, wxID_ANY, "Auto-refresh (3s)");
    m_auto_refresh->SetFont(theme::FontBody(10));
    m_auto_refresh->SetValue(true);
    toolbar->Add(m_auto_refresh, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);

    auto *btn_refresh = new wxButton(this, wxID_ANY, "Refresh");
    btn_refresh->SetFont(theme::FontBody(10));
    btn_refresh->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { RefreshNow(); });
    toolbar->Add(btn_refresh, 0, wxRIGHT, 8);

    auto *btn_term = new wxButton(this, wxID_ANY, "End Process");
    btn_term->SetFont(theme::FontBody(10));
    btn_term->Bind(wxEVT_BUTTON,
                   [this](wxCommandEvent &) { SendSignalToSelected(SIGTERM, "terminate"); });
    toolbar->Add(btn_term, 0, wxRIGHT, 8);

    auto *btn_kill = new wxButton(this, wxID_ANY, "Force Kill");
    btn_kill->SetFont(theme::FontBody(10));
    btn_kill->Bind(wxEVT_BUTTON,
                   [this](wxCommandEvent &) { SendSignalToSelected(SIGKILL, "force-kill"); });
    toolbar->Add(btn_kill, 0, wxRIGHT, 8);

    auto *btn_export = new wxButton(this, wxID_ANY, "Export CSV");
    btn_export->SetFont(theme::FontBody(10));
    btn_export->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { ExportCsv(); });
    toolbar->Add(btn_export, 0);

    root->Add(toolbar, 0, wxEXPAND | wxLEFT | wxRIGHT, 24);
    root->AddSpacer(12);

    // Table Card
    m_card = new theme::HigCardPanel(this);
    m_list = new wxListCtrl(m_card, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                            wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_HRULES | wxBORDER_NONE);
    m_list->SetFont(theme::FontBody(10));

    m_icons = new wxImageList(kIconSize, kIconSize, true);
    m_list->AssignImageList(m_icons, wxIMAGE_LIST_SMALL);

    m_list->InsertColumn(0, "Process Name", wxLIST_FORMAT_LEFT, 220);
    m_list->InsertColumn(1, "PID", wxLIST_FORMAT_RIGHT, 85);
    m_list->InsertColumn(2, "User", wxLIST_FORMAT_LEFT, 115);
    m_list->InsertColumn(3, "CPU %", wxLIST_FORMAT_RIGHT, 85);
    m_list->InsertColumn(4, "RAM %", wxLIST_FORMAT_RIGHT, 85);
    m_list->InsertColumn(5, "Memory", wxLIST_FORMAT_RIGHT, 110);
    m_list->InsertColumn(6, "CPU Time", wxLIST_FORMAT_RIGHT, 100);
    m_list->InsertColumn(7, "Command", wxLIST_FORMAT_LEFT, 380);

    m_list->Bind(wxEVT_LIST_COL_CLICK, &ProcessesPanel::OnColumnClick, this);
    m_list->Bind(wxEVT_CONTEXT_MENU, &ProcessesPanel::OnContextMenu, this);
    m_list->Bind(wxEVT_LIST_ITEM_ACTIVATED, &ProcessesPanel::OnItemActivated, this);

    m_card->Body()->Add(m_list, 1, wxEXPAND | wxTOP, 8);
    root->Add(m_card, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 24);
    SetSizer(root);
}

void ProcessesPanel::ApplyTheme() {
    const auto &p = theme::Current();
    SetBackgroundColour(p.canvas_bg);
    if (m_header) m_header->ApplyTheme();
    if (m_card) m_card->ApplyTheme();
    if (m_summary) m_summary->SetForegroundColour(p.accent);
    if (m_auto_refresh) {
        m_auto_refresh->SetForegroundColour(p.text_secondary);
        m_auto_refresh->SetBackgroundColour(p.canvas_bg);
    }
    if (m_list) {
        m_list->SetBackgroundColour(p.card_bg);
        m_list->SetForegroundColour(p.text_primary);
        PopulateTable();
    }
    Refresh(true);
}

void ProcessesPanel::RefreshNow() {
    m_all_procs = telemetry::ReadProcessList();
    PopulateTable();
}

void ProcessesPanel::SortData() {
    std::stable_sort(m_filtered_procs.begin(), m_filtered_procs.end(),
                     [this](const telemetry::ProcessInfo &a, const telemetry::ProcessInfo &b) {
                         int cmp = 0;
                         switch (m_sort_col) {
                             case 0: cmp = a.name.CmpNoCase(b.name); break;
                             case 1: cmp = (a.pid < b.pid) ? -1 : (a.pid > b.pid ? 1 : 0); break;
                             case 2: cmp = a.user.CmpNoCase(b.user); break;
                             case 3:
                                 cmp = (a.cpu_pct < b.cpu_pct)
                                           ? -1
                                           : (a.cpu_pct > b.cpu_pct ? 1 : 0);
                                 break;
                             case 4:
                                 cmp = (a.ram_pct < b.ram_pct)
                                           ? -1
                                           : (a.ram_pct > b.ram_pct ? 1 : 0);
                                 break;
                             case 5:
                                 cmp = (a.rss_kib < b.rss_kib)
                                           ? -1
                                           : (a.rss_kib > b.rss_kib ? 1 : 0);
                                 break;
                             case 6: cmp = a.cpu_time.Cmp(b.cpu_time); break;
                             case 7: cmp = a.command.CmpNoCase(b.command); break;
                             default: break;
                         }
                         return m_sort_asc ? (cmp < 0) : (cmp > 0);
                     });
}

void ProcessesPanel::PopulateTable() {
    const auto &pal = theme::Current();
    long selected_pid = -1;
    const long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel >= 0 && static_cast<std::size_t>(sel) < m_filtered_procs.size()) {
        selected_pid = m_filtered_procs[static_cast<std::size_t>(sel)].pid;
    }

    const wxString query = m_search->GetValue().Lower().Trim(true).Trim(false);
    m_filtered_procs.clear();
    m_filtered_procs.reserve(m_all_procs.size());

    double sum_cpu = 0.0;
    long long sum_rss = 0;
    for (const auto &p : m_all_procs) {
        sum_cpu += p.cpu_pct;
        sum_rss += p.rss_kib;
        if (query.IsEmpty() || p.name.Lower().Contains(query) || p.user.Lower().Contains(query) ||
            p.command.Lower().Contains(query) || wxString::Format("%ld", p.pid).Contains(query)) {
            m_filtered_procs.push_back(p);
        }
    }

    SortData();

    m_list->Freeze();
    m_list->DeleteAllItems();
    long restore_idx = -1;
    for (std::size_t i = 0; i < m_filtered_procs.size(); ++i) {
        const auto &p = m_filtered_procs[i];
        const int icon_idx = ResolveProcessIcon(p.name, p.command);
        const long row = m_list->InsertItem(static_cast<long>(i), p.name, icon_idx);
        m_list->SetItem(row, 1, wxString::Format("%ld", p.pid));
        m_list->SetItem(row, 2, p.user);
        m_list->SetItem(row, 3, wxString::Format("%.1f", p.cpu_pct));
        m_list->SetItem(row, 4, wxString::Format("%.1f", p.ram_pct));
        m_list->SetItem(row, 5, utils::FormatBytesFromKiB(p.rss_kib));
        m_list->SetItem(row, 6, p.cpu_time);
        m_list->SetItem(row, 7, p.command);
        m_list->SetItemTextColour(row, pal.text_primary);
        m_list->SetItemBackgroundColour(row, (i % 2 == 1) ? pal.row_alt : pal.card_bg);
        if (p.pid == selected_pid) {
            restore_idx = row;
        }
    }
    if (restore_idx >= 0) {
        m_list->SetItemState(restore_idx, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
    }
    m_list->Thaw();

    m_summary->SetLabel(wxString::Format("%zu / %zu tasks  |  CPU sum: %.1f%%  |  RSS: %s",
                                         m_filtered_procs.size(), m_all_procs.size(), sum_cpu,
                                         utils::FormatBytesFromKiB(sum_rss)));
}

void ProcessesPanel::OnColumnClick(wxListEvent &evt) {
    const int col = evt.GetColumn();
    if (col == m_sort_col) {
        m_sort_asc = !m_sort_asc;
    } else {
        m_sort_col = col;
        m_sort_asc = (col == 0 || col == 2 || col == 7);
    }
    PopulateTable();
}

void ProcessesPanel::SendSignalToSelected(int sig, const wxString &action_label) {
    const long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filtered_procs.size()) {
        wxMessageBox("Select a process first.", "SysMon", wxOK | wxICON_INFORMATION, this);
        return;
    }
    const auto &proc = m_filtered_procs[static_cast<std::size_t>(sel)];
    const int confirm = wxMessageBox(
        wxString::Format("Are you sure you want to %s '%s' (PID %ld)?", action_label, proc.name,
                         proc.pid),
        "Confirm Process Action", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this);
    if (confirm != wxYES) {
        return;
    }
    if (::kill(static_cast<pid_t>(proc.pid), sig) != 0) {
        wxMessageBox(wxString::Format("Failed to signal PID %ld. Check permissions.", proc.pid),
                     "SysMon", wxOK | wxICON_ERROR, this);
    } else {
        RefreshNow();
    }
}

void ProcessesPanel::ShowSelectedDetails() {
    const long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filtered_procs.size()) {
        return;
    }
    const auto &p = m_filtered_procs[static_cast<std::size_t>(sel)];
    const wxString dot = wxString::FromUTF8("  \xE2\x80\xA2  ");
    const wxString subtitle = wxString::Format("PID %ld", p.pid) + dot + "User: " + p.user + dot +
                              utils::FormatBytesFromKiB(p.rss_kib);

    const std::vector<theme::DetailRow> rows = {
        {"Process ID", wxString::Format("%ld", p.pid), false},
        {"User", p.user, false},
        {"CPU Usage", wxString::Format("%.1f%%", p.cpu_pct), false},
        {"Memory Usage",
         wxString::Format("%.1f%% (%s)", p.ram_pct, utils::FormatBytesFromKiB(p.rss_kib)), false},
        {"CPU Time", p.cpu_time, false},
    };
    const std::vector<theme::DetailBlock> blocks = {
        {"Command Line", p.command, true},
    };

    const wxBitmap app_logo = ResolveProcessDialogLogo(p.name, p.command);
    theme::ShowDetailDialog(this, "Process Details - " + p.name, p.name, subtitle, rows, blocks,
                            app_logo);
}

void ProcessesPanel::OnItemActivated(wxListEvent &) {
    ShowSelectedDetails();
}

void ProcessesPanel::OnContextMenu(wxContextMenuEvent &) {
    const long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filtered_procs.size()) {
        return;
    }
    const auto &p = m_filtered_procs[static_cast<std::size_t>(sel)];

    wxMenu menu;
    menu.Append(ID_CTX_DETAILS, "Process Details");
    menu.AppendSeparator();
    menu.Append(ID_CTX_TERM, "End Process (SIGTERM)");
    menu.Append(ID_CTX_KILL, "Force Kill (SIGKILL)");
    menu.AppendSeparator();
    menu.Append(ID_CTX_COPY_PID, "Copy PID");
    menu.Append(ID_CTX_COPY_CMD, "Copy Command");

    menu.Bind(wxEVT_MENU, [this](wxCommandEvent &) { ShowSelectedDetails(); }, ID_CTX_DETAILS);
    menu.Bind(wxEVT_MENU,
              [this](wxCommandEvent &) { SendSignalToSelected(SIGTERM, "terminate"); },
              ID_CTX_TERM);
    menu.Bind(wxEVT_MENU,
              [this](wxCommandEvent &) { SendSignalToSelected(SIGKILL, "force-kill"); },
              ID_CTX_KILL);
    menu.Bind(wxEVT_MENU,
              [pid = p.pid](wxCommandEvent &) {
                  if (wxTheClipboard->Open()) {
                      wxTheClipboard->SetData(new wxTextDataObject(wxString::Format("%ld", pid)));
                      wxTheClipboard->Close();
                  }
              },
              ID_CTX_COPY_PID);
    menu.Bind(wxEVT_MENU,
              [cmd = p.command](wxCommandEvent &) {
                  if (wxTheClipboard->Open()) {
                      wxTheClipboard->SetData(new wxTextDataObject(cmd));
                      wxTheClipboard->Close();
                  }
              },
              ID_CTX_COPY_CMD);

    PopupMenu(&menu);
}

void ProcessesPanel::ExportCsv() {
    wxFileDialog dlg(this, "Export Processes to CSV", "", "sysmon-processes.csv",
                     "CSV files (*.csv)|*.csv", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }
    std::ofstream out(dlg.GetPath().ToStdString());
    if (!out) {
        wxMessageBox("Could not write CSV file.", "SysMon", wxOK | wxICON_ERROR, this);
        return;
    }
    out << "Name,PID,User,CPU_Pct,RAM_Pct,RSS_KiB,CPU_Time,Command\n";
    for (const auto &p : m_filtered_procs) {
        std::string cmd = p.command.ToStdString();
        std::replace(cmd.begin(), cmd.end(), '"', '\'');
        out << '"' << p.name.ToStdString() << "\"," << p.pid << ",\"" << p.user.ToStdString()
            << "\"," << p.cpu_pct << ',' << p.ram_pct << ',' << p.rss_kib << ",\""
            << p.cpu_time.ToStdString() << "\",\"" << cmd << "\"\n";
    }
}

}  // namespace sysmon::panels
