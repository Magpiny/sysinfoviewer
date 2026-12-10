#pragma once

#include "utils.hpp"

#include <chartplus/kernel/theme.hpp>
#include <chartplus/render/draw_commands.hpp>
#include <wx/button.h>
#include <wx/clipbrd.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/graphics.h>
#include <wx/hyperlink.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/wx.h>

#include <array>
#include <utility>
#include <vector>

namespace sysmon::theme {

// ============================================================================
// Dynamic Apple HIG Theme Palette (Light & Dark Modes)
// Navy Blue, Light Blue, and Smoke White chrome + vibrant data-viz accents
// ============================================================================
struct Palette {
    wxColour sidebar_bg;
    wxColour sidebar_hover;
    wxColour sidebar_active;
    wxColour sidebar_footer;
    wxColour canvas_bg;
    wxColour card_bg;
    wxColour card_border;
    wxColour row_alt;
    wxColour text_primary;
    wxColour text_secondary;
    wxColour text_muted;
    wxColour text_on_navy;
    wxColour accent;
    wxColour accent_soft;
    chartplus::kernel::ThemePreset chart_preset;
    chartplus::render::ColorRgba chart_track;
};

inline const Palette kLightPalette{
    .sidebar_bg = wxColour(11, 31, 58),       // #0B1F3A Navy Primary
    .sidebar_hover = wxColour(19, 43, 77),    // #132B4D Navy Mid
    .sidebar_active = wxColour(29, 59, 102),  // #1D3B66 Navy Soft
    .sidebar_footer = wxColour(19, 43, 77),   // #132B4D
    .canvas_bg = wxColour(245, 247, 250),     // #F5F7FA Smoke White
    .card_bg = wxColour(255, 255, 255),       // #FFFFFF Elevated Card
    .card_border = wxColour(226, 232, 240),   // #E2E8F0 Hairline
    .row_alt = wxColour(245, 247, 250),       // #F5F7FA
    .text_primary = wxColour(11, 31, 58),     // #0B1F3A
    .text_secondary = wxColour(51, 65, 85),   // #334155
    .text_muted = wxColour(100, 116, 139),    // #64748B
    .text_on_navy = wxColour(245, 247, 250),  // #F5F7FA
    .accent = wxColour(14, 165, 233),         // #0EA5E9 Deep Light Blue
    .accent_soft = wxColour(56, 189, 248),    // #38BDF8 Light Blue
    .chart_preset = chartplus::kernel::ThemePreset::CLINICAL_LIGHT,
    .chart_track = chartplus::render::ColorRgba::Rgb(226U, 232U, 240U),
};

inline const Palette kDarkPalette{
    .sidebar_bg = wxColour(7, 19, 36),        // #071324 Deep Navy
    .sidebar_hover = wxColour(15, 34, 61),    // #0F223D
    .sidebar_active = wxColour(23, 50, 88),   // #173258
    .sidebar_footer = wxColour(13, 30, 54),   // #0D1E36
    .canvas_bg = wxColour(11, 25, 44),        // #0B192C Dark Navy Stage
    .card_bg = wxColour(19, 38, 65),          // #132641 Elevated Navy Card
    .card_border = wxColour(34, 62, 102),     // #223E66 Subtle Border
    .row_alt = wxColour(24, 46, 78),          // #182E4E
    .text_primary = wxColour(245, 247, 250),  // #F5F7FA Smoke White
    .text_secondary = wxColour(203, 213, 225),// #CBD5E1
    .text_muted = wxColour(148, 163, 184),    // #94A3B8
    .text_on_navy = wxColour(245, 247, 250),  // #F5F7FA
    .accent = wxColour(56, 189, 248),         // #38BDF8 Vibrant Light Blue
    .accent_soft = wxColour(125, 211, 252),   // #7DD3FC
    .chart_preset = chartplus::kernel::ThemePreset::MIDNIGHT_PRO,
    .chart_track = chartplus::render::ColorRgba::Rgb(34U, 58U, 92U),
};

inline bool g_dark_mode = false;

inline void InitFromSystemTheme() {
    g_dark_mode = wxSystemSettings::GetAppearance().IsDark();
}

[[nodiscard]] inline bool IsDarkMode() noexcept {
    return g_dark_mode;
}

inline void SetDarkMode(bool dark) noexcept {
    g_dark_mode = dark;
}

[[nodiscard]] inline const Palette &Current() noexcept {
    return g_dark_mode ? kDarkPalette : kLightPalette;
}

// ============================================================================
// Vibrant, Harmonious ChartPlus Data-Viz Colors
// ============================================================================
inline constexpr chartplus::render::ColorRgba kChartCpu =
    chartplus::render::ColorRgba::Rgb(37U, 99U, 235U);     // #2563EB Sapphire
inline constexpr chartplus::render::ColorRgba kChartRamUsed =
    chartplus::render::ColorRgba::Rgb(16U, 185U, 129U);    // #10B981 Emerald
inline constexpr chartplus::render::ColorRgba kChartRamCached =
    chartplus::render::ColorRgba::Rgb(56U, 189U, 248U);    // #38BDF8 Sky
inline constexpr chartplus::render::ColorRgba kChartDiskUsed =
    chartplus::render::ColorRgba::Rgb(245U, 158U, 11U);    // #F59E0B Amber
inline constexpr chartplus::render::ColorRgba kChartBattery =
    chartplus::render::ColorRgba::Rgb(16U, 185U, 129U);    // #10B981 Emerald

// Dynamic Battery Charge & Health threshold colors:
// >= 75%: Green (distinct shades for Charge vs Health)
// 30..74%: Orange
// < 30%: Red
[[nodiscard]] inline constexpr chartplus::render::ColorRgba BatteryChargeColor(int pct) noexcept {
    if (pct >= 75) {
        return chartplus::render::ColorRgba::Rgb(16U, 185U, 129U);   // #10B981 Emerald Green
    }
    if (pct >= 30) {
        return chartplus::render::ColorRgba::Rgb(249U, 115U, 22U);   // #F97316 Vibrant Orange
    }
    return chartplus::render::ColorRgba::Rgb(239U, 68U, 68U);        // #EF4444 Bright Red
}

[[nodiscard]] inline constexpr chartplus::render::ColorRgba BatteryHealthColor(int pct) noexcept {
    if (pct >= 75) {
        return chartplus::render::ColorRgba::Rgb(34U, 197U, 94U);    // #22C55E Vivid Green
    }
    if (pct >= 30) {
        return chartplus::render::ColorRgba::Rgb(245U, 158U, 11U);   // #F59E0B Amber Orange
    }
    return chartplus::render::ColorRgba::Rgb(220U, 38U, 38U);        // #DC2626 Crimson Red
}
inline constexpr chartplus::render::ColorRgba kChartNetDown =
    chartplus::render::ColorRgba::Rgb(6U, 182U, 212U);     // #06B6D4 Cyan
inline constexpr chartplus::render::ColorRgba kChartNetUp =
    chartplus::render::ColorRgba::Rgb(139U, 92U, 246U);    // #8B5CF6 Violet
inline constexpr chartplus::render::ColorRgba kChartStorage =
    chartplus::render::ColorRgba::Rgb(20U, 184U, 166U);    // #14B8A6 Teal
inline constexpr chartplus::render::ColorRgba kChartCores =
    chartplus::render::ColorRgba::Rgb(59U, 130U, 246U);    // #3B82F6 Vivid Blue

// Rich 10-color Apple-HIG jewel palette for Sunburst disk usage rings
inline constexpr std::array<chartplus::render::ColorRgba, 10> kSunburstPalette = {
    chartplus::render::ColorRgba::Rgb(37U, 99U, 235U),     // Sapphire
    chartplus::render::ColorRgba::Rgb(20U, 184U, 166U),    // Teal
    chartplus::render::ColorRgba::Rgb(245U, 158U, 11U),    // Amber
    chartplus::render::ColorRgba::Rgb(244U, 63U, 94U),     // Coral Rose
    chartplus::render::ColorRgba::Rgb(139U, 92U, 246U),    // Violet
    chartplus::render::ColorRgba::Rgb(16U, 185U, 129U),    // Emerald
    chartplus::render::ColorRgba::Rgb(14U, 165U, 233U),    // Ocean Sky
    chartplus::render::ColorRgba::Rgb(99U, 102U, 241U),    // Indigo
    chartplus::render::ColorRgba::Rgb(236U, 72U, 153U),    // Magenta
    chartplus::render::ColorRgba::Rgb(6U, 182U, 212U),     // Cyan
};

// ============================================================================
// Legible, Responsive Typography Scale
// ============================================================================
inline wxFont FontTitle(int pt = 20) {
    return wxFont(wxFontInfo(pt).Bold().Family(wxFONTFAMILY_SWISS));
}

inline wxFont FontSection(int pt = 13) {
    return wxFont(wxFontInfo(pt).Bold().Family(wxFONTFAMILY_SWISS));
}

inline wxFont FontBody(int pt = 11) {
    return wxFont(wxFontInfo(pt).Family(wxFONTFAMILY_SWISS));
}

inline wxFont FontCaption(int pt = 10) {
    return wxFont(wxFontInfo(pt).Family(wxFONTFAMILY_SWISS));
}

inline wxFont FontMono(int pt = 10) {
    return wxFont(wxFontInfo(pt).Family(wxFONTFAMILY_TELETYPE));
}

// ============================================================================
// Apple HIG Elevated Rounded Card Container (Theme-Aware)
// ============================================================================
class HigCardPanel : public wxPanel {
public:
    explicit HigCardPanel(wxWindow *parent, const wxString &title = wxEmptyString,
                          const wxString &subtitle = wxEmptyString)
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);

        m_outer = new wxBoxSizer(wxVERTICAL);
        if (!title.IsEmpty()) {
            auto *header = new wxBoxSizer(wxVERTICAL);
            m_title_lbl = new wxStaticText(this, wxID_ANY, wxEmptyString);
            m_title_lbl->SetLabelText(title);
            m_title_lbl->SetFont(FontSection(13));
            header->Add(m_title_lbl, 0, wxEXPAND);

            if (!subtitle.IsEmpty()) {
                m_sub_lbl = new wxStaticText(this, wxID_ANY, wxEmptyString);
                m_sub_lbl->SetLabelText(subtitle);
                m_sub_lbl->SetFont(FontCaption(10));
                header->Add(m_sub_lbl, 0, wxTOP, 2);
            }
            m_outer->Add(header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
            m_outer->AddSpacer(8);
        }

        m_body = new wxBoxSizer(wxVERTICAL);
        m_outer->Add(m_body, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 14);
        SetSizer(m_outer);

        ApplyTheme();
        Bind(wxEVT_PAINT, &HigCardPanel::OnPaint, this);
    }

    [[nodiscard]] wxBoxSizer *Body() const noexcept { return m_body; }

    void ApplyTheme() {
        const auto &p = Current();
        SetBackgroundColour(p.card_bg);
        if (m_title_lbl) {
            m_title_lbl->SetForegroundColour(p.text_primary);
        }
        if (m_sub_lbl) {
            m_sub_lbl->SetForegroundColour(p.text_muted);
        }
        Refresh(false);
    }

private:
    void OnPaint(wxPaintEvent &) {
        wxAutoBufferedPaintDC dc(this);
        const auto &p = Current();
        const wxSize sz = GetClientSize();
        dc.SetBrush(wxBrush(p.canvas_bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        if (auto *gc = wxGraphicsContext::Create(dc)) {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetBrush(wxBrush(p.card_bg));
            gc->SetPen(wxPen(p.card_border, 1));
            gc->DrawRoundedRectangle(0.5, 0.5, std::max(0.0, sz.GetWidth() - 1.0),
                                     std::max(0.0, sz.GetHeight() - 1.0), 14.0);
            delete gc;
        }
    }

    wxBoxSizer *m_outer{nullptr};
    wxBoxSizer *m_body{nullptr};
    wxStaticText *m_title_lbl{nullptr};
    wxStaticText *m_sub_lbl{nullptr};
};

// Theme-aware Page Header widget
class HigPageHeader final : public wxPanel {
public:
    HigPageHeader(wxWindow *parent, const wxString &title, const wxString &subtitle)
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        m_title = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_title->SetLabelText(title);
        m_title->SetFont(FontTitle(20));
        sizer->Add(m_title, 0, wxBOTTOM, 3);

        m_subtitle = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_subtitle->SetLabelText(subtitle);
        m_subtitle->SetFont(FontBody(11));
        sizer->Add(m_subtitle, 0);

        SetSizer(sizer);
        ApplyTheme();
    }

    void ApplyTheme() {
        const auto &p = Current();
        SetBackgroundColour(p.canvas_bg);
        m_title->SetForegroundColour(p.text_primary);
        m_subtitle->SetForegroundColour(p.text_muted);
        Refresh(false);
    }

private:
    wxStaticText *m_title{nullptr};
    wxStaticText *m_subtitle{nullptr};
};

// ============================================================================
// Branded Apple-HIG Detail Popup Dialog (Centered SysMon Logo + Themed Cards)
// ============================================================================
struct DetailRow {
    wxString label;
    wxString value;
    bool is_url{false};
};

struct DetailBlock {
    wxString heading;
    wxString body;
    bool monospace{false};
};

inline void ShowDetailDialog(wxWindow *parent, const wxString &window_title,
                             const wxString &heading, const wxString &subtitle,
                             const std::vector<DetailRow> &rows,
                             const std::vector<DetailBlock> &blocks,
                             const wxBitmap &custom_logo = wxNullBitmap) {
    const auto &pal = Current();

    wxDialog dlg(parent, wxID_ANY, window_title, wxDefaultPosition, wxSize(560, 520),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetMinSize(wxSize(460, 380));
    dlg.SetBackgroundColour(pal.canvas_bg);
    if (wxIconBundle bundle = utils::LoadAppIconBundle(); !bundle.IsEmpty()) {
        dlg.SetIcons(bundle);
    }

    auto *root = new wxBoxSizer(wxVERTICAL);

    // Centered Branded Header with Custom App Logo (or SysMon Logo fallback)
    auto *hero = new wxBoxSizer(wxVERTICAL);
    wxBitmap logo = custom_logo;
    if (!logo.IsOk()) {
        const wxString icon_path = utils::FindAppIconPath();
        if (!icon_path.IsEmpty()) {
            logo = utils::LoadCircularBitmap(icon_path, 68);
        }
    }
    if (logo.IsOk()) {
        auto *logo_bmp = new wxStaticBitmap(&dlg, wxID_ANY, logo);
        hero->Add(logo_bmp, 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, 10);
    }

    auto *title_lbl = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
    title_lbl->SetLabelText(heading);
    title_lbl->SetFont(FontTitle(16));
    title_lbl->SetForegroundColour(pal.text_primary);
    hero->Add(title_lbl, 0, wxALIGN_CENTER_HORIZONTAL);

    if (!subtitle.IsEmpty()) {
        auto *sub_lbl = new wxStaticText(&dlg, wxID_ANY, wxEmptyString);
        sub_lbl->SetLabelText(subtitle);
        sub_lbl->SetFont(FontCaption(10));
        sub_lbl->SetForegroundColour(pal.accent);
        hero->Add(sub_lbl, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, 4);
    }
    root->Add(hero, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 22);
    root->AddSpacer(14);

    // Scrollable Content Area
    auto *scroll = new wxScrolledWindow(&dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxBORDER_NONE);
    scroll->SetBackgroundColour(pal.canvas_bg);
    scroll->SetScrollRate(0, 16);
    auto *scroll_sizer = new wxBoxSizer(wxVERTICAL);

    // Metadata Key-Value Card
    if (!rows.empty()) {
        auto *meta_card = new HigCardPanel(scroll);
        auto *grid = new wxFlexGridSizer(2, 8, 18);
        grid->AddGrowableCol(1, 1);

        for (const auto &row : rows) {
            if (row.value.IsEmpty()) {
                continue;
            }
            auto *k = new wxStaticText(meta_card, wxID_ANY, wxEmptyString);
            k->SetLabelText(row.label);
            k->SetFont(FontSection(10));
            k->SetForegroundColour(pal.text_muted);
            grid->Add(k, 0, wxALIGN_TOP);

            if (row.is_url &&
                (row.value.StartsWith("http://") || row.value.StartsWith("https://"))) {
                auto *link = new wxHyperlinkCtrl(meta_card, wxID_ANY, row.value, row.value);
                link->SetFont(FontBody(10));
                link->SetBackgroundColour(pal.card_bg);
                link->SetNormalColour(pal.accent);
                link->SetHoverColour(pal.accent_soft);
                link->SetVisitedColour(pal.accent);
                grid->Add(link, 1, wxEXPAND);
            } else {
                auto *v = new wxStaticText(meta_card, wxID_ANY, wxEmptyString);
                v->SetLabelText(row.value);
                v->SetFont(FontBody(10));
                v->SetForegroundColour(pal.text_primary);
                v->Wrap(340);
                grid->Add(v, 1, wxEXPAND);
            }
        }
        meta_card->Body()->Add(grid, 0, wxEXPAND | wxTOP, 10);
        scroll_sizer->Add(meta_card, 0, wxEXPAND | wxBOTTOM, 12);
    }

    // Long-Text Section Cards (Description, Dependencies, Command, etc.)
    for (const auto &blk : blocks) {
        if (blk.body.IsEmpty()) {
            continue;
        }
        auto *blk_card = new HigCardPanel(scroll, blk.heading);
        auto *txt = new wxStaticText(blk_card, wxID_ANY, wxEmptyString);
        txt->SetLabelText(blk.body);
        txt->SetFont(blk.monospace ? FontMono(9) : FontBody(10));
        txt->SetForegroundColour(pal.text_secondary);
        txt->Wrap(470);
        blk_card->Body()->Add(txt, 0, wxEXPAND);
        scroll_sizer->Add(blk_card, 0, wxEXPAND | wxBOTTOM, 12);
    }

    scroll->SetSizer(scroll_sizer);
    root->Add(scroll, 1, wxEXPAND | wxLEFT | wxRIGHT, 20);

    // Bottom Action Row: Copy Details + Close
    auto *actions = new wxBoxSizer(wxHORIZONTAL);
    auto *btn_copy = new wxButton(&dlg, wxID_ANY, "Copy Details");
    btn_copy->SetFont(FontBody(10));
    btn_copy->Bind(wxEVT_BUTTON, [btn_copy, heading, rows, blocks](wxCommandEvent &) {
        wxString plain;
        plain << heading << "\n";
        for (const auto &r : rows) {
            if (!r.value.IsEmpty()) {
                plain << r.label << ": " << r.value << "\n";
            }
        }
        for (const auto &b : blocks) {
            if (!b.body.IsEmpty()) {
                plain << "\n" << b.heading << ":\n" << b.body << "\n";
            }
        }
        if (wxTheClipboard->Open()) {
            wxTheClipboard->SetData(new wxTextDataObject(plain));
            wxTheClipboard->Close();
            btn_copy->SetLabel("Copied!");
        }
    });

    auto *btn_close = new wxButton(&dlg, wxID_OK, "Close");
    btn_close->SetFont(FontSection(10));
    btn_close->SetDefault();

    actions->Add(btn_copy, 0, wxALIGN_CENTER_VERTICAL);
    actions->AddStretchSpacer(1);
    actions->Add(btn_close, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(actions, 0, wxEXPAND | wxALL, 18);

    dlg.SetSizer(root);
    dlg.SetEscapeId(wxID_OK);
    dlg.Layout();
    dlg.CentreOnParent();
    dlg.ShowModal();
}

}  // namespace sysmon::theme
