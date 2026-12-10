#include "panels/apps_panel.hpp"
#include "panels/disk_usage_panel.hpp"
#include "panels/misc_panel.hpp"
#include "panels/processes_panel.hpp"
#include "panels/system_info_panel.hpp"
#include "theme.hpp"
#include "utils.hpp"

#include <wx/aboutdlg.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/simplebook.h>
#include <wx/statbmp.h>
#include <wx/wx.h>

#ifdef SYSMON_HAVE_GTK3
#include <gtk/gtk.h>
#endif

#include <array>
#include <functional>

namespace sysmon {

namespace {

enum {
    ID_REFRESH_ALL = wxID_HIGHEST + 100,
    ID_TOGGLE_THEME,
    ID_VIEW_SYSINFO,
    ID_VIEW_PROCS,
    ID_VIEW_DISK,
    ID_VIEW_MISC,
    ID_VIEW_APPS,
    ID_HELP_LICENSE,
};

// Sidebar Navigation Pill Button (Standard Arrow Cursor, Theme-Aware)
class HigNavButton final : public wxPanel {
public:
    HigNavButton(wxWindow *parent, const wxString &label, const wxString &glyph,
                 std::function<void()> on_click)
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxSize(-1, 46), wxBORDER_NONE),
          m_label(label),
          m_glyph(glyph),
          m_on_click(std::move(on_click)) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);

        Bind(wxEVT_PAINT, &HigNavButton::OnPaint, this);
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent &) {
            m_hovered = true;
            Refresh(false);
        });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent &) {
            m_hovered = false;
            Refresh(false);
        });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent &) {
            if (m_on_click) {
                m_on_click();
            }
        });
    }

    void SetActive(bool active) {
        if (m_active != active) {
            m_active = active;
            Refresh(false);
        }
    }

    void SetLabelText(const wxString &label, const wxString &glyph) {
        m_label = label;
        m_glyph = glyph;
        Refresh(false);
    }

private:
    void OnPaint(wxPaintEvent &) {
        wxAutoBufferedPaintDC dc(this);
        const auto &p = theme::Current();
        const wxSize sz = GetClientSize();
        dc.SetBrush(wxBrush(p.sidebar_bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        if (auto *gc = wxGraphicsContext::Create(dc)) {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            if (m_active) {
                gc->SetBrush(wxBrush(p.sidebar_active));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(10.0, 2.0, sz.GetWidth() - 20.0, sz.GetHeight() - 4.0,
                                         10.0);

                // Crisp Light Blue active indicator bar
                gc->SetBrush(wxBrush(p.accent_soft));
                gc->DrawRoundedRectangle(12.0, 10.0, 4.0, sz.GetHeight() - 20.0, 2.0);
            } else if (m_hovered) {
                gc->SetBrush(wxBrush(p.sidebar_hover));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(10.0, 2.0, sz.GetWidth() - 20.0, sz.GetHeight() - 4.0,
                                         10.0);
            }

            wxFont glyph_font = theme::FontBody(12);
            gc->SetFont(glyph_font, m_active ? p.accent_soft : p.text_muted);
            double gw = 0.0, gh = 0.0;
            gc->GetTextExtent(m_glyph, &gw, &gh);
            gc->DrawText(m_glyph, 24.0, (sz.GetHeight() - gh) / 2.0);

            wxFont label_font = m_active ? theme::FontSection(11) : theme::FontBody(11);
            gc->SetFont(label_font, m_active ? p.text_on_navy : wxColour(203, 213, 225));
            double lw = 0.0, lh = 0.0;
            gc->GetTextExtent(m_label, &lw, &lh);
            gc->DrawText(m_label, 48.0, (sz.GetHeight() - lh) / 2.0);

            delete gc;
        }
    }

    wxString m_label;
    wxString m_glyph;
    std::function<void()> m_on_click;
    bool m_active{false};
    bool m_hovered{false};
};

class SysMonFrame final : public wxFrame {
public:
    SysMonFrame()
        : wxFrame(nullptr, wxID_ANY, "SysMon - System Monitor", wxDefaultPosition,
                  wxSize(1340, 860)),
          m_footer_timer(this) {
        SetMinSize(wxSize(920, 620));

        if (wxIconBundle bundle = utils::LoadAppIconBundle(); !bundle.IsEmpty()) {
            SetIcons(bundle);
        } else if (wxIcon icon = utils::LoadAppIcon(); icon.IsOk()) {
            SetIcon(icon);
        }

        BuildMenuBar();
        BuildLayout();
        ApplyTheme();
        SelectPage(0);

        Bind(wxEVT_TIMER, [this](wxTimerEvent &) { UpdateFooterStats(); }, m_footer_timer.GetId());
        m_footer_timer.Start(2000);
        UpdateFooterStats();

        Centre();
    }

    ~SysMonFrame() override { m_footer_timer.Stop(); }

private:
    void BuildMenuBar() {
        auto *menubar = new wxMenuBar();

        auto *file_menu = new wxMenu();
        file_menu->Append(ID_REFRESH_ALL, "&Refresh All\tF5", "Refresh all telemetry panels");
        file_menu->AppendSeparator();
        file_menu->Append(wxID_EXIT, "&Quit\tCtrl+Q", "Exit SysMon");

        auto *view_menu = new wxMenu();
        view_menu->Append(ID_VIEW_SYSINFO, "&System Information\tCtrl+1");
        view_menu->Append(ID_VIEW_PROCS, "&Processes\tCtrl+2");
        view_menu->Append(ID_VIEW_DISK, "&Disk Usage\tCtrl+3");
        view_menu->Append(ID_VIEW_MISC, "&Miscellaneous Info\tCtrl+4");
        view_menu->Append(ID_VIEW_APPS, "&Installed Applications\tCtrl+5");
        view_menu->AppendSeparator();
        view_menu->Append(ID_TOGGLE_THEME, "Toggle &Dark / Light Mode\tCtrl+T",
                          "Switch between Dark Mode and Light Mode");

        auto *help_menu = new wxMenu();
        help_menu->Append(wxID_ABOUT, "&About SysMon");
        help_menu->Append(ID_HELP_LICENSE, "&License", "View the MIT License");

        menubar->Append(file_menu, "&File");
        menubar->Append(view_menu, "&View");
        menubar->Append(help_menu, "&Help");
        SetMenuBar(menubar);

        Bind(wxEVT_MENU, [this](wxCommandEvent &) { RefreshAll(); }, ID_REFRESH_ALL);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { ToggleTheme(); }, ID_TOGGLE_THEME);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { Close(true); }, wxID_EXIT);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { SelectPage(0); }, ID_VIEW_SYSINFO);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { SelectPage(1); }, ID_VIEW_PROCS);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { SelectPage(2); }, ID_VIEW_DISK);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { SelectPage(3); }, ID_VIEW_MISC);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { SelectPage(4); }, ID_VIEW_APPS);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { ShowAbout(); }, wxID_ABOUT);
        Bind(wxEVT_MENU, [this](wxCommandEvent &) { ShowLicense(); }, ID_HELP_LICENSE);
    }

    void BuildLayout() {
        auto *root = new wxBoxSizer(wxHORIZONTAL);

        // Left Navy Sidebar
        m_sidebar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(252, -1));
        m_sidebar->SetMinSize(wxSize(224, -1));

        auto *sb_sizer = new wxBoxSizer(wxVERTICAL);

        // Brand Header with Circular sysmon.png
        auto *brand_row = new wxBoxSizer(wxHORIZONTAL);
        const wxString icon_path = utils::FindAppIconPath();
        if (!icon_path.IsEmpty()) {
            wxBitmap round_logo = utils::LoadCircularBitmap(icon_path, 50);
            if (round_logo.IsOk()) {
                auto *bmp = new wxStaticBitmap(m_sidebar, wxID_ANY, round_logo);
                brand_row->Add(bmp, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
            }
        }

        auto *brand_text = new wxBoxSizer(wxVERTICAL);
        m_app_title = new wxStaticText(m_sidebar, wxID_ANY, "SysMon");
        m_app_title->SetFont(theme::FontTitle(17));
        brand_text->Add(m_app_title, 0);

        m_app_sub = new wxStaticText(m_sidebar, wxID_ANY, "System Monitor  v1.1");
        m_app_sub->SetFont(theme::FontCaption(10));
        brand_text->Add(m_app_sub, 0, wxTOP, 1);

        brand_row->Add(brand_text, 1, wxALIGN_CENTER_VERTICAL);
        sb_sizer->Add(brand_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 20);
        sb_sizer->AddSpacer(22);

        // Section label
        m_nav_hdr = new wxStaticText(m_sidebar, wxID_ANY, "MONITOR");
        m_nav_hdr->SetFont(theme::FontSection(9));
        sb_sizer->Add(m_nav_hdr, 0, wxLEFT | wxBOTTOM, 20);

        const std::array<std::pair<wxString, wxString>, 5> items = {{
            {"System Information", wxString::FromUTF8("\xE2\x9A\xA1")},
            {"Processes", wxString::FromUTF8("\xE2\x9A\x99")},
            {"Disk Usage", wxString::FromUTF8("\xE2\x97\x89")},
            {"Miscellaneous Info", wxString::FromUTF8("\xE2\x8C\x98")},
            {"Installed Apps", wxString::FromUTF8("\xE2\x96\xA3")},
        }};

        for (std::size_t i = 0; i < items.size(); ++i) {
            auto *btn = new HigNavButton(m_sidebar, items[i].first, items[i].second,
                                         [this, idx = i]() { SelectPage(idx); });
            m_nav_buttons[i] = btn;
            sb_sizer->Add(btn, 0, wxEXPAND | wxBOTTOM, 4);
        }

        sb_sizer->AddStretchSpacer(1);

        // Dark / Light Mode Switcher Pill
        m_theme_btn = new HigNavButton(m_sidebar, "Dark Mode", wxString::FromUTF8("\xE2\x98\xBE"),
                                       [this]() { ToggleTheme(); });
        sb_sizer->Add(m_theme_btn, 0, wxEXPAND | wxBOTTOM, 8);

        // Live Quick Telemetry Footer
        m_footer_panel = new wxPanel(m_sidebar, wxID_ANY);
        auto *footer_sizer = new wxBoxSizer(wxVERTICAL);
        m_footer_stats = new wxStaticText(m_footer_panel, wxID_ANY, "CPU --%   |   RAM --%");
        m_footer_stats->SetFont(theme::FontCaption(10));
        footer_sizer->Add(m_footer_stats, 0, wxALL, 12);
        m_footer_panel->SetSizer(footer_sizer);
        sb_sizer->Add(m_footer_panel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 14);

        m_sidebar->SetSizer(sb_sizer);
        root->Add(m_sidebar, 0, wxEXPAND);

        // Right Stage: wxSimplebook
        m_book = new wxSimplebook(this, wxID_ANY);

        m_sysinfo_panel = new panels::SystemInfoPanel(m_book);
        m_procs_panel = new panels::ProcessesPanel(m_book);
        m_disk_panel = new panels::DiskUsagePanel(m_book);
        m_misc_panel = new panels::MiscPanel(m_book);
        m_apps_panel = new panels::AppsPanel(m_book);

        m_book->AddPage(m_sysinfo_panel, "System Information");
        m_book->AddPage(m_procs_panel, "Processes");
        m_book->AddPage(m_disk_panel, "Disk Usage");
        m_book->AddPage(m_misc_panel, "Miscellaneous Info");
        m_book->AddPage(m_apps_panel, "Installed Applications");

        root->Add(m_book, 1, wxEXPAND);
        SetSizer(root);
    }

    void ToggleTheme() {
        theme::SetDarkMode(!theme::IsDarkMode());
        ApplyTheme();
    }

    void ApplyTheme() {
        const auto &p = theme::Current();
        SetBackgroundColour(p.canvas_bg);
        if (m_book) m_book->SetBackgroundColour(p.canvas_bg);
        if (m_sidebar) m_sidebar->SetBackgroundColour(p.sidebar_bg);
        if (m_app_title) m_app_title->SetForegroundColour(p.text_on_navy);
        if (m_app_sub) m_app_sub->SetForegroundColour(p.accent_soft);
        if (m_nav_hdr) m_nav_hdr->SetForegroundColour(p.text_muted);
        if (m_footer_panel) m_footer_panel->SetBackgroundColour(p.sidebar_footer);
        if (m_footer_stats) m_footer_stats->SetForegroundColour(p.accent_soft);

        if (m_theme_btn) {
            if (theme::IsDarkMode()) {
                m_theme_btn->SetLabelText("Light Mode", wxString::FromUTF8("\xE2\x98\x80"));
            } else {
                m_theme_btn->SetLabelText("Dark Mode", wxString::FromUTF8("\xE2\x98\xBE"));
            }
        }
        for (auto *btn : m_nav_buttons) {
            if (btn) btn->Refresh(false);
        }

        if (m_sysinfo_panel) m_sysinfo_panel->ApplyTheme();
        if (m_procs_panel) m_procs_panel->ApplyTheme();
        if (m_disk_panel) m_disk_panel->ApplyTheme();
        if (m_misc_panel) m_misc_panel->ApplyTheme();
        if (m_apps_panel) m_apps_panel->ApplyTheme();

        Refresh(true);
    }

    void SelectPage(std::size_t idx) {
        if (idx >= m_nav_buttons.size()) {
            return;
        }
        m_book->SetSelection(idx);
        for (std::size_t i = 0; i < m_nav_buttons.size(); ++i) {
            if (m_nav_buttons[i]) {
                m_nav_buttons[i]->SetActive(i == idx);
            }
        }
    }

    void RefreshAll() {
        if (m_sysinfo_panel) m_sysinfo_panel->RefreshNow();
        if (m_procs_panel) m_procs_panel->RefreshNow();
        if (m_disk_panel) m_disk_panel->RefreshNow();
        if (m_misc_panel) m_misc_panel->RefreshNow();
        if (m_apps_panel) m_apps_panel->RefreshNow();
        UpdateFooterStats();
    }

    void UpdateFooterStats() {
        if (m_sysinfo_panel && m_footer_stats) {
            m_footer_stats->SetLabel(wxString::Format("CPU %.1f%%   |   RAM %.1f%%",
                                                      m_sysinfo_panel->LastCpuPct(),
                                                      m_sysinfo_panel->LastMemPct()));
        }
    }

    void ShowAbout() {
        wxAboutDialogInfo info;
        info.SetName("SysMon");
        info.SetVersion("1.1");
        info.SetDescription(
            "A clean, fast Linux system monitor to understand your computer at a glance.\n\n"
            "Monitor processor, memory, whole-drive storage, running apps, hardware telemetry, "
            "installed software, and interactive visual disk usage with automatic Dark and Light "
            "Mode.");
        info.SetWebSite("https://github.com/Magpiny/sysmon");
        info.AddDeveloper("Samuel Wanjare (Magpiny)");
        if (wxIcon icon = utils::LoadAppIcon(); icon.IsOk()) {
            info.SetIcon(icon);
        }
        wxAboutBox(info, this);
    }

    void ShowLicense() {
        const std::vector<theme::DetailRow> rows = {
            {"License", "MIT License", false},
            {"Copyright", "Copyright (c) 2024-2026 Wanjare Samuel", false},
            {"Website", "https://magpiny.github.io/sysmon/", true},
            {"Source", "https://github.com/Magpiny/sysmon", true},
        };
        const wxString mit_text =
            "Permission is hereby granted, free of charge, to any person obtaining a copy "
            "of this software and associated documentation files (the \"Software\"), to deal "
            "in the Software without restriction, including without limitation the rights "
            "to use, copy, modify, merge, publish, distribute, sublicense, and/or sell "
            "copies of the Software, and to permit persons to whom the Software is "
            "furnished to do so, subject to the following conditions:\n\n"
            "The above copyright notice and this permission notice shall be included in all "
            "copies or substantial portions of the Software.\n\n"
            "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR "
            "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, "
            "FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE "
            "AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER "
            "LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, "
            "OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE "
            "SOFTWARE.";
        const std::vector<theme::DetailBlock> blocks = {
            {"MIT License Terms", mit_text, false},
        };
        theme::ShowDetailDialog(this, "SysMon - MIT License", "MIT License",
                                "SysMon v1.1  -  Free & Open Source Software", rows, blocks);
    }

    wxPanel *m_sidebar{nullptr};
    wxPanel *m_footer_panel{nullptr};
    wxStaticText *m_app_title{nullptr};
    wxStaticText *m_app_sub{nullptr};
    wxStaticText *m_nav_hdr{nullptr};
    HigNavButton *m_theme_btn{nullptr};

    std::array<HigNavButton *, 5> m_nav_buttons{};
    wxSimplebook *m_book{nullptr};
    wxStaticText *m_footer_stats{nullptr};
    wxTimer m_footer_timer;

    panels::SystemInfoPanel *m_sysinfo_panel{nullptr};
    panels::ProcessesPanel *m_procs_panel{nullptr};
    panels::DiskUsagePanel *m_disk_panel{nullptr};
    panels::MiscPanel *m_misc_panel{nullptr};
    panels::AppsPanel *m_apps_panel{nullptr};
};

}  // namespace

class SysMonApp final : public wxApp {
public:
    SysMonApp() {
        // Set app/class identity before GTK initializes so Wayland xdg-shell receives app_id="sysmon"
        SetAppName("sysmon");
        SetClassName("sysmon");
        SetAppDisplayName("SysMon");
    }

    bool OnInit() override {
        wxInitAllImageHandlers();
        utils::EnsureWaylandDesktopIcon();

#ifdef SYSMON_HAVE_GTK3
        g_set_prgname("sysmon");
        gtk_window_set_default_icon_name("sysmon");
#endif

        theme::InitFromSystemTheme();

        auto *frame = new SysMonFrame();
        frame->Show(true);
        return true;
    }
};

}  // namespace sysmon

wxIMPLEMENT_APP(sysmon::SysMonApp);
