#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_wx_util.h"

#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace lixteen::wb
{

// Reusable Apple Sequoia rounded pill toggle switch (zero flicker, theme-aware)
class SequoiaToggleSwitch : public wxControl
{
public:
    SequoiaToggleSwitch(wxWindow* aParent, bool aValue = false)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_value(aValue)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        const wxSize sz(FromDIP(42), FromDIP(24));
        SetMinSize(sz);
        SetMaxSize(sz);

        Bind(wxEVT_PAINT, &SequoiaToggleSwitch::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            if (!IsEnabled()) return;
            SetValue(!m_value, true);
        });
    }

    bool GetValue() const { return m_value; }

    void SetValue(bool aVal, bool aNotify = false)
    {
        if (m_value == aVal) return;
        m_value = aVal;
        Refresh(false);
        if (aNotify && m_onChanged)
        {
            m_onChanged(m_value);
        }
    }

    void SetOnChanged(std::function<void(bool)> aFn) { m_onChanged = std::move(aFn); }

protected:
    wxSize DoGetBestSize() const override { return wxSize(FromDIP(42), FromDIP(24)); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxPaintDC             paintDc(this);
        const wxSize          sz  = GetClientSize();
        if (sz.x <= 4 || sz.y <= 4) return;
        const auto            mode = LixteenGetActiveThemeMode();
        const MacThemePalette pal  = GetMacPalette(mode);
        const wxColour        bg   = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;

        const std::uint64_t stateKey =
            (static_cast<std::uint64_t>(mode) & 0x7ULL) |
            (m_value ? 8ULL : 0ULL) |
            (m_hovered ? 16ULL : 0ULL) |
            (IsEnabled() ? 32ULL : 0ULL) |
            (static_cast<std::uint64_t>(bg.GetRGBA()) << 8);

        if (m_cachedBmp.IsOk() && m_cachedSz == sz && m_cachedKey == stateKey)
        {
            paintDc.DrawBitmap(m_cachedBmp, 0, 0, false);
            return;
        }

        m_cachedBmp = wxBitmap(sz.x, sz.y, 24);
        if (!m_cachedBmp.IsOk()) return;
        wxMemoryDC dc(m_cachedBmp);
        dc.SetBackground(wxBrush(bg));
        dc.Clear();

        if (std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc)); gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            const double pad = 1.0;
            const double tw  = std::max(28.0, sz.x - pad * 2.0);
            const double th  = std::max(18.0, sz.y - pad * 2.0);
            const double r   = th * 0.5;

            wxColour trackCol = m_value ? pal.accent : (pal.dark ? wxColour(74, 82, 98) : wxColour(203, 213, 225));
            if (!IsEnabled())
            {
                trackCol = pal.dark ? wxColour(55, 60, 72) : wxColour(220, 226, 234);
            }
            else if (m_hovered && !m_value)
            {
                trackCol = pal.dark ? wxColour(88, 96, 114) : wxColour(185, 198, 214);
            }

            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(gc->CreateBrush(wxBrush(trackCol)));
            gc->DrawRoundedRectangle(pad, pad, tw, th, r);

            const double knobD = th - 4.0;
            const double knobX = m_value ? (pad + tw - knobD - 2.0) : (pad + 2.0);
            const double knobY = pad + 2.0;
            gc->SetBrush(gc->CreateBrush(wxBrush(wxColour(255, 255, 255))));
            gc->DrawEllipse(knobX, knobY, knobD, knobD);
        }
        dc.SelectObject(wxNullBitmap);
        m_cachedSz  = sz;
        m_cachedKey = stateKey;
        paintDc.DrawBitmap(m_cachedBmp, 0, 0, false);
    }

    wxBitmap                  m_cachedBmp;
    wxSize                    m_cachedSz{-1, -1};
    std::uint64_t             m_cachedKey = 0;
    bool                      m_value     = false;
    bool                      m_hovered   = false;
    std::function<void(bool)> m_onChanged;
};

// Crisp single-line mechanical keycap pill (e.g. [G] or [Shift] + [G])
class SequoiaKeycapRow : public wxPanel
{
public:
    SequoiaKeycapRow(wxWindow* aParent, std::vector<wxString> aKeys)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_keys(std::move(aKeys))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        recomputeBestSize();
        Bind(wxEVT_PAINT, &SequoiaKeycapRow::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

protected:
    wxSize DoGetBestSize() const override { return m_bestSz; }

private:
    void recomputeBestSize()
    {
        wxInfoDC     dc(this);
        const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0);
        dc.SetFont(f);
        int totalW = 0;
        const int capH = FromDIP(24);
        for (size_t i = 0; i < m_keys.size(); ++i)
        {
            int tw = 0, th = 0;
            dc.GetTextExtent(m_keys[i], &tw, &th);
            const int cw = std::max(FromDIP(26), tw + FromDIP(14));
            totalW += cw;
            if (i + 1 < m_keys.size())
                totalW += FromDIP(16);
        }
        m_bestSz = wxSize(std::max(FromDIP(28), totalW + FromDIP(2)), capH + FromDIP(2));
        SetMinSize(m_bestSz);
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        const wxColour bg = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
        dc.SetBackground(wxBrush(bg));
        dc.Clear();

        const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0);
        const wxFont pf = LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -1.5);
        const int    capH = FromDIP(24);
        const int    y0   = std::max(0, (GetClientSize().y - capH) / 2);

        std::vector<std::tuple<wxString, wxFont, wxColour, int, int>> runs;
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            int x = 1;
            for (size_t i = 0; i < m_keys.size(); ++i)
            {
                dc.SetFont(f);
                int tw = 0, th = 0;
                dc.GetTextExtent(m_keys[i], &tw, &th);
                const int cw = std::max(FromDIP(26), tw + FromDIP(14));

                gc->SetBrush(gc->CreateBrush(wxBrush(pal.surfaceBg)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.btnCapsuleBorder, 1.0)));
                gc->DrawRoundedRectangle(x + 0.5, y0 + 0.5, cw - 1.0, capH - 1.0, FromDIP(6));

                // Subtle bottom bevel line for physical keycap feel
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.5)));
                gc->StrokeLine(x + FromDIP(4), y0 + capH - 1.2, x + cw - FromDIP(4), y0 + capH - 1.2);

                runs.emplace_back(m_keys[i], f, pal.textPrimary, x + (cw - tw) / 2, y0 + (capH - th) / 2);
                x += cw;

                if (i + 1 < m_keys.size())
                {
                    const wxString plusTxt = wxS("+");
                    dc.SetFont(pf);
                    int pw = 0, ph = 0;
                    dc.GetTextExtent(plusTxt, &pw, &ph);
                    runs.emplace_back(plusTxt, pf, pal.textSecondary, x + (FromDIP(16) - pw) / 2, y0 + (capH - ph) / 2);
                    x += FromDIP(16);
                }
            }
        }
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (const auto& [txt, font, col, tx, ty] : runs)
        {
            dc.SetFont(font);
            dc.SetTextForeground(col);
            dc.DrawText(txt, tx, ty);
        }
    }

    std::vector<wxString> m_keys;
    wxSize                m_bestSz;
};

// Illustrated interactive selection card with custom vector engineering diagram (图文并茂直选卡)
class SequoiaVisualChoiceCard : public wxControl
{
public:
    using DiagramDrawFn = std::function<void(wxGraphicsContext&, const wxRect&, const MacThemePalette&)>;

    SequoiaVisualChoiceCard(wxWindow* aParent,
                            const wxString& aTitle,
                            const wxString& aSubtitle,
                            const wxString& aTag,
                            bool aDarkDiagramBg,
                            DiagramDrawFn aDrawFn)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_title(aTitle)
        , m_subtitle(aSubtitle)
        , m_tag(aTag)
        , m_darkDiagramBg(aDarkDiagramBg)
        , m_drawFn(std::move(aDrawFn))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        SetMinSize(wxSize(FromDIP(142), FromDIP(124)));

        Bind(wxEVT_PAINT, &SequoiaVisualChoiceCard::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            if (m_onClick) m_onClick();
        });
    }

    void SetSelected(bool aSelected)
    {
        if (m_selected != aSelected)
        {
            m_selected = aSelected;
            Refresh(false);
        }
    }
    bool IsSelected() const { return m_selected; }
    void SetOnClick(std::function<void()> aFn) { m_onClick = std::move(aFn); }

protected:
    wxSize DoGetBestSize() const override { return wxSize(FromDIP(156), FromDIP(128)); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        const wxColour pbg = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
        dc.SetBackground(wxBrush(pbg));
        dc.Clear();
        if (sz.x < 40 || sz.y < 40) return;

        const wxFont titleF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.8);
        const wxFont subF   = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.8);
        const wxFont tagF   = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.2);

        const int pad = FromDIP(8);
        const int svgH = FromDIP(58);
        const wxRect svgRect(pad, pad, std::max(20, sz.x - pad * 2), svgH);

        std::vector<std::tuple<wxString, wxFont, wxColour, int, int>> textRuns;
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            const wxColour cardFill = m_selected ? pal.accentBlueSoftBg
                                                 : (m_hovered ? pal.btnHoverBg : pal.surfaceBg);
            const wxColour cardBorder = m_selected ? pal.accent
                                                   : (m_hovered ? pal.btnCapsuleBorder : pal.hairline);
            const double borderW = m_selected ? 1.8 : 1.0;

            gc->SetBrush(gc->CreateBrush(wxBrush(cardFill)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(cardBorder, borderW)));
            gc->DrawRoundedRectangle(1.0, 1.0, sz.x - 2.0, sz.y - 2.0, FromDIP(10));

            // Diagram viewport canvas
            const wxColour diagBg = m_darkDiagramBg
                                        ? wxColour(20, 25, 35)
                                        : (pal.dark ? wxColour(26, 31, 43) : wxColour(251, 250, 244));
            const wxColour diagRim = m_darkDiagramBg ? wxColour(42, 50, 66) : pal.hairline;
            gc->SetBrush(gc->CreateBrush(wxBrush(diagBg)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(diagRim, 1.0)));
            gc->DrawRoundedRectangle(svgRect.x + 0.5, svgRect.y + 0.5, svgRect.width - 1.0, svgRect.height - 1.0, FromDIP(7));

            if (m_drawFn)
            {
                gc->PushState();
                gc->Clip(svgRect.x + 1, svgRect.y + 1, svgRect.width - 2, svgRect.height - 2);
                m_drawFn(*gc, svgRect, pal);
                gc->PopState();
            }

            const int titleY = svgRect.GetBottom() + FromDIP(6);
            int tw = 0, th = 0;
            dc.SetFont(titleF);
            dc.GetTextExtent(m_title, &tw, &th);
            textRuns.emplace_back(m_title, titleF, m_selected ? pal.accent : pal.textPrimary, pad, titleY);

            if (!m_tag.IsEmpty())
            {
                dc.SetFont(tagF);
                int gw = 0, gh = 0;
                dc.GetTextExtent(m_tag, &gw, &gh);
                const int pillW = gw + FromDIP(10);
                const int pillH = gh + FromDIP(3);
                const int px    = sz.x - pad - pillW;
                const int py    = titleY + std::max(0, (th - pillH) / 2);
                if (px > pad + tw + FromDIP(4))
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentGreenSoftBg)));
                    gc->DrawRoundedRectangle(px, py, pillW, pillH, pillH * 0.5);
                    textRuns.emplace_back(m_tag, tagF, pal.statusGreen, px + FromDIP(5), py + FromDIP(1));
                }
            }

            const int subY = titleY + th + FromDIP(3);
            dc.SetFont(subF);
            wxString subFitted = wxControl::Ellipsize(m_subtitle, dc, wxELLIPSIZE_END, std::max(20, sz.x - pad * 2));
            textRuns.emplace_back(subFitted, subF, pal.textSecondary, pad, subY);
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (const auto& [txt, font, col, tx, ty] : textRuns)
        {
            dc.SetFont(font);
            dc.SetTextForeground(col);
            dc.DrawText(txt, tx, ty);
        }
    }

    wxString              m_title;
    wxString              m_subtitle;
    wxString              m_tag;
    bool                  m_darkDiagramBg = true;
    bool                  m_selected      = false;
    bool                  m_hovered       = false;
    DiagramDrawFn         m_drawFn;
    std::function<void()> m_onClick;
};

// Reusable live vector canvas panel (for Junction Dot preview & Serpentine Meander annotated diagram)
class SequoiaLiveDiagramBox : public wxPanel
{
public:
    using DrawFn = std::function<void(wxDC&, wxGraphicsContext&, const wxSize&, const MacThemePalette&)>;

    SequoiaLiveDiagramBox(wxWindow* aParent, int aWidthDip, int aHeightDip, bool aDarkBg, DrawFn aFn)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_darkBg(aDarkBg)
        , m_drawFn(std::move(aFn))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(wxSize(aWidthDip > 0 ? FromDIP(aWidthDip) : -1, FromDIP(aHeightDip)));
        Bind(wxEVT_PAINT, &SequoiaLiveDiagramBox::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        const wxColour pbg = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
        dc.SetBackground(wxBrush(pbg));
        dc.Clear();
        if (sz.x < 16 || sz.y < 16) return;

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const wxColour bg = m_darkBg ? wxColour(20, 25, 35)
                                     : (pal.dark ? wxColour(26, 31, 43) : wxColour(251, 250, 244));
        const wxColour rim = m_darkBg ? wxColour(42, 50, 66) : pal.hairline;
        gc->SetBrush(gc->CreateBrush(wxBrush(bg)));
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rim, 1.0)));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

        if (m_drawFn)
        {
            m_drawFn(dc, *gc, sz, pal);
        }
    }

    bool   m_darkBg = true;
    DrawFn m_drawFn;
};

inline wxTextCtrl* MakeSequoiaNumberInput(wxWindow* aParent,
                                          const wxString& aInitial,
                                          int aWidthDip = 72)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    auto* tc = new wxTextCtrl(aParent, wxID_ANY, aInitial, wxDefaultPosition,
                              wxSize(aParent->FromDIP(aWidthDip), aParent->FromDIP(LixteenScaleUiDip(28))),
                              wxTE_RIGHT | wxBORDER_THEME);
    LixteenSetWindowFontRole(tc, LIXTEEN_FONT_ROLE::MONO_CODE, wxFONTWEIGHT_SEMIBOLD);
    tc->SetBackgroundColour(pal.inputBg);
    tc->SetForegroundColour(pal.textPrimary);
    return tc;
}

inline wxTextCtrl* MakeSequoiaTextInput(wxWindow* aParent,
                                        const wxString& aInitial,
                                        const wxString& aHint = wxEmptyString,
                                        int aMinWidthDip = 180,
                                        long aExtraStyle = 0)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    auto* tc = new wxTextCtrl(aParent, wxID_ANY, aInitial, wxDefaultPosition,
                              wxSize(aParent->FromDIP(aMinWidthDip), aParent->FromDIP(LixteenScaleUiDip(29))),
                              wxBORDER_THEME | aExtraStyle);
    LixteenSetWindowFontRole(tc, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    tc->SetBackgroundColour(pal.inputBg);
    tc->SetForegroundColour(pal.textPrimary);
    if (!aHint.IsEmpty())
    {
        tc->SetHint(aHint);
    }
    return tc;
}

inline wxTextCtrl* MakeSequoiaPasswordInput(wxWindow* aParent,
                                            const wxString& aHint = wxEmptyString,
                                            int aMinWidthDip = 180)
{
    return MakeSequoiaTextInput(aParent, wxEmptyString, aHint, aMinWidthDip, wxTE_PASSWORD);
}

// Reusable Sequoia card row with title, optional subtitle (with clean vertical breathing room),
// and right-aligned Apple Toggle Switch.
inline SequoiaToggleSwitch* AddSequoiaSwitchRow(wxWindow*                 aCard,
                                                wxBoxSizer*               aCardSizer,
                                                const wxString&           aTitle,
                                                const wxString&           aSubtitle,
                                                bool                      aInitialValue,
                                                std::function<void(bool)> aOnChanged,
                                                bool                      aTopDivider = false)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    const wxColour bg = aCard->GetBackgroundColour().IsOk() ? aCard->GetBackgroundColour() : pal.cardBg;
    if (aTopDivider)
    {
        auto* div = new wxPanel(aCard, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        div->SetName(wxS("LixteenHairline"));
        div->SetBackgroundColour(pal.hairline);
        aCardSizer->Add(div, 0, wxEXPAND | wxTOP | wxBOTTOM, aCard->FromDIP(8));
    }

    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* col = new wxBoxSizer(wxVERTICAL);

    auto* titleLbl = new wxStaticText(aCard, wxID_ANY, aTitle);
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD);
    titleLbl->SetBackgroundColour(bg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    col->Add(titleLbl, 0, wxEXPAND);

    if (!aSubtitle.IsEmpty())
    {
        auto* subLbl = new wxStaticText(aCard, wxID_ANY, aSubtitle);
        subLbl->SetName(wxS("LixteenMacMuted"));
        LixteenSetWindowFontRole(subLbl, LIXTEEN_FONT_ROLE::CAPTION);
        subLbl->SetBackgroundColour(bg);
        subLbl->SetForegroundColour(pal.textSecondary);
        col->Add(subLbl, 0, wxEXPAND | wxTOP, aCard->FromDIP(3));
    }

    auto* sw = new SequoiaToggleSwitch(aCard, aInitialValue);
    sw->SetOnChanged(std::move(aOnChanged));

    row->Add(col, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, aCard->FromDIP(14));
    row->Add(sw, 0, wxALIGN_CENTER_VERTICAL);
    aCardSizer->Add(row, 0, wxEXPAND);
    return sw;
}

}  // namespace lixteen::wb
