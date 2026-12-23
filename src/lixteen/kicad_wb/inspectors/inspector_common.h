#pragma once

#include "kicad_wb/lixteen_prop_lib_dock_host.h"
#include "kicad_wb/lixteen_lcsc_browser_dialog.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_parts_preview_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/parts_database.h"
#include "lixteen/util/str.h"

#include <kiway_player.h>
#include <json_common.h>

#include <wx/app.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/toplevel.h>
#include <wx/vlbox.h>
#include <wx/wupdlock.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>


namespace lixteen::wb::inspector_detail
{
inline std::string LowerAscii(std::string_view aText) { return lixteen::util::ToLowerAscii(aText); }

inline std::string TrimAsciiCopy(std::string_view s) { return lixteen::util::TrimAscii(s); }

inline bool ParseDoubleFlexible(const std::string& aText, double& aOutVal)
{
    const std::string t = TrimAsciiCopy(aText);
    if (t.empty()) return false;
    char* endPtr = nullptr;
    const double v = std::strtod(t.c_str(), &endPtr);
    if (endPtr == t.c_str() || !std::isfinite(v)) return false;
    aOutVal = v;
    return true;
}

inline std::string FormatCoordForUnit(double aMm, bool aImperialMil)
{
    char buf[64]{};
    if (aImperialMil)
    {
        const double mil = aMm / 0.0254;
        std::snprintf(buf, sizeof(buf), "%.2f", mil);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "%.3f", aMm);
    }
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

inline void DrawMiniBadge(wxGraphicsContext& gc,
                          const wxFont&      font,
                          const wxString&    txt,
                          double             x,
                          double             y,
                          double             h,
                          const wxColour&    fill,
                          const wxColour&    border,
                          const wxColour&    fg,
                          double             padX = 5.0,
                          double*            outW = nullptr)
{
    gc.SetFont(font, fg);
    double tw = 0, th = 0, td = 0, te = 0;
    gc.GetTextExtent(txt, &tw, &th, &td, &te);
    const double w = tw + padX * 2.0;
    gc.SetBrush(wxBrush(fill));
    gc.SetPen(border.IsOk() ? wxPen(border, 1.0) : *wxTRANSPARENT_PEN);
    gc.DrawRoundedRectangle(x, y, w, h, h * 0.5);
    gc.DrawText(txt, x + padX, y + (h - th) * 0.5);
    if (outW) *outW = w;
}

// Apple macOS Sequoia / Figma-grade inspector color tokens across Light / Eye-Care / Dark
struct SequoiaInspectorColors
{
    LIXTEEN_THEME_MODE mode = LIXTEEN_THEME_MODE::LIGHT;
    bool               dark = false;
    wxColour           chromeBg;
    wxColour           cardBg;
    wxColour           cardBorder;
    wxColour           inputBg;
    wxColour           inputBorder;
    wxColour           inputFocusBg;
    wxColour           inputFocusBorder;
    wxColour           inputReadOnlyBg;
    wxColour           softBlueBg;
    wxColour           softBlueBorder;
    wxColour           softBlueFg;
    wxColour           mutedPillBg;
    wxColour           mutedPillBorder;
    wxColour           mutedPillFg;
    wxColour           lockActiveBg;
    wxColour           lockActiveBorder;
    wxColour           lockActiveFg;
    wxColour           hoverBg;
    wxColour           textPrimary;
    wxColour           textSecondary;
    wxColour           hairline;
};

inline SequoiaInspectorColors GetSequoiaInspectorColors(LIXTEEN_THEME_MODE aMode = LixteenGetActiveThemeMode())
{
    const MacThemePalette  pal = GetMacPalette(aMode);
    SequoiaInspectorColors c;
    c.mode          = aMode;
    c.dark          = (aMode == LIXTEEN_THEME_MODE::DARK);
    c.chromeBg      = pal.chromeBg;
    c.cardBg        = pal.surfaceBg;
    c.hoverBg       = pal.btnHoverBg;
    c.textPrimary   = pal.textPrimary;
    c.textSecondary = pal.textSecondary;
    c.hairline      = pal.hairline;

    if (aMode == LIXTEEN_THEME_MODE::DARK)
    {
        c.cardBorder       = wxColour(49, 56, 71);
        c.inputBg          = wxColour(24, 28, 36);
        c.inputBorder      = wxColour(54, 62, 79);
        c.inputFocusBg     = wxColour(28, 34, 46);
        c.inputFocusBorder = pal.accent;
        c.inputReadOnlyBg  = wxColour(26, 31, 41);
        c.softBlueBg       = wxColour(26, 58, 104);
        c.softBlueBorder   = wxColour(59, 125, 221);
        c.softBlueFg       = wxColour(203, 228, 255);
        c.mutedPillBg      = wxColour(37, 43, 56);
        c.mutedPillBorder  = wxColour(58, 67, 84);
        c.mutedPillFg      = wxColour(148, 163, 184);
        c.lockActiveBg     = wxColour(74, 46, 20);
        c.lockActiveBorder = wxColour(180, 114, 42);
        c.lockActiveFg     = wxColour(253, 224, 71);
    }
    else if (aMode == LIXTEEN_THEME_MODE::EYECARE)
    {
        c.cardBorder       = wxColour(210, 219, 201);
        c.inputBg          = wxColour(238, 242, 232);
        c.inputBorder      = wxColour(196, 208, 186);
        c.inputFocusBg     = wxColour(250, 252, 247);
        c.inputFocusBorder = pal.accent;
        c.inputReadOnlyBg  = wxColour(235, 240, 229);
        c.softBlueBg       = wxColour(213, 232, 250);
        c.softBlueBorder   = wxColour(145, 192, 238);
        c.softBlueFg       = wxColour(9, 73, 155);
        c.mutedPillBg      = wxColour(234, 239, 228);
        c.mutedPillBorder  = wxColour(198, 209, 188);
        c.mutedPillFg      = wxColour(92, 108, 86);
        c.lockActiveBg     = wxColour(249, 236, 196);
        c.lockActiveBorder = wxColour(222, 178, 82);
        c.lockActiveFg     = wxColour(154, 78, 12);
    }
    else
    {
        c.cardBorder       = wxColour(226, 232, 240);
        c.inputBg          = wxColour(246, 248, 252);
        c.inputBorder      = wxColour(216, 224, 234);
        c.inputFocusBg     = wxColour(255, 255, 255);
        c.inputFocusBorder = pal.accent;
        c.inputReadOnlyBg  = wxColour(243, 246, 251);
        c.softBlueBg       = wxColour(230, 241, 255);
        c.softBlueBorder   = wxColour(179, 212, 252);
        c.softBlueFg       = wxColour(10, 88, 202);
        c.mutedPillBg      = wxColour(243, 245, 249);
        c.mutedPillBorder  = wxColour(220, 226, 235);
        c.mutedPillFg      = wxColour(100, 116, 139);
        c.lockActiveBg     = wxColour(254, 243, 199);
        c.lockActiveBorder = wxColour(245, 194, 78);
        c.lockActiveFg     = wxColour(180, 83, 9);
    }
    return c;
}

// Pixel-accurate CJK + ASCII line wrapper (fixes wxStaticText::Wrap ignoring Chinese lines without spaces)
inline wxString WrapTextCjkPx(wxWindow* aWin, const wxFont& aFont, const wxString& aText, int aMaxPx)
{
    if (!aWin || aText.IsEmpty()) return aText;
    const int limitPx = std::max(aWin->FromDIP(96), aMaxPx);
    wxInfoDC dc(aWin);
    dc.SetFont(aFont.IsOk() ? aFont : aWin->GetFont());

    wxString out;
    size_t   pos = 0;
    while (pos <= aText.length())
    {
        const size_t   nl   = aText.find(wxS('\n'), pos);
        const wxString para = (nl == wxString::npos) ? aText.Mid(pos) : aText.Mid(pos, nl - pos);
        if (!out.IsEmpty()) out += wxS('\n');

        if (para.IsEmpty())
        {
            if (nl == wxString::npos) break;
            pos = nl + 1;
            continue;
        }

        int fullW = 0, fullH = 0;
        dc.GetTextExtent(para, &fullW, &fullH);
        if (fullW <= limitPx)
        {
            out += para;
        }
        else
        {
            // O(L) single-call Win32 GetTextExtentExPointW prefix scan instead of O(L^2) per-char GetTextExtent!
            wxArrayInt extents;
            if (dc.GetPartialTextExtents(para, extents) && extents.size() == para.length())
            {
                size_t lineStart   = 0;
                int    baseExtent  = 0;
                while (lineStart < para.length())
                {
                    size_t i = lineStart;
                    while (i < para.length() && (extents[i] - baseExtent) <= limitPx)
                    {
                        ++i;
                    }
                    if (i == lineStart)
                    {
                        ++i;  // Ensure progress even if a single glyph exceeds limitPx
                    }
                    if (lineStart > 0) out += wxS('\n');
                    out += para.Mid(lineStart, i - lineStart);
                    while (i < para.length() && para[i] == wxS(' '))
                    {
                        ++i;
                    }
                    lineStart  = i;
                    baseExtent = (lineStart > 0) ? extents[lineStart - 1] : 0;
                }
            }
            else
            {
                wxString curLine;
                for (size_t i = 0; i < para.length(); ++i)
                {
                    const wxUniChar ch   = para[i];
                    const wxString  cand = curLine + ch;
                    int cw = 0, chPx = 0;
                    dc.GetTextExtent(cand, &cw, &chPx);
                    if (cw > limitPx && !curLine.IsEmpty())
                    {
                        out += curLine;
                        out += wxS('\n');
                        curLine.clear();
                        if (ch != wxS(' ')) curLine += ch;
                    }
                    else
                    {
                        curLine = cand;
                    }
                }
                if (!curLine.IsEmpty()) out += curLine;
            }
        }

        if (nl == wxString::npos) break;
        pos = nl + 1;
    }
    return out;
}

inline bool SetStaticTextIfChanged(wxStaticText* aLbl, const wxString& aText, const wxColour* aFg = nullptr)
{
    if (!aLbl) return false;
    bool changed = false;
    if (aLbl->GetLabel() != aText)
    {
        aLbl->SetLabel(aText);
        changed = true;
    }
    if (aFg && aFg->IsOk() && aLbl->GetForegroundColour() != *aFg)
    {
        aLbl->SetForegroundColour(*aFg);
        aLbl->Refresh(false);
        changed = true;
    }
    return changed;
}

inline bool SetWindowShownIfChanged(wxWindow* aWin, bool aShow)
{
    if (!aWin || aWin->IsShown() == aShow) return false;
    aWin->Show(aShow);
    return true;
}

inline bool SetCheckBoxIfChanged(wxCheckBox* aChk, bool aVal)
{
    if (!aChk || aChk->GetValue() == aVal) return false;
    aChk->SetValue(aVal);
    return true;
}

// Clamps a vertical wxScrolledWindow strictly to its client width in a single frozen pass
// (eliminates FitInside() horizontal virtual-width blowout, scroll jump, and child erase flicker)
inline void RefreshSequoiaVerticalScroll(wxScrolledWindow* aScroll)
{
    if (!aScroll || aScroll->IsBeingDeleted()) return;
    wxSizer* sz = aScroll->GetSizer();
    if (!sz) return;

    wxWindowUpdateLocker lock(aScroll);
    const wxSize clientSz = aScroll->GetClientSize();
    const int    cw       = clientSz.x;
    const int    ch       = clientSz.y;
    if (cw <= 24)
    {
        aScroll->Layout();
        return;
    }

    const int    minH    = sz->GetMinSize().y;
    const int    targetH = std::max(minH, ch);
    const wxSize curVs   = aScroll->GetVirtualSize();
    if (curVs.x != cw || curVs.y != targetH)
    {
        aScroll->SetVirtualSize(cw, targetH);
        // Vertical scrollbar appearance/disappearance changes client width once — settle cleanly inside lock
        const wxSize clientSz2 = aScroll->GetClientSize();
        if (clientSz2.x > 24 && clientSz2.x != cw)
        {
            const int targetH2 = std::max(sz->GetMinSize().y, clientSz2.y);
            aScroll->SetVirtualSize(clientSz2.x, targetH2);
        }
    }
    aScroll->Layout();
}

inline void ToggleInspectorSectionSmooth(wxScrolledWindow* aScroll,
                                         wxWindow*         aOuterPanel,
                                         wxWindow*         aCard,
                                         bool              aExpand)
{
    // Lock only the inner scroll container rather than aOuterPanel to avoid a full-dock
    // Win32 RedrawWindow(RDW_ALLCHILDREN) storm across header, tabs, and sibling panes.
    wxWindow* lockTarget = aScroll ? static_cast<wxWindow*>(aScroll) : aOuterPanel;
    std::unique_ptr<wxWindowUpdateLocker> lock;
    if (lockTarget && !lockTarget->IsBeingDeleted())
    {
        lock = std::make_unique<wxWindowUpdateLocker>(lockTarget);
    }
    if (aCard && aCard->IsShown() != aExpand)
    {
        aCard->Show(aExpand);
    }
    if (aScroll)
    {
        RefreshSequoiaVerticalScroll(aScroll);
    }
    else if (aOuterPanel)
    {
        aOuterPanel->Layout();
    }
}

inline void SetupSequoiaVerticalScroll(wxScrolledWindow* aScroll)
{
    if (!aScroll) return;
    aScroll->SetWindowStyleFlag(aScroll->GetWindowStyleFlag() | wxCLIP_CHILDREN);
    aScroll->SetScrollRate(0, aScroll->FromDIP(14));
    auto inResize = std::make_shared<bool>(false);
    aScroll->Bind(wxEVT_SIZE, [aScroll, inResize](wxSizeEvent& aEvt) {
        aEvt.Skip();
        if (!aScroll || aScroll->IsBeingDeleted() || *inResize) return;
        wxSizer* sz = aScroll->GetSizer();
        if (!sz) return;
        const wxSize csz = aScroll->GetClientSize();
        if (csz.x <= 24) return;
        const wxSize vs      = aScroll->GetVirtualSize();
        const int    targetH = std::max(sz->GetMinSize().y, csz.y);
        if (vs.x != csz.x || vs.y != targetH)
        {
            *inResize = true;
            wxWindowUpdateLocker lock(aScroll);
            aScroll->SetVirtualSize(csz.x, targetH);
            aScroll->Layout();
            *inResize = false;
        }
    });
}

// Backward-compatible aliases used by companion inspector panels
inline void SyncScrollWidthClamp(wxScrolledWindow* aScroll) { RefreshSequoiaVerticalScroll(aScroll); }
inline void BindScrollWidthClamp(wxScrolledWindow* aScroll) { SetupSequoiaVerticalScroll(aScroll); }

// Crisp Sequoia inline header: Bold title ("PCB · U1" / "原理图 · U12") + inline soft-blue pill ("SMD · 24P")
class SequoiaInspectorHeader : public wxPanel
{
public:
    SequoiaInspectorHeader(wxWindow*          aParent,
                           const std::string& aTitle = "元器件属性",
                           const std::string& aBadge = {})
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_title(wxString::FromUTF8(aTitle))
        , m_badge(wxString::FromUTF8(aBadge))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        syncMetrics();
        Bind(wxEVT_PAINT, &SequoiaInspectorHeader::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetTitleAndBadge(const std::string& aTitle, const std::string& aBadge)
    {
        const wxString wt = wxString::FromUTF8(aTitle);
        const wxString wb = wxString::FromUTF8(aBadge);
        if (m_title != wt || m_badge != wb)
        {
            m_title = wt;
            m_badge = wb;
            Refresh(false);
        }
    }

    void ApplyTheme(bool /*aDark*/)
    {
        syncMetrics();
        Refresh(false);
    }

private:
    void syncMetrics()
    {
        const int h = FromDIP(LixteenScaleUiDip(30));
        if (GetMinSize().y != h || GetMaxSize().y != h)
        {
            SetMinSize(wxSize(FromDIP(60), h));
            SetMaxSize(wxSize(-1, h));
            InvalidateBestSize();
        }
    }

    void onPaint(wxPaintEvent&)
    {
        syncMetrics();
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz = GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();

        dc.SetBrush(wxBrush(c.chromeBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x <= 8 || sz.y <= 8) return;

        const wxFont titleFont = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5);
        const wxFont badgeFont = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5);

        int badgeW = 0;
        int badgeH = 0;
        int btW = 0, btH = 0;
        const int badgePadX = FromDIP(7);
        const int gap       = FromDIP(7);

        if (!m_badge.IsEmpty())
        {
            dc.SetFont(badgeFont);
            dc.GetTextExtent(m_badge, &btW, &btH);
            badgeW = btW + badgePadX * 2;
            badgeH = std::min(sz.y - FromDIP(6), std::max(btH + FromDIP(5), FromDIP(LixteenScaleUiDip(20))));
        }

        const int leftPad   = FromDIP(2);
        const int rightPad  = FromDIP(2);
        const int reservedW = (!m_badge.IsEmpty() ? (gap + badgeW) : 0) + leftPad + rightPad;
        const int maxTitleW = std::max(FromDIP(36), sz.x - reservedW);

        dc.SetFont(titleFont);
        const wxString drawTitle = wxControl::Ellipsize(m_title, dc, wxELLIPSIZE_END, maxTitleW);
        int            ttW = 0, ttH = 0;
        dc.GetTextExtent(drawTitle, &ttW, &ttH);

        const int badgeX = leftPad + ttW + gap;
        const int badgeY = (sz.y - badgeH) / 2;

        if (!m_badge.IsEmpty() && badgeX + badgeW <= sz.x + FromDIP(2))
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(wxBrush(c.softBlueBg));
                gc->SetPen(wxPen(c.softBlueBorder, 1.0));
                gc->DrawRoundedRectangle(badgeX + 0.5, badgeY + 0.5,
                                         std::max(8, badgeW - 1), std::max(8, badgeH - 1),
                                         badgeH * 0.5);
            }
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(titleFont);
        dc.SetTextForeground(c.textPrimary);
        dc.DrawText(drawTitle, leftPad, (sz.y - ttH) / 2);

        if (!m_badge.IsEmpty() && badgeX + badgeW <= sz.x + FromDIP(2))
        {
            dc.SetFont(badgeFont);
            dc.SetTextForeground(c.softBlueFg);
            dc.DrawText(m_badge, badgeX + (badgeW - btW) / 2, badgeY + (badgeH - btH) / 2);
        }
    }

    wxString m_title;
    wxString m_badge;
};

// Crisp collapsible section bar matching Apple macOS Sequoia disclosure style
class InspectorSectionHeader : public wxPanel
{
public:
    InspectorSectionHeader(wxWindow*                 aParent,
                           const std::string&        aTitle,
                           bool                      aDark,
                           bool                      aExpanded,
                           std::function<void(bool)> aOnToggle,
                           bool                      aShowTopHairline = false)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_title(wxString::FromUTF8(aTitle))
        , m_dark(aDark)
        , m_expanded(aExpanded)
        , m_showTopHairline(aShowTopHairline)
        , m_onToggle(std::move(aOnToggle))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        syncMetrics();
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, &InspectorSectionHeader::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            m_expanded = !m_expanded;
            Refresh(false);
            if (m_onToggle) m_onToggle(m_expanded);
        });
    }

    void SetTitle(const std::string& aTitle)
    {
        const wxString w = wxString::FromUTF8(aTitle);
        if (m_title != w)
        {
            m_title = w;
            Refresh(false);
        }
    }

    void SetExpanded(bool aExpanded, bool aNotify = false)
    {
        if (m_expanded != aExpanded)
        {
            m_expanded = aExpanded;
            Refresh(false);
            if (aNotify && m_onToggle) m_onToggle(m_expanded);
        }
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        syncMetrics();
        Refresh(false);
    }

    bool IsExpanded() const { return m_expanded; }

private:
    void syncMetrics()
    {
        const int h = FromDIP(LixteenScaleUiDip(26));
        if (GetMinSize().y != h || GetMaxSize().y != h)
        {
            SetMinSize(wxSize(FromDIP(48), h));
            SetMaxSize(wxSize(-1, h));
            InvalidateBestSize();
        }
    }

    void onPaint(wxPaintEvent&)
    {
        syncMetrics();
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz = GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();
        dc.SetBrush(wxBrush(c.chromeBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x <= 8 || sz.y <= 8) return;

        const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5);
        dc.SetFont(f);
        const int      textX    = FromDIP(18);
        const int      maxTextW = std::max(FromDIP(24), sz.x - textX - FromDIP(8));
        const wxString drawTxt  = wxControl::Ellipsize(m_title, dc, wxELLIPSIZE_END, maxTextW);
        int            tw = 0, th = 0;
        dc.GetTextExtent(drawTxt, &tw, &th);

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

                if (m_hovered)
                {
                    gc->SetBrush(wxBrush(c.hoverBg));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(FromDIP(1), FromDIP(1),
                                             std::max(4, sz.x - FromDIP(2)), std::max(4, sz.y - FromDIP(2)),
                                             FromDIP(6));
                }

                // Crisp disclosure triangle
                const double cx  = FromDIP(8);
                const double cy  = sz.y * 0.5;
                const double tri = FromDIP(3.0);
                gc->SetPen(wxNullPen);
                gc->SetBrush(wxBrush(c.textSecondary));
                wxGraphicsPath tp = gc->CreatePath();
                if (m_expanded)
                {
                    tp.MoveToPoint(cx - tri, cy - tri * 0.55);
                    tp.AddLineToPoint(cx + tri, cy - tri * 0.55);
                    tp.AddLineToPoint(cx, cy + tri);
                }
                else
                {
                    tp.MoveToPoint(cx - tri * 0.55, cy - tri);
                    tp.AddLineToPoint(cx + tri, cy);
                    tp.AddLineToPoint(cx - tri * 0.55, cy + tri);
                }
                tp.CloseSubpath();
                gc->FillPath(tp);

                // Clean hairline extending right of title
                const double lineX = static_cast<double>(textX + tw + FromDIP(8));
                if (lineX < sz.x - FromDIP(6))
                {
                    gc->SetPen(wxPen(c.hairline, 1.0));
                    gc->StrokeLine(lineX, sz.y * 0.5, sz.x - FromDIP(4), sz.y * 0.5);
                }
            }
        }

        // Crisp native GDI text (zero blurry GDI+ text)
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(f);
        dc.SetTextForeground(c.textPrimary);
        dc.DrawText(drawTxt, textX, (sz.y - th) / 2);
    }

    wxString                  m_title;
    bool                      m_dark            = true;
    bool                      m_expanded        = true;
    bool                      m_hovered         = false;
    bool                      m_showTopHairline = false;
    std::function<void(bool)> m_onToggle;
};

// Crisp Sequoia pill toggle icon button: soft-blue Eye visibility pill or amber Lock pill
class MiniVectorToggleIcon : public wxPanel
{
public:
    enum class Kind { Eye, Lock };

    MiniVectorToggleIcon(wxWindow*                 aParent,
                         Kind                      aKind,
                         bool                      aDark,
                         bool                      aInitialState,
                         const std::string&        aTooltip,
                         std::function<void(bool)> aOnToggle)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_kind(aKind)
        , m_dark(aDark)
        , m_active(aInitialState)
        , m_onToggle(std::move(aOnToggle))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        syncMetrics();
        SetCursor(wxCursor(wxCURSOR_HAND));
        SetToolTip(wxString::FromUTF8(aTooltip));
        Bind(wxEVT_PAINT, &MiniVectorToggleIcon::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            m_active = !m_active;
            Refresh(false);
            if (m_onToggle) m_onToggle(m_active);
        });
    }

    void SetActive(bool aActive)
    {
        if (m_active != aActive)
        {
            m_active = aActive;
            Refresh(false);
        }
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        syncMetrics();
        Refresh(false);
    }

private:
    void syncMetrics()
    {
        const wxSize target = FromDIP(wxSize(LixteenScaleUiDip(28), LixteenScaleUiDip(26)));
        if (GetMinSize() != target || GetMaxSize() != target)
        {
            SetMinSize(target);
            SetMaxSize(target);
            InvalidateBestSize();
        }
    }

    void onPaint(wxPaintEvent&)
    {
        syncMetrics();
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz = GetClientSize();
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();
        wxColour                     parentBg = c.cardBg;
        if (GetParent() && GetParent()->GetBackgroundColour().IsOk())
        {
            parentBg = GetParent()->GetBackgroundColour();
        }
        dc.SetBrush(wxBrush(parentBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x <= 4 || sz.y <= 4) return;

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        wxColour fill   = c.mutedPillBg;
        wxColour border = c.mutedPillBorder;
        wxColour fg     = c.mutedPillFg;
        if (m_kind == Kind::Eye && m_active)
        {
            fill   = c.softBlueBg;
            border = c.softBlueBorder;
            fg     = c.softBlueFg;
        }
        else if (m_kind == Kind::Lock && m_active)
        {
            fill   = c.lockActiveBg;
            border = c.lockActiveBorder;
            fg     = c.lockActiveFg;
        }

        if (m_hovered)
        {
            border = (m_kind == Kind::Eye && m_active) ? c.inputFocusBorder : c.textSecondary;
        }

        gc->SetBrush(wxBrush(fill));
        gc->SetPen(wxPen(border, 1.0));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(7));

        const double cx = sz.x * 0.5;
        const double cy = sz.y * 0.5;

        if (m_kind == Kind::Eye)
        {
            gc->SetPen(wxPen(fg, 1.4));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            wxGraphicsPath p = gc->CreatePath();
            const double   rx = FromDIP(6.4);
            const double   ry = FromDIP(4.0);
            p.MoveToPoint(cx - rx, cy);
            p.AddQuadCurveToPoint(cx, cy - ry * 1.45, cx + rx, cy);
            p.AddQuadCurveToPoint(cx, cy + ry * 1.45, cx - rx, cy);
            gc->StrokePath(p);
            gc->SetBrush(wxBrush(fg));
            gc->SetPen(*wxTRANSPARENT_PEN);
            const double pr = FromDIP(2.0);
            gc->DrawEllipse(cx - pr, cy - pr, pr * 2.0, pr * 2.0);
            if (!m_active)
            {
                gc->SetPen(wxPen(fg, 1.45));
                gc->StrokeLine(cx - FromDIP(5.2), cy + FromDIP(4.8), cx + FromDIP(5.2), cy - FromDIP(4.8));
            }
        }
        else
        {
            gc->SetPen(wxPen(fg, 1.4));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            const double bw = FromDIP(9.0);
            const double bh = FromDIP(7.0);
            const double bx = cx - bw * 0.5;
            const double by = cy - FromDIP(0.5);
            wxGraphicsPath sh = gc->CreatePath();
            const double   sr = FromDIP(2.8);
            if (m_active)
            {
                sh.AddArc(cx, by - FromDIP(1.0), sr, 3.14159265, 0.0, true);
                sh.MoveToPoint(cx - sr, by - FromDIP(1.0));
                sh.AddLineToPoint(cx - sr, by);
                sh.MoveToPoint(cx + sr, by - FromDIP(1.0));
                sh.AddLineToPoint(cx + sr, by);
            }
            else
            {
                sh.AddArc(cx - FromDIP(1.2), by - FromDIP(2.0), sr, 3.14159265, -0.25, true);
                sh.MoveToPoint(cx - FromDIP(1.2) - sr, by - FromDIP(2.0));
                sh.AddLineToPoint(cx - FromDIP(1.2) - sr, by);
            }
            gc->StrokePath(sh);
            gc->SetBrush(m_active ? wxBrush(fg) : *wxTRANSPARENT_BRUSH);
            gc->DrawRoundedRectangle(bx, by, bw, bh, FromDIP(2.0));
        }
    }

    Kind                      m_kind;
    bool                      m_dark    = true;
    bool                      m_active  = true;
    bool                      m_hovered = false;
    std::function<void(bool)> m_onToggle;
};

// Crisp Apple Sequoia tinted rounded input shell wrapping a borderless wxTextCtrl with accent focus ring
struct RoundedInputBox
{
    MacCardPanel*             shell         = nullptr;
    wxTextCtrl*               ctrl          = nullptr;
    wxPanel*                  resizeGrip    = nullptr;
    std::shared_ptr<int>      userHeightDip;
    std::shared_ptr<wxString> syncedValue   = std::make_shared<wxString>();
    std::shared_ptr<bool>     userDirty     = std::make_shared<bool>(false);
    bool                      multiLine     = false;
    bool                      readOnly      = false;
    int                       minWidthDip   = 36;
};

inline void RelayoutInspectorAncestors(wxWindow* aWin)
{
    wxScrolledWindow* enclosingScroll = nullptr;
    wxWindow*         cur             = aWin;
    for (int depth = 0; cur && depth < 8; ++depth, cur = cur->GetParent())
    {
        cur->InvalidateBestSize();
        cur->Layout();
        if (auto* sw = dynamic_cast<wxScrolledWindow*>(cur))
        {
            enclosingScroll = sw;
            break;
        }
    }
    if (enclosingScroll)
    {
        RefreshSequoiaVerticalScroll(enclosingScroll);
        if (wxWindow* p = enclosingScroll->GetParent())
            p->Layout();
    }
}

inline void SyncMultilineInputHeight(const RoundedInputBox& aBox)
{
    if (!aBox.multiLine || !aBox.ctrl || !aBox.shell || aBox.ctrl->IsBeingDeleted())
        return;

    const int ctrlW   = aBox.ctrl->FromDIP(aBox.minWidthDip);
    int       targetH = 0;
    const int userDip = aBox.userHeightDip ? *aBox.userHeightDip : 0;

    if (userDip > 0)
    {
        targetH = aBox.ctrl->FromDIP(std::clamp(userDip, 36, 280));
    }
    else
    {
        wxInfoDC dc(aBox.ctrl);
        dc.SetFont(aBox.ctrl->GetFont());
        const int lineH  = std::max(aBox.ctrl->FromDIP(15), dc.GetCharHeight() + aBox.ctrl->FromDIP(2));
        const int availW = std::max(aBox.ctrl->FromDIP(96), aBox.ctrl->GetClientSize().x - aBox.ctrl->FromDIP(6));

        const wxString val = aBox.ctrl->GetValue();
        int totalLines     = 0;
        if (val.IsEmpty())
        {
            totalLines = 2;
        }
        else
        {
            size_t pos = 0;
            while (pos <= val.length())
            {
                const size_t nl   = val.find(wxS('\n'), pos);
                const wxString ln = (nl == wxString::npos) ? val.Mid(pos) : val.Mid(pos, nl - pos);
                if (ln.IsEmpty())
                {
                    ++totalLines;
                }
                else
                {
                    int pw = 0, ph = 0;
                    dc.GetTextExtent(ln, &pw, &ph);
                    totalLines += std::max(1, (pw + availW - 1) / availW);
                }
                if (nl == wxString::npos) break;
                pos = nl + 1;
            }
        }
        totalLines     = std::clamp(totalLines, 2, 9);
        const int minH = aBox.ctrl->FromDIP(LixteenScaleUiDip(38));
        const int maxH = aBox.ctrl->FromDIP(LixteenScaleUiDip(168));
        targetH        = std::clamp(totalLines * lineH + aBox.ctrl->FromDIP(8), minH, maxH);
    }

    if (aBox.ctrl->GetMinSize().y != targetH)
    {
        aBox.ctrl->SetMinSize(wxSize(ctrlW, targetH));
        aBox.ctrl->SetSize(wxSize(aBox.ctrl->GetSize().x, targetH));
        aBox.ctrl->InvalidateBestSize();
        RelayoutInspectorAncestors(aBox.shell);
    }
}

class MultilineResizeGrip final : public wxPanel
{
public:
    MultilineResizeGrip(wxWindow* aParent, RoundedInputBox aBox)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_box(std::move(aBox))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        const int h = FromDIP(8);
        SetMinSize(wxSize(FromDIP(24), h));
        SetMaxSize(wxSize(-1, h));
        SetCursor(wxCursor(wxCURSOR_SIZENS));
        SetToolTip(wxString::FromUTF8("向下拖动调节输入框高度 · 双击恢复按内容自适应"));

        Bind(wxEVT_PAINT, &MultilineResizeGrip::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
            if (!m_dragging) { m_hovered = false; Refresh(false); }
        });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt) {
            if (!m_box.ctrl || !m_box.userHeightDip) return;
            m_dragging     = true;
            m_startScreenY = ClientToScreen(aEvt.GetPosition()).y;
            m_startHeight  = std::max(m_box.ctrl->GetSize().y, m_box.ctrl->GetMinSize().y);
            if (!HasCapture()) CaptureMouse();
            Refresh(false);
        });
        Bind(wxEVT_MOTION, [this](wxMouseEvent& aEvt) {
            if (!m_dragging || !m_box.ctrl || !m_box.userHeightDip) return;
            const int curY   = ClientToScreen(aEvt.GetPosition()).y;
            const int nextPx = std::clamp(m_startHeight + (curY - m_startScreenY), FromDIP(36), FromDIP(280));
            const int dipY   = std::clamp(ToDIP(wxSize(0, nextPx)).y, 36, 280);
            *m_box.userHeightDip = dipY;
            SyncMultilineInputHeight(m_box);
        });
        auto endDrag = [this]() {
            if (!m_dragging) return;
            m_dragging = false;
            if (HasCapture()) ReleaseMouse();
            Refresh(false);
        };
        Bind(wxEVT_LEFT_UP, [endDrag](wxMouseEvent&) { endDrag(); });
        Bind(wxEVT_MOUSE_CAPTURE_LOST, [endDrag](wxMouseCaptureLostEvent&) { endDrag(); });
        Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent&) {
            if (m_box.userHeightDip) *m_box.userHeightDip = 0;
            SyncMultilineInputHeight(m_box);
        });
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC        dc(this);
        const wxSize                 sz     = GetClientSize();
        const SequoiaInspectorColors c      = GetSequoiaInspectorColors();
        const bool                   hasFoc = (m_box.ctrl && wxWindow::FindFocus() == m_box.ctrl);
        const wxColour               bg     = m_box.readOnly ? c.inputReadOnlyBg : (hasFoc ? c.inputFocusBg : c.inputBg);

        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));
        if (sz.x < 16 || sz.y < 4) return;

        const wxColour barCol = (m_dragging || m_hovered) ? c.inputFocusBorder : c.inputBorder;
        const double   barW   = std::min(static_cast<double>(sz.x - FromDIP(16)), static_cast<double>(FromDIP(28)));
        const double   barH   = static_cast<double>(FromDIP(2));
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(barCol));
            gc->DrawRoundedRectangle((sz.x - barW) * 0.5, (sz.y - barH) * 0.5, barW, barH, barH * 0.5);
        }
    }

    RoundedInputBox m_box;
    bool            m_hovered      = false;
    bool            m_dragging     = false;
    int             m_startScreenY = 0;
    int             m_startHeight  = 0;
};

inline RoundedInputBox MakeRoundedInput(wxWindow*             aParent,
                                        bool                  /*aDark*/,
                                        const std::string&    aHint,
                                        std::function<void()> aOnCommit,
                                        int                   aMinWidthDip = 40,
                                        bool                  aMultiLine   = false,
                                        bool                  aRightAlign  = false,
                                        bool                  aReadOnly    = false)
{
    const SequoiaInspectorColors c = GetSequoiaInspectorColors();
    RoundedInputBox              box;
    box.multiLine     = aMultiLine;
    box.readOnly      = aReadOnly;
    box.minWidthDip   = std::min(aMinWidthDip, 52);
    box.userHeightDip = std::make_shared<int>(0);

    const wxColour restBg = aReadOnly ? c.inputReadOnlyBg : c.inputBg;
    box.shell = new MacCardPanel(aParent, 7);
    box.shell->SetCardColours(restBg, c.inputBorder);

    auto* sz    = new wxBoxSizer(wxHORIZONTAL);
    long  style = wxBORDER_NONE | (aMultiLine ? (wxTE_MULTILINE | wxTE_NO_VSCROLL) : wxTE_PROCESS_ENTER);
    if (aRightAlign && !aMultiLine) style |= wxTE_RIGHT;
    if (aReadOnly) style |= wxTE_READONLY;

    const int ctrlH = aParent->FromDIP(LixteenScaleUiDip(aMultiLine ? 40 : 18));
    const int ctrlW = aParent->FromDIP(box.minWidthDip);
    box.ctrl        = new wxTextCtrl(box.shell, wxID_ANY, wxEmptyString,
                                     wxDefaultPosition, wxSize(ctrlW, ctrlH), style);
    box.ctrl->SetMinSize(wxSize(ctrlW, ctrlH));
    if (!aHint.empty()) box.ctrl->SetHint(wxString::FromUTF8(aHint));
    box.ctrl->SetBackgroundColour(restBg);
    box.ctrl->SetForegroundColour(c.textPrimary);
    box.ctrl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));

    const int padX = aParent->FromDIP(6);
    const int padY = aParent->FromDIP(4);
    sz->Add(box.ctrl, 1, wxEXPAND | wxLEFT | wxRIGHT, padX);
    auto* outerSz = new wxBoxSizer(wxVERTICAL);
    outerSz->Add(sz, 1, wxEXPAND | wxTOP | (aMultiLine ? 0 : wxBOTTOM), padY);
    if (aMultiLine)
    {
        box.resizeGrip = new MultilineResizeGrip(box.shell, box);
        outerSz->Add(box.resizeGrip, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, aParent->FromDIP(2));
    }
    box.shell->SetSizer(outerSz);

    auto* shellPtr  = box.shell;
    auto* ctrlPtr   = box.ctrl;
    auto* gripPtr   = box.resizeGrip;
    auto  syncedVal = box.syncedValue;
    auto  dirtyFlag = box.userDirty;
    if (!aReadOnly && shellPtr && ctrlPtr)
    {
        shellPtr->SetCursor(wxCursor(wxCURSOR_IBEAM));
        shellPtr->Bind(wxEVT_LEFT_DOWN, [ctrlPtr](wxMouseEvent& e) {
            if (ctrlPtr && !ctrlPtr->IsBeingDeleted())
            {
                ctrlPtr->SetFocus();
                ctrlPtr->SetInsertionPointEnd();
            }
            e.Skip(false);
        });
        shellPtr->Bind(wxEVT_LEFT_DCLICK, [ctrlPtr](wxMouseEvent& e) {
            if (ctrlPtr && !ctrlPtr->IsBeingDeleted())
            {
                ctrlPtr->SetFocus();
                ctrlPtr->SelectAll();
            }
            e.Skip(false);
        });
    }
    ctrlPtr->Bind(wxEVT_SET_FOCUS, [shellPtr, ctrlPtr, gripPtr, syncedVal, dirtyFlag, aReadOnly](wxFocusEvent& e) {
        if (ctrlPtr && !ctrlPtr->IsBeingDeleted() && !*dirtyFlag)
        {
            *syncedVal = ctrlPtr->GetValue();
        }
        const SequoiaInspectorColors sc = GetSequoiaInspectorColors();
        const wxColour               bg = aReadOnly ? sc.inputReadOnlyBg : sc.inputFocusBg;
        if (shellPtr && !shellPtr->IsBeingDeleted())
        {
            shellPtr->SetCardColours(bg, sc.inputFocusBorder);
            shellPtr->Refresh(false);
        }
        if (ctrlPtr && !ctrlPtr->IsBeingDeleted())
        {
            ctrlPtr->SetBackgroundColour(bg);
            ctrlPtr->Refresh(false);
        }
        if (gripPtr && !gripPtr->IsBeingDeleted())
            gripPtr->Refresh(false);
        e.Skip();
    });
    ctrlPtr->Bind(wxEVT_KILL_FOCUS, [shellPtr, ctrlPtr, gripPtr, syncedVal, dirtyFlag, aOnCommit, aReadOnly](wxFocusEvent& e) {
        const SequoiaInspectorColors sc = GetSequoiaInspectorColors();
        const wxColour               bg = aReadOnly ? sc.inputReadOnlyBg : sc.inputBg;
        if (shellPtr && !shellPtr->IsBeingDeleted())
        {
            shellPtr->SetCardColours(bg, sc.inputBorder);
            shellPtr->Refresh(false);
        }
        if (ctrlPtr && !ctrlPtr->IsBeingDeleted())
        {
            ctrlPtr->SetBackgroundColour(bg);
            ctrlPtr->Refresh(false);
        }
        if (gripPtr && !gripPtr->IsBeingDeleted())
            gripPtr->Refresh(false);

        if (!aReadOnly && ctrlPtr && !ctrlPtr->IsBeingDeleted())
        {
            const wxString curVal       = ctrlPtr->GetValue();
            const bool     shouldCommit = (*dirtyFlag && curVal != *syncedVal);
            *dirtyFlag                  = false;
            *syncedVal                  = curVal;
            if (shouldCommit && aOnCommit)
                aOnCommit();
        }
        e.Skip();
    });

    RoundedInputBox boxCopy = box;
    ctrlPtr->Bind(wxEVT_TEXT, [boxCopy, ctrlPtr, syncedVal, dirtyFlag, aMultiLine, aReadOnly](wxCommandEvent& e) {
        if (ctrlPtr && !ctrlPtr->IsBeingDeleted())
        {
            if (!aReadOnly && wxWindow::FindFocus() == ctrlPtr)
            {
                *dirtyFlag = (ctrlPtr->GetValue() != *syncedVal);
            }
            else
            {
                *syncedVal = ctrlPtr->GetValue();
                *dirtyFlag = false;
            }
            if (aMultiLine)
            {
                SyncMultilineInputHeight(boxCopy);
            }
        }
        e.Skip();
    });

    if (aMultiLine)
    {
        ctrlPtr->Bind(wxEVT_SIZE, [boxCopy](wxSizeEvent& e) {
            e.Skip();
            if (boxCopy.ctrl && !boxCopy.ctrl->IsBeingDeleted())
            {
                boxCopy.ctrl->CallAfter([boxCopy]() {
                    if (boxCopy.ctrl && !boxCopy.ctrl->IsBeingDeleted())
                        SyncMultilineInputHeight(boxCopy);
                });
            }
        });
    }
    else
    {
        ctrlPtr->Bind(wxEVT_TEXT_ENTER, [ctrlPtr, syncedVal, dirtyFlag, aOnCommit, aReadOnly](wxCommandEvent&) {
            if (aReadOnly || !ctrlPtr || ctrlPtr->IsBeingDeleted())
                return;
            const wxString curVal       = ctrlPtr->GetValue();
            const bool     shouldCommit = (*dirtyFlag || curVal != *syncedVal);
            *dirtyFlag                  = false;
            *syncedVal                  = curVal;
            if (shouldCommit && aOnCommit)
                aOnCommit();
        });
    }
    return box;
}

inline void SetRoundedInputTextProgrammatic(RoundedInputBox& aBox, const wxString& aVal)
{
    if (aBox.syncedValue)
        *aBox.syncedValue = aVal;
    if (aBox.userDirty)
        *aBox.userDirty = false;
    if (aBox.ctrl && !aBox.ctrl->IsBeingDeleted())
    {
        if (aBox.ctrl->GetValue() != aVal)
            aBox.ctrl->ChangeValue(aVal);
        if (aBox.multiLine)
            SyncMultilineInputHeight(aBox);
    }
}

using RoundedInput = RoundedInputBox;

inline void ApplyRoundedInputTheme(RoundedInputBox& aBox, bool /*aDark*/)
{
    const SequoiaInspectorColors c      = GetSequoiaInspectorColors();
    const bool                   hasFoc = (aBox.ctrl && wxWindow::FindFocus() == aBox.ctrl);
    const wxColour               bg     = aBox.readOnly ? c.inputReadOnlyBg : (hasFoc ? c.inputFocusBg : c.inputBg);
    const wxColour               bdr    = hasFoc ? c.inputFocusBorder : c.inputBorder;
    if (aBox.shell)
    {
        aBox.shell->SetCardColours(bg, bdr);
        aBox.shell->Refresh(false);
    }
    if (aBox.ctrl)
    {
        aBox.ctrl->SetBackgroundColour(bg);
        aBox.ctrl->SetForegroundColour(c.textPrimary);
        aBox.ctrl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
        if (aBox.multiLine)
        {
            SyncMultilineInputHeight(aBox);
        }
        else
        {
            const int ctrlH = aBox.ctrl->FromDIP(LixteenScaleUiDip(18));
            const int ctrlW = aBox.ctrl->FromDIP(aBox.minWidthDip);
            aBox.ctrl->SetMinSize(wxSize(ctrlW, ctrlH));
            aBox.ctrl->InvalidateBestSize();
        }
        aBox.ctrl->Refresh(false);
    }
    if (aBox.resizeGrip)
    {
        aBox.resizeGrip->Refresh(false);
    }
}

// Helper to create & re-theme right-aligned form labels consistently across all inspectors
inline wxStaticText* MakeSequoiaFormLabel(wxWindow*          aParent,
                                          const std::string& aText,
                                          int                aWidthDip = 52)
{
    auto* st = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8(aText),
                                wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
    st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
    const int scaledMin = aParent->FromDIP(LixteenScaleUiDip(aWidthDip));
    const int naturalW  = st->GetBestSize().x + aParent->FromDIP(2);
    st->SetMinSize(wxSize(std::max(scaledMin, naturalW), -1));
    return st;
}

inline void RefreshSequoiaFormLabelFont(wxStaticText* aLbl, const wxColour& aBg, const wxColour& aFg, int aWidthDip = 52)
{
    if (!aLbl) return;
    aLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
    aLbl->SetBackgroundColour(aBg);
    aLbl->SetForegroundColour(aFg);
    const int scaledMin = aLbl->FromDIP(LixteenScaleUiDip(aWidthDip));
    const int naturalW  = aLbl->GetBestSize().x + aLbl->FromDIP(2);
    aLbl->SetMinSize(wxSize(std::max(scaledMin, naturalW), -1));
    aLbl->InvalidateBestSize();
}

}  // namespace lixteen::wb::inspector_detail
