#include "kicad_wb/lixteen_canvas_link_bar.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_split_workspace.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include <frame_type.h>
#include <json_common.h>
#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/display.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/regex.h>
#include <wx/toplevel.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include <algorithm>
#include <cmath>
#include <memory>

namespace lixteen::wb
{

namespace
{

wxFont MakeBoldBarFont(const wxWindow* /*aWin*/)
{
    // Tier-2 secondary canvas link bar: refined Regular (400) & -1.5pt so labels align harmoniously
    // with adjacent 15px tool icons and remain visually subordinate to the Tier-1 top toolbar.
    return LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5);
}

std::string EllipsizeUtf8(const std::string& aStr, size_t aMaxChars)
{
    const wxString ws = wxString::FromUTF8(aStr);
    if (ws.length() <= aMaxChars || aMaxChars < 4)
    {
        return aStr;
    }
    const wxString           truncated = ws.Left(aMaxChars - 1) + wxString::FromUTF8("…");
    const wxScopedCharBuffer buf       = truncated.ToUTF8();
    return buf ? std::string(buf.data(), buf.length()) : aStr;
}

void ResolveRibbonTint(const MacThemePalette& aPal,
                       MacSemanticTint aTint,
                       wxColour& aOutMain,
                       wxColour& aOutBg,
                       wxColour& aOutFg)
{
    aOutMain = ResolveMorandiTintColour(aPal, aTint);
    switch (aTint)
    {
        case MacSemanticTint::Blue:
            aOutBg   = aPal.accentBlueSoftBg;
            aOutFg   = aPal.accentBlueSoftFg;
            return;
        case MacSemanticTint::Teal:
            aOutBg   = aPal.accentTealSoftBg;
            aOutFg   = aPal.accentTealSoftFg;
            return;
        case MacSemanticTint::Amber:
            aOutBg   = aPal.accentAmberSoftBg;
            aOutFg   = aPal.accentAmberSoftFg;
            return;
        case MacSemanticTint::Green:
            aOutBg   = aPal.accentGreenSoftBg;
            aOutFg   = aPal.accentGreenSoftFg;
            return;
        case MacSemanticTint::Red:
            aOutBg   = aPal.accentRedSoftBg;
            aOutFg   = aPal.accentRedSoftFg;
            return;
        case MacSemanticTint::Violet:
            aOutBg   = aPal.accentVioletSoftBg;
            aOutFg   = aPal.accentVioletSoftFg;
            return;
        case MacSemanticTint::Copper:
            aOutBg   = aPal.accentCopperSoftBg;
            aOutFg   = aPal.accentCopperSoftFg;
            return;
        case MacSemanticTint::None:
        default:
            aOutBg   = aPal.btnCapsuleBg;
            aOutFg   = aPal.textPrimary;
            return;
    }
}

struct SequoiaActivePillColors
{
    wxColour fill;
    wxColour hoverFill;
    wxColour pressFill;
    wxColour border;
    wxColour text;
    wxColour icon;
    wxColour divider;
};

SequoiaActivePillColors GetSequoiaActivePillColors(const MacThemePalette& aPal)
{
    const bool isEye = (aPal.mode == LIXTEEN_THEME_MODE::EYECARE);
    if (aPal.dark)
    {
        return {wxColour(26, 60, 108),   wxColour(34, 74, 132),   wxColour(20, 48, 88),
                wxColour(82, 160, 248),  wxColour(238, 246, 255), wxColour(198, 228, 255),
                wxColour(198, 228, 255, 76)};
    }
    if (isEye)
    {
        return {wxColour(200, 224, 246), wxColour(186, 215, 242), wxColour(172, 206, 238),
                wxColour(78, 146, 214),  wxColour(8, 56, 136),    wxColour(12, 76, 178),
                wxColour(12, 76, 178, 72)};
    }
    return {wxColour(216, 235, 255), wxColour(200, 226, 255), wxColour(184, 217, 255),
            wxColour(82, 156, 245),  wxColour(0, 58, 150),    wxColour(0, 82, 204),
            wxColour(0, 82, 204, 72)};
}

bool StrContains(const std::string& aHaystack, const char* aNeedle)
{
    return aNeedle && *aNeedle && aHaystack.find(aNeedle) != std::string::npos;
}

void ParseTooltipTitleAndShortcut(const wxString& aRawTip,
                                  const wxString& aFallbackLabel,
                                  wxString&       aOutTitle,
                                  wxString&       aOutShortcut,
                                  wxString&       aOutDesc)
{
    aOutTitle.clear();
    aOutShortcut.clear();
    aOutDesc = aRawTip;

    // Split primary title before ' · ' or '（' if present
    wxString head = aRawTip;
    const int dotPos = aRawTip.Find(wxString::FromUTF8(" · "));
    if (dotPos != wxNOT_FOUND)
    {
        head     = aRawTip.Left(dotPos).Trim(true).Trim(false);
        aOutDesc = aRawTip.Mid(dotPos + 3).Trim(true).Trim(false);
    }

    // Extract ASCII hotkey inside parentheses like "(W)", "(Ctrl+Shift+M)", "(Alt+3)", "(F4)"
    const int lp = head.Find(L'(');
    const int rp = (lp != wxNOT_FOUND) ? head.Find(L')') : wxNOT_FOUND;
    if (lp != wxNOT_FOUND && rp > lp + 1)
    {
        const wxString inside = head.Mid(lp + 1, rp - lp - 1).Trim(true).Trim(false);
        bool           asciiLike = !inside.IsEmpty() && inside.length() <= 18;
        for (wxUniChar ch : inside)
        {
            if (ch.GetValue() >= 128)
            {
                asciiLike = false;
                break;
            }
        }
        if (asciiLike)
        {
            aOutShortcut = inside;
            head = (head.Left(lp) + head.Mid(rp + 1)).Trim(true).Trim(false);
        }
    }

    if (head.length() > 20)
    {
        const int cnLp = head.Find(wxString::FromUTF8("（"));
        if (cnLp > 1 && cnLp <= 18)
        {
            if (aOutDesc == aRawTip)
            {
                aOutDesc = head.Mid(cnLp);
            }
            head = head.Left(cnLp).Trim(true).Trim(false);
        }
    }

    aOutTitle = head.IsEmpty() ? aFallbackLabel : head;
    if (aOutDesc == head)
    {
        aOutDesc.clear();
    }
}

wxColour MixCol(const wxColour& aA, const wxColour& aB, double aT)
{
    const double t = std::clamp(aT, 0.0, 1.0);
    auto mix = [&](int a0, int a1) -> unsigned char
    {
        return static_cast<unsigned char>(std::clamp(
            static_cast<int>(std::lround(a0 + (a1 - a0) * t)), 0, 255));
    };
    return wxColour(mix(aA.Red(), aB.Red()),
                    mix(aA.Green(), aB.Green()),
                    mix(aA.Blue(), aB.Blue()));
}

}  // namespace

// =============================================================================
// Non-activating Apple Sequoia Floating Tooltip Card (always floats cleanly
// above OpenGL canvases, never steals focus, instant slide across sibling tools)
// =============================================================================
class LixteenToolbarTooltipPopup final : public wxFrame
{
public:
    explicit LixteenToolbarTooltipPopup(wxWindow* aParent) :
            wxFrame(aParent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(10, 10),
                    wxFRAME_TOOL_WINDOW | wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR | wxBORDER_NONE)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
#ifdef __WXMSW__
        HWND hwnd = static_cast<HWND>(GetHWND());
        if (hwnd)
        {
            LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            // Click-through + non-activating + tool window: never steals focus, never blocks
            // clicks underneath, and never triggers spurious WM_MOUSELEAVE on the toolbar.
            ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
                                ex | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT);
        }
#endif
        Bind(wxEVT_PAINT, &LixteenToolbarTooltipPopup::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    bool AcceptsFocus() const override { return false; }
    bool AcceptsFocusFromKeyboard() const override { return false; }

    void ShowCard(const wxPoint& aAnchorScreenBottomCenter,
                  int            aAnchorTopScreenY,
                  const wxString& aTitle,
                  const wxString& aShortcut,
                  const wxString& aStateText,
                  int             aStateKind,  // 0=none, 1=active tool, 2=toggle on, 3=idle/off
                  const wxString& aDesc,
                  bool            aDark)
    {
        m_title     = aTitle;
        m_shortcut  = aShortcut;
        m_stateText = aStateText;
        m_stateKind = aStateKind;
        m_desc      = aDesc;
        m_dark      = aDark;

        const wxFont titleFont = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5);
        const wxFont chipFont  = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5);
        const wxFont descFont  = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0);

        wxInfoDC dc(this);
        const int padX    = FromDIP(11);
        const int padY    = FromDIP(8);
        const int maxCardW = FromDIP(310);

        int tw = 0, th = 0;
        dc.SetFont(titleFont);
        dc.GetTextExtent(m_title, &tw, &th);
        int topRowW = tw;
        int topRowH = th;

        int scW = 0, scH = 0;
        if (!m_shortcut.IsEmpty())
        {
            dc.SetFont(chipFont);
            dc.GetTextExtent(m_shortcut, &scW, &scH);
            scW += FromDIP(10);
            topRowW += FromDIP(6) + scW;
            topRowH = std::max(topRowH, scH + FromDIP(4));
        }

        int stW = 0, stH = 0;
        if (!m_stateText.IsEmpty())
        {
            dc.SetFont(chipFont);
            dc.GetTextExtent(m_stateText, &stW, &stH);
            stW += FromDIP(12);
            topRowW += FromDIP(6) + stW;
            topRowH = std::max(topRowH, stH + FromDIP(4));
        }

        m_descLines.clear();
        int descMaxW = 0;
        int descLineH = 0;
        if (!m_desc.IsEmpty())
        {
            dc.SetFont(descFont);
            const int wrapW = std::max(FromDIP(210), maxCardW - padX * 2);
            wxString  cur;
            int       cw = 0, ch = 0;
            dc.GetTextExtent(wxS("中"), &cw, &ch);
            descLineH = std::max(FromDIP(14), ch + FromDIP(2));

            for (size_t i = 0; i < m_desc.length(); ++i)
            {
                const wxUniChar uc = m_desc[i];
                if (uc == L'\n')
                {
                    if (!cur.IsEmpty())
                    {
                        dc.GetTextExtent(cur, &cw, &ch);
                        descMaxW = std::max(descMaxW, cw);
                        m_descLines.push_back(cur);
                        cur.clear();
                    }
                    continue;
                }
                const wxString next = cur + uc;
                dc.GetTextExtent(next, &cw, &ch);
                if (cw > wrapW && !cur.IsEmpty())
                {
                    int curW = 0, curH = 0;
                    dc.GetTextExtent(cur, &curW, &curH);
                    descMaxW = std::max(descMaxW, curW);
                    m_descLines.push_back(cur);
                    cur = wxString(uc);
                    if (m_descLines.size() >= 3)
                    {
                        break;
                    }
                }
                else
                {
                    cur = next;
                }
            }
            if (!cur.IsEmpty() && m_descLines.size() < 3)
            {
                dc.GetTextExtent(cur, &cw, &ch);
                descMaxW = std::max(descMaxW, cw);
                m_descLines.push_back(cur);
            }
        }

        const int contentW = std::max(topRowW, descMaxW);
        const int cardW    = std::clamp(contentW + padX * 2, FromDIP(136), maxCardW + FromDIP(24));
        const int gapY     = m_descLines.empty() ? 0 : FromDIP(5);
        const int cardH    = padY * 2 + topRowH + gapY + static_cast<int>(m_descLines.size()) * descLineH;

        int dispIdx = wxDisplay::GetFromPoint(aAnchorScreenBottomCenter);
        wxDisplay disp(dispIdx != wxNOT_FOUND ? static_cast<unsigned>(dispIdx) : 0U);
        const wxRect work = disp.GetClientArea();

        int x = aAnchorScreenBottomCenter.x - cardW / 2;
        x = std::clamp(x, work.GetLeft() + FromDIP(6), std::max(work.GetLeft() + FromDIP(6), work.GetRight() - cardW - FromDIP(6)));
        int y = aAnchorScreenBottomCenter.y + FromDIP(6);
        if (y + cardH > work.GetBottom() - FromDIP(6))
        {
            y = aAnchorTopScreenY - cardH - FromDIP(6);
        }

        SetSize(x, y, cardW, cardH);
#ifdef __WXMSW__
        HWND hwnd = static_cast<HWND>(GetHWND());
        if (hwnd)
        {
            // Keep above owner workbench frame (wxFRAME_FLOAT_ON_PARENT) without global
            // HWND_TOPMOST so opening the 3D viewer or switching apps never leaves a floating
            // card stuck on top of unrelated windows. Also keep wx's visibility state in sync.
            if (!IsShown())
            {
                ShowWithoutActivating();
            }
            ::SetWindowPos(hwnd, HWND_TOP, x, y, cardW, cardH,
                           SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        }
        else
#endif
        {
            ShowWithoutActivating();
        }
        m_visible = true;
        Refresh(false);
        Update();
    }

    void HideCard()
    {
        // Unconditionally hide at both Win32 and wx layers: never gate solely on wxWindow::IsShown(),
        // which can diverge after raw SetWindowPos(SWP_SHOWWINDOW) calls.
#ifdef __WXMSW__
        HWND hwnd = static_cast<HWND>(GetHWND());
        if (hwnd && ::IsWindowVisible(hwnd))
        {
            ::ShowWindow(hwnd, SW_HIDE);
        }
#endif
        if (IsShown())
        {
            Hide();
        }
        m_visible = false;
    }

    bool IsCardVisible() const
    {
#ifdef __WXMSW__
        HWND hwnd = static_cast<HWND>(GetHWND());
        if (hwnd && ::IsWindowVisible(hwnd))
        {
            return true;
        }
#endif
        return m_visible || IsShown();
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }
        const MacThemePalette pal = GetMacPalette(m_dark);
        const wxColour bgCol  = pal.dark ? wxColour(30, 35, 46) : wxColour(255, 255, 255);
        const wxColour brdCol = pal.dark ? wxColour(74, 86, 108) : wxColour(198, 206, 220);

        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.SetBrush(wxBrush(bgCol));
        dc.DrawRectangle(0, 0, sz.x, sz.y);

        const int padX = FromDIP(11);
        const int padY = FromDIP(8);
        const wxFont titleFont = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5);
        const wxFont chipFont  = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5);
        const wxFont descFont  = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0);

        int tw = 0, th = 0;
        dc.SetFont(titleFont);
        dc.GetTextExtent(m_title, &tw, &th);
        int scW = 0, scH = 0;
        if (!m_shortcut.IsEmpty())
        {
            dc.SetFont(chipFont);
            dc.GetTextExtent(m_shortcut, &scW, &scH);
        }
        int stW = 0, stH = 0;
        if (!m_stateText.IsEmpty())
        {
            dc.SetFont(chipFont);
            dc.GetTextExtent(m_stateText, &stW, &stH);
        }
        const int topRowH = std::max({th, scH + FromDIP(4), stH + FromDIP(4)});

        int scX = 0, stX = 0;
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(gc->CreateBrush(wxBrush(bgCol)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(brdCol, 1.0)));
                gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

                int curX = padX + tw;
                if (!m_shortcut.IsEmpty())
                {
                    curX += FromDIP(6);
                    scX = curX;
                    const int chipW = scW + FromDIP(10);
                    const int chipH = scH + FromDIP(3);
                    const int chipY = padY + (topRowH - chipH) / 2;
                    gc->SetBrush(gc->CreateBrush(wxBrush(pal.surfaceBg)));
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                    gc->DrawRoundedRectangle(curX + 0.5, chipY + 0.5, chipW - 1.0, chipH - 1.0, FromDIP(4));
                    curX += chipW;
                }
                if (!m_stateText.IsEmpty())
                {
                    curX += FromDIP(6);
                    stX = curX;
                    const int pillW = stW + FromDIP(12);
                    const int pillH = stH + FromDIP(3);
                    const int pillY = padY + (topRowH - pillH) / 2;
                    wxColour pBg = pal.surfaceBg;
                    if (m_stateKind == 1)
                        pBg = pal.accentBlueSoftBg;
                    else if (m_stateKind == 2)
                        pBg = pal.accentGreenSoftBg;
                    gc->SetBrush(gc->CreateBrush(wxBrush(pBg)));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(curX, pillY, pillW, pillH, pillH * 0.5);
                }
            }
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(titleFont);
        dc.SetTextForeground(pal.textPrimary);
        dc.DrawText(m_title, padX, padY + (topRowH - th) / 2);

        if (!m_shortcut.IsEmpty())
        {
            dc.SetFont(chipFont);
            dc.SetTextForeground(pal.textToolbarIdle);
            dc.DrawText(m_shortcut, scX + FromDIP(5), padY + (topRowH - scH) / 2);
        }
        if (!m_stateText.IsEmpty())
        {
            dc.SetFont(chipFont);
            wxColour sFg = pal.textSecondary;
            if (m_stateKind == 1)
                sFg = pal.accentBlueSoftFg;
            else if (m_stateKind == 2)
                sFg = pal.accentGreenSoftFg;
            dc.SetTextForeground(sFg);
            dc.DrawText(m_stateText, stX + FromDIP(6), padY + (topRowH - stH) / 2);
        }

        if (!m_descLines.empty())
        {
            dc.SetFont(descFont);
            dc.SetTextForeground(pal.textSecondary);
            int y = padY + topRowH + FromDIP(5);
            int cw = 0, ch = 0;
            dc.GetTextExtent(wxS("中"), &cw, &ch);
            const int lineH = std::max(FromDIP(14), ch + FromDIP(2));
            for (const wxString& ln : m_descLines)
            {
                dc.DrawText(ln, padX, y);
                y += lineH;
            }
        }
    }

    wxString              m_title;
    wxString              m_shortcut;
    wxString              m_stateText;
    int                   m_stateKind = 0;
    wxString              m_desc;
    std::vector<wxString> m_descLines;
    bool                  m_dark    = true;
    bool                  m_visible = false;
};

LIXTEEN_CANVAS_LINK_BAR::LIXTEEN_CANVAS_LINK_BAR(wxWindow* aParent,
                                                 LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
        m_host(aHost)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_ARROW));
    SetMinSize(wxSize(-1, FromDIP(PreferredHeightDip())));
    if (m_host)
    {
        m_dark                      = m_host->IsDarkWorkbenchTheme();
        m_ctx.cross_probing_enabled = m_host->GetUiPreferences().cross_probing_enabled;
        m_ctx.show_quick_parts_bar  = m_host->GetUiPreferences().show_quick_parts_bar;
    }

    Bind(wxEVT_PAINT, &LIXTEEN_CANVAS_LINK_BAR::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_MOTION, &LIXTEEN_CANVAS_LINK_BAR::onMouseMove, this);
    Bind(wxEVT_LEAVE_WINDOW, &LIXTEEN_CANVAS_LINK_BAR::onMouseLeave, this);
    Bind(wxEVT_LEFT_DOWN, &LIXTEEN_CANVAS_LINK_BAR::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &LIXTEEN_CANVAS_LINK_BAR::onLeftUp, this);
    Bind(wxEVT_RIGHT_UP, &LIXTEEN_CANVAS_LINK_BAR::onRightUp, this);
    Bind(wxEVT_SIZE, &LIXTEEN_CANVAS_LINK_BAR::onSize, this);
    Bind(wxEVT_SHOW, &LIXTEEN_CANVAS_LINK_BAR::onShow, this);
    m_holdTimer.SetOwner(this);
    m_syncTimer.SetOwner(this);
    m_tipTimer.SetOwner(this);
    m_tipWatchTimer.SetOwner(this);
    Bind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onHoldTimer, this, m_holdTimer.GetId());
    Bind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onSyncTimer, this, m_syncTimer.GetId());
    Bind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onTipTimer, this, m_tipTimer.GetId());
    Bind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onTipWatchTimer, this, m_tipWatchTimer.GetId());
    m_syncTimer.Start(680, wxTIMER_CONTINUOUS);
    m_ownerTlw = wxGetTopLevelParent(this);
    if (m_ownerTlw)
    {
        m_ownerTlw->Bind(wxEVT_ACTIVATE, &LIXTEEN_CANVAS_LINK_BAR::onOwnerActivate, this);
        m_ownerTlw->Bind(wxEVT_ICONIZE, &LIXTEEN_CANVAS_LINK_BAR::onOwnerIconize, this);
    }
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        HandleDpiChanged();
    });
    LixteenRegisterFloatingOverlayDismisser(this, [](void* aCtx)
    {
        if (auto* self = static_cast<LIXTEEN_CANVAS_LINK_BAR*>(aCtx))
        {
            if (!self->IsBeingDeleted())
            {
                self->hideTooltipPopup();
            }
        }
    });
}

void LIXTEEN_CANVAS_LINK_BAR::unbindOwnerEvents()
{
    if (m_ownerTlw)
    {
        m_ownerTlw->Unbind(wxEVT_ACTIVATE, &LIXTEEN_CANVAS_LINK_BAR::onOwnerActivate, this);
        m_ownerTlw->Unbind(wxEVT_ICONIZE, &LIXTEEN_CANVAS_LINK_BAR::onOwnerIconize, this);
        m_ownerTlw = nullptr;
    }
}

void LIXTEEN_CANVAS_LINK_BAR::onOwnerActivate(wxActivateEvent& aEvent)
{
    if (!aEvent.GetActive())
    {
        // Immediately hide floating tooltip when switching to 3D Viewer, dialogs, or other apps
        // so it can never remain stranded above an overlapping window.
        hideTooltipPopup();
        if (m_hovered != ActionId::None)
        {
            m_hovered = ActionId::None;
            SetCursor(wxCursor(wxCURSOR_ARROW));
            Refresh(false);
        }
    }
    aEvent.Skip();
}

void LIXTEEN_CANVAS_LINK_BAR::onOwnerIconize(wxIconizeEvent& aEvent)
{
    if (aEvent.IsIconized())
    {
        hideTooltipPopup();
    }
    aEvent.Skip();
}

void LIXTEEN_CANVAS_LINK_BAR::DetachHost()
{
    unbindOwnerEvents();
    m_holdTimer.Stop();
    m_syncTimer.Stop();
    m_tipTimer.Stop();
    m_tipWatchTimer.Stop();
    hideTooltipPopup();
    if (m_tipPopup)
    {
        m_tipPopup->Destroy();
        m_tipPopup = nullptr;
    }
    m_host = nullptr;
}

void LIXTEEN_CANVAS_LINK_BAR::HandleDpiChanged()
{
    SetMinSize(wxSize(-1, FromDIP(PreferredHeightDip())));
    m_paintCacheValid  = false;
    m_paintCacheDpi100 = 0;
    InvalidateBestSize();
    Refresh(false);
}

LIXTEEN_CANVAS_LINK_BAR::~LIXTEEN_CANVAS_LINK_BAR()
{
    LixteenUnregisterFloatingOverlayDismisser(this);
    unbindOwnerEvents();
    m_holdTimer.Stop();
    m_syncTimer.Stop();
    m_tipTimer.Stop();
    m_tipWatchTimer.Stop();
    hideTooltipPopup();
    if (m_tipPopup)
    {
        m_tipPopup->Destroy();
        m_tipPopup = nullptr;
    }
    Unbind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onHoldTimer, this, m_holdTimer.GetId());
    Unbind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onSyncTimer, this, m_syncTimer.GetId());
    Unbind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onTipTimer, this, m_tipTimer.GetId());
    Unbind(wxEVT_TIMER, &LIXTEEN_CANVAS_LINK_BAR::onTipWatchTimer, this, m_tipWatchTimer.GetId());
    Unbind(wxEVT_PAINT, &LIXTEEN_CANVAS_LINK_BAR::onPaint, this);
    Unbind(wxEVT_MOTION, &LIXTEEN_CANVAS_LINK_BAR::onMouseMove, this);
    Unbind(wxEVT_LEAVE_WINDOW, &LIXTEEN_CANVAS_LINK_BAR::onMouseLeave, this);
    Unbind(wxEVT_LEFT_DOWN, &LIXTEEN_CANVAS_LINK_BAR::onLeftDown, this);
    Unbind(wxEVT_LEFT_UP, &LIXTEEN_CANVAS_LINK_BAR::onLeftUp, this);
    Unbind(wxEVT_RIGHT_UP, &LIXTEEN_CANVAS_LINK_BAR::onRightUp, this);
    Unbind(wxEVT_SIZE, &LIXTEEN_CANVAS_LINK_BAR::onSize, this);
    Unbind(wxEVT_SHOW, &LIXTEEN_CANVAS_LINK_BAR::onShow, this);
}

void LIXTEEN_CANVAS_LINK_BAR::ApplyTheme(bool aDark)
{
    m_dark            = aDark;
    m_paintCacheValid = false;
    Refresh(false);
}

void LIXTEEN_CANVAS_LINK_BAR::SetContext(const CanvasLinkContext& aContext)
{
    if (m_hasContext && m_ctx == aContext)
    {
        return;
    }
    m_ctx             = aContext;
    m_hasContext      = true;
    m_paintCacheValid = false;
    Refresh(false);
}

void LIXTEEN_CANVAS_LINK_BAR::onSyncTimer(wxTimerEvent&)
{
    if (m_tipPopupVisible || (m_tipPopup && m_tipPopup->IsCardVisible()))
    {
        if (!isPointerEligibleForTooltip())
        {
            hideTooltipPopup();
            if (m_hovered != ActionId::None)
            {
                m_hovered = ActionId::None;
                SetCursor(wxCursor(wxCURSOR_ARROW));
                Refresh(false);
            }
        }
    }
    if (IsBeingDeleted() || !m_host || !IsShownOnScreen())
    {
        return;
    }
    if (wxTheApp && !wxTheApp->IsActive())
    {
        return;
    }
    if (auto* tlw = dynamic_cast<wxTopLevelWindow*>(wxGetTopLevelParent(this)))
    {
        if (tlw->IsIconized())
            return;
    }
    syncLiveToolState(false);
}

void LIXTEEN_CANVAS_LINK_BAR::syncLiveToolState(bool aForceRepaint)
{
    if (IsBeingDeleted() || !m_host)
    {
        return;
    }
    const bool    isPcb = (m_ctx.editor == "pcb");
    const FRAME_T ft    = isPcb ? FRAME_PCB_EDITOR : FRAME_SCH;
    nlohmann::json st;
    if (!m_host->QueryEditorToolbarStateJson(ft, st))
    {
        return;
    }

    ToolbarLiveState next;
    next.current_tool     = st.value("current_tool", std::string());
    next.routing_active   = st.value("routing_active", false);
    next.diff_pair_route  = st.value("diff_pair_route", false);
    next.tuning_active    = st.value("tuning_active", false);
    next.measure_active   = st.value("measure_active", false);
    next.text_active      = st.value("text_active", false);
    next.high_contrast    = st.value("high_contrast", false);
    next.full_crosshair   = st.value("full_crosshair", false);
    next.ratsnest_visible = st.value("ratsnest_visible", false);
    next.board_flipped    = st.value("board_flipped", false);
    next.viewer_3d_open   = st.value("viewer_3d_open", false);
    next.net_highlighted  = st.value("net_highlighted", false);
    next.page_protect     = st.value("page_protect", m_ctx.page_protect);

    if (next != m_liveState || aForceRepaint)
    {
        m_liveState       = std::move(next);
        m_paintCacheValid = false;
        Refresh(false);
    }
}

bool LIXTEEN_CANVAS_LINK_BAR::isActionToggle(ActionId aId) const
{
    switch (aId)
    {
        case ActionId::SchFilter:
        case ActionId::SchCrosshair:
        case ActionId::PcbHighContrast:
        case ActionId::PcbCrosshair:
        case ActionId::PcbRatsnest:
        case ActionId::PcbFlipBoard:
        case ActionId::PcbView3D:
            return true;
        default:
            return false;
    }
}

bool LIXTEEN_CANVAS_LINK_BAR::isActionExclusiveTool(ActionId aId) const
{
    switch (aId)
    {
        case ActionId::SchMove:
        case ActionId::SchSelectMode:
        case ActionId::SchPlaceSymbol:
        case ActionId::SchDrawWire:
        case ActionId::SchNetLabel:
        case ActionId::SchPowerPort:
        case ActionId::SchBus:
        case ActionId::SchSheet:
        case ActionId::SchPort:
        case ActionId::SchDirective:
        case ActionId::SchPlaceText:
        case ActionId::SchGraphic:
        case ActionId::SchHighlightNet:
        case ActionId::PcbPlaceFootprint:
        case ActionId::PcbRouteTrack:
        case ActionId::PcbTuneMeander:
        case ActionId::PcbVia:
        case ActionId::PcbZoneFill:
        case ActionId::PcbEdgeMenu:
        case ActionId::PcbPlaceText:
        case ActionId::PcbPlaceDimension:
        case ActionId::PcbMeasureRuler:
        case ActionId::PcbHighlightNet:
            return true;
        default:
            return false;
    }
}

bool LIXTEEN_CANVAS_LINK_BAR::isActionLit(ActionId aId) const
{
    const std::string& cur = m_liveState.current_tool;
    const bool         isIdleSelect = cur.empty() || cur == "common.Interactive.select" ||
                                      StrContains(cur, "InteractiveSelection");

    switch (aId)
    {
        // Schematic toggles & exclusive tools
        case ActionId::SchFilter:
            return m_host && m_host->IsActiveSelectionFilterShown();
        case ActionId::SchMove:
            return StrContains(cur, "InteractiveMove.drag") || StrContains(cur, "InteractiveMove.move");
        case ActionId::SchSelectMode:
            return isIdleSelect && !m_liveState.measure_active;
        case ActionId::SchPlaceSymbol:
            return StrContains(cur, "placeSymbol") && !StrContains(cur, "placePower");
        case ActionId::SchDrawWire:
            return StrContains(cur, "drawWires");
        case ActionId::SchNetLabel:
            return cur == "eeschema.InteractiveDrawing.placeLabel";
        case ActionId::SchPowerPort:
            return StrContains(cur, "placePower");
        case ActionId::SchBus:
            return StrContains(cur, "drawBuses") || StrContains(cur, "placeBusWireEntry") ||
                   StrContains(cur, "unfoldFromBus");
        case ActionId::SchSheet:
            return StrContains(cur, "drawSheet") || StrContains(cur, "placeSheetPin");
        case ActionId::SchPort:
            return StrContains(cur, "placeHierarchicalLabel") || StrContains(cur, "placeGlobalLabel") ||
                   StrContains(cur, "placeJunction");
        case ActionId::SchDirective:
            return StrContains(cur, "placeNoConnect") || StrContains(cur, "placeDiffPairDirective") ||
                   StrContains(cur, "placeClassLabel") ||
                   (m_ctx.editor != "pcb" && StrContains(cur, "drawRuleArea"));
        case ActionId::SchPlaceText:
            return StrContains(cur, "placeSchematicText") || StrContains(cur, "drawTextBox") ||
                   StrContains(cur, "drawTable");
        case ActionId::SchGraphic:
            return StrContains(cur, "drawArc") || StrContains(cur, "drawCircle") ||
                   StrContains(cur, "drawLines") || StrContains(cur, "drawRectangle") ||
                   StrContains(cur, "drawBezier") || StrContains(cur, "placeImage");
        case ActionId::SchHighlightNet:
            return StrContains(cur, "highlightNetTool");
        case ActionId::SchCrosshair:
            return m_liveState.full_crosshair;

        // PCB exclusive tools & view toggles
        case ActionId::PcbPlaceFootprint:
            return StrContains(cur, "placeFootprint");
        case ActionId::PcbRouteTrack:
            return m_liveState.routing_active || StrContains(cur, "InteractiveRouter");
        case ActionId::PcbTuneMeander:
            return m_liveState.tuning_active || StrContains(cur, "LengthTuner");
        case ActionId::PcbVia:
            return cur == "pcbnew.InteractiveDrawing.via";
        case ActionId::PcbZoneFill:
            return cur == "pcbnew.InteractiveDrawing.zone" ||
                   cur == "pcbnew.InteractiveDrawing.ruleArea";
        case ActionId::PcbEdgeMenu:
            return StrContains(cur, "boardOutline") || StrContains(cur, "boardCutout") ||
                   cur == "pcbnew.InteractiveDrawing.line" ||
                   cur == "pcbnew.InteractiveDrawing.arc" ||
                   cur == "pcbnew.InteractiveDrawing.rectangle" ||
                   cur == "pcbnew.InteractiveDrawing.circle" ||
                   cur == "pcbnew.InteractiveDrawing.graphicPolygon";
        case ActionId::PcbPlaceText:
            return m_liveState.text_active || StrContains(cur, "InteractiveDrawing.text");
        case ActionId::PcbPlaceDimension:
            return StrContains(cur, "Dimension") || cur == "pcbnew.InteractiveDrawing.leader";
        case ActionId::PcbMeasureRuler:
            return m_liveState.measure_active || StrContains(cur, "measureTool");
        case ActionId::PcbHighlightNet:
            return StrContains(cur, "highlightNetTool");
        case ActionId::PcbHighContrast:
            return m_liveState.high_contrast;
        case ActionId::PcbCrosshair:
            return m_liveState.full_crosshair;
        case ActionId::PcbRatsnest:
            return m_liveState.ratsnest_visible;
        case ActionId::PcbFlipBoard:
            return m_liveState.board_flipped;
        case ActionId::PcbView3D:
            return m_liveState.viewer_3d_open;

        default:
            return false;
    }
}

wxString LIXTEEN_CANVAS_LINK_BAR::activeToolStatusLabel() const
{
    const std::string& cur = m_liveState.current_tool;
    if (m_ctx.editor == "pcb")
    {
        if (m_liveState.routing_active || StrContains(cur, "InteractiveRouter"))
            return wxString::FromUTF8(m_liveState.diff_pair_route ? "差分对布线" : "交互布线");
        if (m_liveState.tuning_active || StrContains(cur, "LengthTuner"))
            return wxString::FromUTF8("蛇形等长");
        if (m_liveState.measure_active || StrContains(cur, "measureTool"))
            return wxString::FromUTF8("动态测量尺");
        if (m_liveState.text_active || StrContains(cur, "InteractiveDrawing.text"))
            return wxString::FromUTF8("放置文本");
        if (StrContains(cur, "Dimension") || cur == "pcbnew.InteractiveDrawing.leader")
            return wxString::FromUTF8("线性尺寸");
        if (cur == "pcbnew.InteractiveDrawing.via")
            return wxString::FromUTF8("放置过孔");
        if (StrContains(cur, "placeFootprint"))
            return wxString::FromUTF8("放置封装");
        if (cur == "pcbnew.InteractiveDrawing.zone")
            return wxString::FromUTF8("绘制覆铜");
        if (cur == "pcbnew.InteractiveDrawing.ruleArea")
            return wxString::FromUTF8("禁布区");
        if (StrContains(cur, "boardOutline") || StrContains(cur, "boardCutout") ||
            cur == "pcbnew.InteractiveDrawing.line" || cur == "pcbnew.InteractiveDrawing.arc" ||
            cur == "pcbnew.InteractiveDrawing.rectangle" || cur == "pcbnew.InteractiveDrawing.circle" ||
            cur == "pcbnew.InteractiveDrawing.graphicPolygon")
            return wxString::FromUTF8("板框/图形");
        if (StrContains(cur, "highlightNetTool"))
            return wxString::FromUTF8("高亮网络");
        return wxEmptyString;
    }

    if (StrContains(cur, "drawWires"))
        return wxString::FromUTF8("绘制连线");
    if (cur == "eeschema.InteractiveDrawing.placeLabel")
        return wxString::FromUTF8("网络标签");
    if (StrContains(cur, "placePower"))
        return wxString::FromUTF8("放置电源");
    if (StrContains(cur, "placeSymbol"))
        return wxString::FromUTF8("放置器件");
    if (StrContains(cur, "drawBuses") || StrContains(cur, "placeBusWireEntry"))
        return wxString::FromUTF8("绘制总线");
    if (StrContains(cur, "placeDiffPairDirective"))
        return wxString::FromUTF8("差分对标号");
    if (StrContains(cur, "placeNoConnect"))
        return wxString::FromUTF8("未连接 NC");
    if (StrContains(cur, "drawSheet") || StrContains(cur, "placeSheetPin"))
        return wxString::FromUTF8("层次子图");
    if (StrContains(cur, "placeHierarchicalLabel") || StrContains(cur, "placeGlobalLabel") ||
        StrContains(cur, "placeJunction"))
        return wxString::FromUTF8("端口/结点");
    if (StrContains(cur, "placeSchematicText") || StrContains(cur, "drawTextBox") ||
        StrContains(cur, "drawTable"))
        return wxString::FromUTF8("放置文本");
    if (StrContains(cur, "drawArc") || StrContains(cur, "drawCircle") ||
        StrContains(cur, "drawLines") || StrContains(cur, "drawRectangle") ||
        StrContains(cur, "drawBezier") || StrContains(cur, "placeImage"))
        return wxString::FromUTF8("绘制图形");
    if (StrContains(cur, "InteractiveMove.drag"))
        return wxString::FromUTF8("拖动连线");
    if (StrContains(cur, "InteractiveMove.move"))
        return wxString::FromUTF8("移动对象");
    if (StrContains(cur, "highlightNetTool"))
        return wxString::FromUTF8("高亮网络");
    if (m_liveState.measure_active || StrContains(cur, "measureTool"))
        return wxString::FromUTF8("2D 测量");
    return wxEmptyString;
}

void LIXTEEN_CANVAS_LINK_BAR::onShow(wxShowEvent& aEvent)
{
    if (!aEvent.IsShown())
    {
        hideTooltipPopup();
        m_hovered = ActionId::None;
        m_pressed = ActionId::None;
    }
    aEvent.Skip();
}

bool LIXTEEN_CANVAS_LINK_BAR::isPointerEligibleForTooltip() const
{
    if (IsBeingDeleted() || !IsShownOnScreen())
    {
        return false;
    }
    if (wxTheApp && !wxTheApp->IsActive())
    {
        return false;
    }
    if (GetActiveLixteenPopupWindow() != nullptr)
    {
        return false;
    }
    wxWindow* tlw = wxGetTopLevelParent(const_cast<LIXTEEN_CANVAS_LINK_BAR*>(this));
    if (auto* topWin = dynamic_cast<wxTopLevelWindow*>(tlw))
    {
        if (topWin->IsIconized())
        {
            return false;
        }
    }
#ifdef __WXMSW__
    HWND fg = ::GetForegroundWindow();
    HWND ownerHwnd = tlw ? static_cast<HWND>(tlw->GetHWND()) : nullptr;
    if (!fg || !ownerHwnd)
    {
        return false;
    }
    // Hide immediately when 3D Viewer, a modal dialog, or another window becomes foreground
    if (fg != ownerHwnd && !::IsChild(ownerHwnd, fg))
    {
        return false;
    }
#endif
    const wxPoint scrPt = wxGetMousePosition();
    if (!GetScreenRect().Contains(scrPt))
    {
        return false;
    }
#ifdef __WXMSW__
    // Verify the toolbar is actually exposed (not occluded by 3D Viewer, floating pane, or menu)
    // at the pointer coordinate; otherwise dismiss the tooltip immediately.
    HWND myHwnd  = static_cast<HWND>(GetHWND());
    POINT ptWin  = { scrPt.x, scrPt.y };
    HWND hitHwnd = ::WindowFromPoint(ptWin);
    if (!myHwnd || !hitHwnd || (hitHwnd != myHwnd && !::IsChild(myHwnd, hitHwnd)))
    {
        return false;
    }
#endif
    const wxPoint clientPt = ScreenToClient(scrPt);
    return hitTest(clientPt) != ActionId::None;
}

void LIXTEEN_CANVAS_LINK_BAR::hideTooltipPopup()
{
    m_tipTimer.Stop();
    m_tipWatchTimer.Stop();
    m_tipPendingAction = ActionId::None;
    m_tipPopupVisible  = false;
    if (m_tipPopup)
    {
        m_tipPopup->HideCard();
    }
}

void LIXTEEN_CANVAS_LINK_BAR::showTooltipForZone(const HitZone& aZone)
{
    if (aZone.tooltip.IsEmpty() || !isPointerEligibleForTooltip())
    {
        hideTooltipPopup();
        return;
    }
    if (!m_tipPopup)
    {
        m_tipPopup = new LixteenToolbarTooltipPopup(wxGetTopLevelParent(this));
    }

    wxString title    = aZone.title;
    wxString shortcut = aZone.shortcut;
    wxString desc     = aZone.tooltip;
    if (title.IsEmpty())
    {
        ParseTooltipTitleAndShortcut(aZone.tooltip, wxEmptyString, title, shortcut, desc);
    }

    wxString stateTxt;
    int      stateKind = 0;
    if (aZone.isTool)
    {
        stateKind = aZone.isActive ? 1 : 3;
        stateTxt  = wxString::FromUTF8(aZone.isActive ? "● 当前选中 · Esc 退出" : "点击激活");
    }
    else if (aZone.isToggle)
    {
        stateKind = aZone.isActive ? 2 : 3;
        stateTxt  = wxString::FromUTF8(aZone.isActive ? "● 已开启" : "○ 未开启");
    }

    const wxRect anchor = aZone.anchorRect.IsEmpty() ? aZone.rect : aZone.anchorRect;
    const wxPoint screenBotCenter = ClientToScreen(wxPoint(anchor.x + anchor.width / 2, anchor.GetBottom() + 1));
    const wxPoint screenTop       = ClientToScreen(wxPoint(anchor.x, anchor.y));
    m_tipPopup->ShowCard(screenBotCenter, screenTop.y, title, shortcut, stateTxt, stateKind, desc, m_dark);
    m_tipPopupVisible = true;
    if (!m_tipWatchTimer.IsRunning())
    {
        m_tipWatchTimer.Start(100, wxTIMER_CONTINUOUS);
    }
}

void LIXTEEN_CANVAS_LINK_BAR::onTipTimer(wxTimerEvent&)
{
    if (m_hovered == ActionId::None || m_hovered != m_tipPendingAction || !isPointerEligibleForTooltip())
    {
        hideTooltipPopup();
        return;
    }
    for (const HitZone& z : m_hitZones)
    {
        if (z.id == m_hovered)
        {
            showTooltipForZone(z);
            return;
        }
    }
}

void LIXTEEN_CANVAS_LINK_BAR::onTipWatchTimer(wxTimerEvent&)
{
    if (!isPointerEligibleForTooltip())
    {
        hideTooltipPopup();
        if (m_hovered != ActionId::None)
        {
            m_hovered = ActionId::None;
            SetCursor(wxCursor(wxCURSOR_ARROW));
            Refresh(false);
        }
    }
}

int LIXTEEN_CANVAS_LINK_BAR::ToolButtonCount() const
{
    if (m_ctx.editor == "pcb")
    {
        return 17;
    }
    return 21;
}

bool LIXTEEN_CANVAS_LINK_BAR::HasQuickPartsShown() const
{
    return (m_ctx.editor != "pcb") && m_ctx.show_quick_parts_bar;
}

std::string LIXTEEN_CANVAS_LINK_BAR::GetActiveQuickPassivePackage() const
{
    static constexpr const char* kPkgs[3] = {"0402", "0603", "0805"};
    return kPkgs[std::clamp(m_quickPassivePkgIdx, 0, 2)];
}

void LIXTEEN_CANVAS_LINK_BAR::SetActiveQuickPassivePackage(const std::string& aPackageCode)
{
    int nextIdx = m_quickPassivePkgIdx;
    if (aPackageCode == "0402")
        nextIdx = 0;
    else if (aPackageCode == "0603")
        nextIdx = 1;
    else if (aPackageCode == "0805")
        nextIdx = 2;

    if (nextIdx != m_quickPassivePkgIdx)
    {
        m_quickPassivePkgIdx = nextIdx;
        m_paintCacheValid    = false;
        Refresh(false);
    }
}

void LIXTEEN_CANVAS_LINK_BAR::placeQuickPassiveByKind(const std::string& aKind)
{
    if (!m_host)
        return;

    const std::string pkg = GetActiveQuickPassivePackage();
    std::string       symId = "R";
    std::string       val   = "10k";
    std::string       fp    = "R_" + pkg;
    std::string       fallbackPreset = "R";

    if (aKind == "R" || aKind == "R_0402")
    {
        symId = "R";
        val   = (pkg == "0402") ? "4.7k" : "10k";
        fp    = "R_" + pkg;
        fallbackPreset = (pkg == "0402") ? "R_0402" : "R";
    }
    else if (aKind == "C" || aKind == "C_BULK")
    {
        symId = "C";
        val   = (aKind == "C_BULK") ? "10uF" : "100nF";
        fp    = "C_" + pkg;
        fallbackPreset = (pkg == "0805" || aKind == "C_BULK") ? "C_BULK" : "C";
    }
    else if (aKind == "L")
    {
        symId = "L";
        val   = "10uH";
        fp    = "L_" + pkg;
        fallbackPreset = "L";
    }
    else if (aKind == "FB")
    {
        symId = "FB";
        val   = "600R@100M";
        fp    = "L_" + pkg;
        fallbackPreset = "FB";
    }
    else if (aKind == "LED")
    {
        symId = "LED";
        val   = "LED";
        fp    = "LED_" + pkg;
        fallbackPreset = "LED";
    }
    else
    {
        m_host->TriggerQuickPlaceSchematicPart(aKind, false);
        return;
    }

    if (const auto* dbPart = m_host->GetPartsDatabase().MatchBestPart(symId, val, fp))
    {
        if (m_host->PlaceDatabasePartInSchematic(dbPart->part_id, false))
            return;
    }
    if (m_host->PlaceGlobalSymbolInSchematic(symId, fp, val))
        return;
    m_host->TriggerQuickPlaceSchematicPart(fallbackPreset, false);
}

void LIXTEEN_CANVAS_LINK_BAR::showQuickPassivePkgPopup(const wxRect& aRect)
{
    if (!m_host)
        return;

    std::vector<LixteenMenuEntry> items;
    auto addPkgOption = [&](int aIdx, const char* aCode, const char* aDesc)
    {
        const bool isSel = (m_quickPassivePkgIdx == aIdx);
        items.push_back({LixteenMenuEntry::Kind::Action,
                         wxString::FromUTF8(std::string(aCode) + "  ·  " + aDesc),
                         isSel ? wxString::FromUTF8("当前默认") : wxString(),
                         MacIconId::QuickPassive,
                         isSel ? MacSemanticTint::Blue : MacSemanticTint::None,
                         true, isSel, false, true,
                         [this, code = std::string(aCode)]() {
                             SetActiveQuickPassivePackage(code);
                         }});
    };
    addPkgOption(0, "0402", "高密度紧凑贴片阻容感");
    addPkgOption(1, "0603", "通用标准贴片阻容感");
    addPkgOption(2, "0805", "功率 / 手焊友好贴片阻容感");

    const std::string curPkg = GetActiveQuickPassivePackage();
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("快捷放置 电阻 R · 10k (" + curPkg + ")"), wxEmptyString,
                     MacIconId::QuickPassive, MacSemanticTint::Blue, false, false, false, true,
                     [this]() { placeQuickPassiveByKind("R"); }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("快捷放置 去耦电容 C · 100nF (" + curPkg + ")"), wxEmptyString,
                     MacIconId::QuickPassive, MacSemanticTint::Teal, false, false, false, true,
                     [this]() { placeQuickPassiveByKind("C"); }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("快捷放置 电感 L · 10uH (" + curPkg + ")"), wxEmptyString,
                     MacIconId::QuickPassive, MacSemanticTint::Amber, false, false, false, true,
                     [this]() { placeQuickPassiveByKind("L"); }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("快捷放置 磁珠 FB · 600R (" + curPkg + ")"), wxEmptyString,
                     MacIconId::QuickPassive, MacSemanticTint::Violet, false, false, false, true,
                     [this]() { placeQuickPassiveByKind("FB"); }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("快捷放置 指示灯 LED (" + curPkg + ")"), wxEmptyString,
                     MacIconId::QuickPassive, MacSemanticTint::Green, false, false, false, true,
                     [this]() { placeQuickPassiveByKind("LED"); }});

    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::onSize(wxSizeEvent& aEvent)
{
    if (GetClientSize() != m_paintCacheSize)
    {
        m_paintCacheValid = false;
        Refresh(false);
    }
    aEvent.Skip();
}

LIXTEEN_CANVAS_LINK_BAR::ActionId LIXTEEN_CANVAS_LINK_BAR::hitTest(
    const wxPoint& aPos, wxRect* aOutRect, wxString* aOutTip, const HitZone** aOutZone) const
{
    for (const HitZone& z : m_hitZones)
    {
        if (z.rect.Contains(aPos))
        {
            if (aOutRect)
            {
                *aOutRect = z.anchorRect.IsEmpty() ? z.rect : z.anchorRect;
            }
            if (aOutTip)
            {
                *aOutTip = z.tooltip;
            }
            if (aOutZone)
            {
                *aOutZone = &z;
            }
            return z.id;
        }
    }
    if (aOutZone)
    {
        *aOutZone = nullptr;
    }
    return ActionId::None;
}

void LIXTEEN_CANVAS_LINK_BAR::onMouseMove(wxMouseEvent& aEvent)
{
    wxString       tip;
    const HitZone* hitZone = nullptr;
    const ActionId hit     = hitTest(aEvent.GetPosition(), nullptr, &tip, &hitZone);
    if (hit != m_hovered)
    {
        m_hovered = hit;
        SetCursor(hit == ActionId::None ? wxCursor(wxCURSOR_ARROW) : wxCursor(wxCURSOR_HAND));
        UnsetToolTip();
        if (hit != ActionId::None && hitZone != nullptr && m_pressed == ActionId::None
            && isPointerEligibleForTooltip())
        {
            m_tipPendingAction = hit;
            if (m_tipPopupVisible)
            {
                // Zero-lag slide across sibling toolbar buttons while tooltip card is already visible
                showTooltipForZone(*hitZone);
            }
            else
            {
                m_tipTimer.StartOnce(240);
            }
        }
        else
        {
            hideTooltipPopup();
        }
        Refresh(false);
    }
    aEvent.Skip();
}

void LIXTEEN_CANVAS_LINK_BAR::onMouseLeave(wxMouseEvent& aEvent)
{
    m_holdTimer.Stop();
    hideTooltipPopup();
    if (m_hovered != ActionId::None || m_pressed != ActionId::None)
    {
        m_hovered = ActionId::None;
        m_pressed = ActionId::None;
        SetCursor(wxCursor(wxCURSOR_ARROW));
        Refresh(false);
    }
    aEvent.Skip();
}

void LIXTEEN_CANVAS_LINK_BAR::onLeftDown(wxMouseEvent& aEvent)
{
    hideTooltipPopup();
    wxRect         anchorRect;
    const ActionId hit = hitTest(aEvent.GetPosition(), &anchorRect);
    if (hit != ActionId::None)
    {
        m_pressed = hit;
        m_holdAction = hit;
        m_holdAnchorRect = anchorRect;
        m_holdTimer.StartOnce(260);
        Refresh(false);
        return;
    }
    aEvent.Skip();
}

void LIXTEEN_CANVAS_LINK_BAR::onLeftUp(wxMouseEvent& aEvent)
{
    m_holdTimer.Stop();
    hideTooltipPopup();
    const ActionId wasPressed = m_pressed;
    m_pressed                 = ActionId::None;
    wxRect         rect;
    const ActionId hit = hitTest(aEvent.GetPosition(), &rect);
    Refresh(false);

    if (hit != ActionId::None && hit == wasPressed)
    {
        invokeAction(hit, rect);
        return;
    }
    aEvent.Skip();
}

void LIXTEEN_CANVAS_LINK_BAR::onHoldTimer(wxTimerEvent&)
{
    auto isHoldMenu = [](ActionId aAction) -> bool
    {
        switch (aAction)
        {
        case ActionId::QuickPassivePkg:
        case ActionId::QuickPassivePkgMenu:
        case ActionId::SchMove:
        case ActionId::SchMoveMenu:
        case ActionId::SchSelectMode:
        case ActionId::SchSelectModeMenu:
        case ActionId::SchAlignMenu:
        case ActionId::SchPlaceSymbol:
        case ActionId::SchPlaceSymbolMenu:
        case ActionId::SchDrawWire:
        case ActionId::SchDrawWireMenu:
        case ActionId::SchNetLabel:
        case ActionId::SchNetLabelMenu:
        case ActionId::SchPowerPort:
        case ActionId::SchPowerPortMenu:
        case ActionId::SchBus:
        case ActionId::SchBusMenu:
        case ActionId::SchSheet:
        case ActionId::SchSheetMenu:
        case ActionId::SchPort:
        case ActionId::SchPortMenu:
        case ActionId::SchDirective:
        case ActionId::SchDirectiveMenu:
        case ActionId::SchPlaceText:
        case ActionId::SchPlaceTextMenu:
        case ActionId::SchGraphic:
        case ActionId::SchGraphicMenu:
        case ActionId::SchAnnotate:
        case ActionId::SchAnnotateMenu:
        case ActionId::SchUpdateSym:
        case ActionId::SchUpdateSymMenu:
        case ActionId::SchFind:
        case ActionId::SchFindMenu:
        case ActionId::SchCrosshair:
        case ActionId::SchCrosshairMenu:
            return true;
        default:
            return false;
        }
    };

    if (m_pressed != ActionId::None && m_pressed == m_holdAction && isHoldMenu(m_holdAction))
    {
        const ActionId act = m_holdAction;
        const wxRect   rc  = m_holdAnchorRect;
        m_pressed = ActionId::None;
        m_holdAction = ActionId::None;
        Refresh(false);
        openMenuForAction(act, rc);
    }
}

bool LIXTEEN_CANVAS_LINK_BAR::openMenuForAction(ActionId aAction, const wxRect& aAnchorRect)
{
    hideTooltipPopup();
    switch (aAction)
    {
    case ActionId::QuickPassivePkg:
    case ActionId::QuickPassivePkgMenu:
        showQuickPassivePkgPopup(aAnchorRect);
        return true;
    case ActionId::SchMove:
    case ActionId::SchMoveMenu:
        showSchMovePopup(aAnchorRect);
        return true;
    case ActionId::SchSelectMode:
    case ActionId::SchSelectModeMenu:
        showSchSelectPopup(aAnchorRect);
        return true;
    case ActionId::SchAlignMenu:
        showSchAlignPopup(aAnchorRect);
        return true;
    case ActionId::SchPlaceSymbol:
    case ActionId::SchPlaceSymbolMenu:
        showSchSymbolPopup(aAnchorRect);
        return true;
    case ActionId::SchDrawWire:
    case ActionId::SchDrawWireMenu:
        showSchWirePopup(aAnchorRect);
        return true;
    case ActionId::SchNetLabel:
    case ActionId::SchNetLabelMenu:
        showSchLabelPopup(aAnchorRect);
        return true;
    case ActionId::SchPowerPort:
    case ActionId::SchPowerPortMenu:
        showSchPowerPopup(aAnchorRect);
        return true;
    case ActionId::SchBus:
    case ActionId::SchBusMenu:
        showSchBusPopup(aAnchorRect);
        return true;
    case ActionId::SchSheet:
    case ActionId::SchSheetMenu:
        showSchSheetPopup(aAnchorRect);
        return true;
    case ActionId::SchPort:
    case ActionId::SchPortMenu:
        showSchPortPopup(aAnchorRect);
        return true;
    case ActionId::SchDirective:
    case ActionId::SchDirectiveMenu:
        showSchDirectivePopup(aAnchorRect);
        return true;
    case ActionId::SchPlaceText:
    case ActionId::SchPlaceTextMenu:
        showSchTextPopup(aAnchorRect);
        return true;
    case ActionId::SchGraphic:
    case ActionId::SchGraphicMenu:
        showSchGraphicPopup(aAnchorRect);
        return true;
    case ActionId::SchAnnotate:
    case ActionId::SchAnnotateMenu:
        showSchAnnotatePopup(aAnchorRect);
        return true;
    case ActionId::SchUpdateSym:
    case ActionId::SchUpdateSymMenu:
        showSchUpdateSymPopup(aAnchorRect);
        return true;
    case ActionId::SchFind:
    case ActionId::SchFindMenu:
        showSchFindPopup(aAnchorRect);
        return true;
    case ActionId::SchCrosshair:
    case ActionId::SchCrosshairMenu:
        showCrosshairPopup(true, aAnchorRect);
        return true;
    default:
        return false;
    }
}

void LIXTEEN_CANVAS_LINK_BAR::onRightUp(wxMouseEvent& aEvent)
{
    m_holdTimer.Stop();
    hideTooltipPopup();
    wxRect         rect;
    const ActionId hit = hitTest(aEvent.GetPosition(), &rect);
    if (hit != ActionId::None && openMenuForAction(hit, rect))
    {
        return;
    }
    aEvent.Skip();
}

void LIXTEEN_CANVAS_LINK_BAR::showQuickCategoryPopup(const std::string& aCategoryId, const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;

    MacSemanticTint tint = MacSemanticTint::Blue;
    MacIconId       catIc = MacIconId::QuickPassive;
    if (aCategoryId == "mos")
    {
        tint  = MacSemanticTint::Violet;
        catIc = MacIconId::MosTransistor;
    }
    else if (aCategoryId == "ic")
    {
        tint  = MacSemanticTint::Teal;
        catIc = MacIconId::ChipIc;
    }
    else if (aCategoryId == "power")
    {
        tint  = MacSemanticTint::Copper;
        catIc = MacIconId::PowerPort;
    }
    else if (aCategoryId == "connector")
    {
        tint  = MacSemanticTint::Green;
        catIc = MacIconId::QuickConnector;
    }

    if (aCategoryId == "basic")
    {
        for (const char* pkgCode : {"0402", "0603", "0805"})
        {
            const bool isCur = (GetActiveQuickPassivePackage() == pkgCode);
            items.push_back({LixteenMenuEntry::Kind::Action,
                             wxString::FromUTF8(std::string("快捷阻容封装规格：") + pkgCode),
                             isCur ? wxString::FromUTF8("当前") : wxString(),
                             MacIconId::QuickPassive,
                             isCur ? MacSemanticTint::Blue : MacSemanticTint::None,
                             true, isCur, false, true,
                             [this, code = std::string(pkgCode)]() {
                                 SetActiveQuickPassivePackage(code);
                             }});
        }
        items.push_back({LixteenMenuEntry::Kind::Separator});
    }

    const std::string activePkg = GetActiveQuickPassivePackage();
    for (const auto& preset : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartPresets())
    {
        if (preset.category != aCategoryId)
        {
            continue;
        }
        if (aCategoryId == "basic" && preset.id == "R_0402")
        {
            continue;  // Unified into dynamic active package size (0402 / 0603 / 0805)
        }
        const bool isSizeAwarePassive =
            (preset.id == "R" || preset.id == "C" || preset.id == "C_BULK" ||
             preset.id == "L" || preset.id == "FB" || preset.id == "LED");
        std::string dispLabel = preset.menu_label.empty() ? preset.label : preset.menu_label;
        if (isSizeAwarePassive)
        {
            const std::size_t lp = dispLabel.rfind('(');
            if (lp != std::string::npos)
                dispLabel = dispLabel.substr(0, lp) + "(" + activePkg + ")";
        }
        LixteenMenuEntry entry;
        entry.kind  = LixteenMenuEntry::Kind::Action;
        entry.label = wxString::FromUTF8(dispLabel);
        entry.icon  = (preset.id == "GND" || preset.id == "AGND") ? MacIconId::QuickGround : catIc;
        entry.tint  = tint;
        const std::string pid = preset.id;
        if (isSizeAwarePassive)
            entry.action = [this, pid]() { placeQuickPassiveByKind(pid); };
        else
            entry.action = [h = m_host, pid]() { h->TriggerQuickPlaceSchematicPart(pid, false); };
        items.push_back(std::move(entry));
    }

    if (!items.empty())
    {
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(sep));

        if (aCategoryId != "power")
        {
            LixteenMenuEntry db;
            db.label = wxString::FromUTF8("从统一封装与元器件数据库选型放置...");
            db.icon  = MacIconId::PartsDb;
            db.tint  = MacSemanticTint::Violet;
            db.action = [h = m_host]() { h->OpenPartsDatabaseDialog("parts"); };
            items.push_back(std::move(db));
        }
        LixteenMenuEntry allSym;
        allSym.label        = wxString::FromUTF8("从完整符号库检索更多器件...");
        allSym.shortcutHint = wxString::FromUTF8("A");
        allSym.icon         = MacIconId::PlaceComponent;
        allSym.tint         = MacSemanticTint::Blue;
        allSym.action       = [h = m_host]()
        {
            h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeSymbol", true);
        };
        items.push_back(std::move(allSym));
    }

    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showCollapsedQuickPartsPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    for (const auto& cat : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartCategories())
    {
        LixteenMenuEntry sub;
        sub.kind  = LixteenMenuEntry::Kind::Submenu;
        sub.label = wxString::FromUTF8(cat.label);
        if (cat.id == "basic")
        {
            sub.icon = MacIconId::QuickPassive;
            sub.tint = MacSemanticTint::Blue;
        }
        else if (cat.id == "mos")
        {
            sub.icon = MacIconId::MosTransistor;
            sub.tint = MacSemanticTint::Violet;
        }
        else if (cat.id == "ic")
        {
            sub.icon = MacIconId::ChipIc;
            sub.tint = MacSemanticTint::Teal;
        }
        else if (cat.id == "power")
        {
            sub.icon = MacIconId::PowerPort;
            sub.tint = MacSemanticTint::Copper;
        }
        else
        {
            sub.icon = MacIconId::QuickConnector;
            sub.tint = MacSemanticTint::Green;
        }
        for (const auto& preset : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartPresets())
        {
            if (preset.category != cat.id)
                continue;
            LixteenMenuEntry ch;
            ch.label  = wxString::FromUTF8(preset.menu_label.empty() ? preset.label : preset.menu_label);
            ch.icon   = sub.icon;
            ch.tint   = sub.tint;
            ch.action = [h = m_host, pid = preset.id]() { h->TriggerQuickPlaceSchematicPart(pid, false); };
            sub.children.push_back(std::move(ch));
        }
        items.push_back(std::move(sub));
    }
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchSymbolPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    const std::string partsDbSc = m_host->GetEffectiveShortcut("lixteen.open_parts_db");
    const std::string placeSymSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placeSymbol", "A");
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("分类筛选器件选型库 (阻容/MOS/IC/接口)..."),
                     wxString::FromUTF8(partsDbSc.empty() ? "Ctrl+Shift+L" : partsDbSc),
                     MacIconId::PartsDb, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->OpenPartsDatabaseDialog("parts"); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("打开完整 KiCad 原生符号库"),
                     wxString::FromUTF8(placeSymSc),
                     MacIconId::PlaceComponent, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeSymbol", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});

    // Nest quick presets cleanly under submenus inside the single unified 「器件」 entry
    for (const auto& cat : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartCategories())
    {
        if (cat.id == "power") continue;  // Power ports live exclusively under 「电源 P」
        LixteenMenuEntry sub;
        sub.kind  = LixteenMenuEntry::Kind::Submenu;
        sub.label = wxString::FromUTF8("快捷放置 · " + cat.label);
        sub.icon  = (cat.id == "mos") ? MacIconId::MosTransistor
                    : (cat.id == "ic") ? MacIconId::ChipIc
                    : (cat.id == "connector") ? MacIconId::QuickConnector
                    : MacIconId::QuickPassive;
        sub.tint  = (cat.id == "mos") ? MacSemanticTint::Violet
                    : (cat.id == "ic") ? MacSemanticTint::Teal
                    : (cat.id == "connector") ? MacSemanticTint::Green
                    : MacSemanticTint::Blue;
        for (const auto& preset : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartPresets())
        {
            if (preset.category != cat.id) continue;
            LixteenMenuEntry ch;
            ch.label  = wxString::FromUTF8(preset.menu_label.empty() ? preset.label : preset.menu_label);
            ch.icon   = sub.icon;
            ch.tint   = sub.tint;
            ch.action = [h = m_host, pid = preset.id]() { h->TriggerQuickPlaceSchematicPart(pid, false); };
            sub.children.push_back(std::move(ch));
        }
        if (!sub.children.empty())
            items.push_back(std::move(sub));
    }
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchMovePopup(const wxRect& aRect)
{
    if (!m_host) return;
    const std::string dragSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveMove.drag", "Shift+D");
    const std::string moveSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveMove.move", "M");
    const std::string rotSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveEdit.rotateCCW", "Space");
    const std::string mirHSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveEdit.mirrorH", "X");
    const std::string mirVSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveEdit.mirrorV", "Y");
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("拖动（保持连线跟随）"), wxString::FromUTF8(dragSc),
                     MacIconId::AdMoveCross, MacSemanticTint::Blue, true, m_schMoveMode == 0, false, true,
                     [this]() {
                         m_schMoveMode = 0; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveMove.drag", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("移动（断开连线自由移动 · Tab 切带线）"), wxString::FromUTF8(moveSc),
                     MacIconId::AdMoveCross, MacSemanticTint::None, true, m_schMoveMode == 1, false, true,
                     [this]() {
                         m_schMoveMode = 1; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveMove.move", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("旋转选中对象 (90°)"), wxString::FromUTF8(rotSc),
                     MacIconId::Refresh, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.rotateCCW", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("顺时针旋转选中对象"), wxEmptyString,
                     MacIconId::Refresh, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.rotateCW", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("水平镜像翻转选中对象"), wxString::FromUTF8(mirHSc),
                     MacIconId::FlipBoard, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.mirrorH", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("垂直镜像翻转选中对象"), wxString::FromUTF8(mirVSc),
                     MacIconId::FlipBoard, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.mirrorV", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchSelectPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("区域内部框选 (矩形)"), wxString::FromUTF8("Esc"),
                     MacIconId::SelectMarquee, MacSemanticTint::Blue, true, m_schSelectMode == 0, false, true,
                     [this]() {
                         m_schSelectMode = 0; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "common.Interactive.cancel", true);
                         m_host->RunEditorAction(FRAME_SCH, "common.Interactive.selectSetRect", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("以 Lasso 自由套索方式选择"), wxEmptyString,
                     MacIconId::SelectMarquee, MacSemanticTint::Teal, true, m_schSelectMode == 1, false, true,
                     [this]() {
                         m_schSelectMode = 1; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "common.Interactive.cancel", true);
                         m_host->RunEditorAction(FRAME_SCH, "common.Interactive.selectSetLasso", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("全部选择 (All)"), wxString::FromUTF8("Ctrl+A"),
                     MacIconId::SelectMarquee, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "common.Interactive.selectAll", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("选择连通网络对象 (Connection)"), wxEmptyString,
                     MacIconId::HighlightNet, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveSelection.SelectConnection", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("选择当前节点 (Node)"), wxEmptyString,
                     MacIconId::CrossProbe, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveSelection.SelectNode", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("展开 / 收起对象选择筛选器"), wxEmptyString,
                     MacIconId::FilterFunnel, MacSemanticTint::Blue, true, m_host->IsActiveSelectionFilterShown(), false, true,
                     [h = m_host]() { h->ToggleActiveSelectionFilter(); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchAlignPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("左对齐 (Align Left)"), wxEmptyString,
                     MacIconId::AlignLeft, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.alignLeft", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("右对齐 (Align Right)"), wxEmptyString,
                     MacIconId::AlignRight, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.alignRight", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("顶部对齐 (Align Top)"), wxEmptyString,
                     MacIconId::AlignTop, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.alignTop", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("底部对齐 (Align Bottom)"), wxEmptyString,
                     MacIconId::AlignBottom, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.alignBottom", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("水平居中对齐"), wxEmptyString,
                     MacIconId::AlignCenterH, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.alignCenterX", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("垂直居中对齐"), wxEmptyString,
                     MacIconId::AlignCenterV, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.alignCenterY", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("水平等距分布"), wxString::FromUTF8("Alt+Shift+H"),
                     MacIconId::DistributeH, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.distributeHorizontally", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("垂直等距分布"), wxString::FromUTF8("Alt+Shift+V"),
                     MacIconId::DistributeV, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.distributeVertically", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("一键对称对齐位号与数值 (C1 || 4.7uF)"), wxString::FromUTF8("Alt+T"),
                     MacIconId::TextLabel, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenSmartFieldAutoTidy", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("器件属性格式刷 (数值/封装/DNP)"), wxString::FromUTF8("Shift+C"),
                     MacIconId::Refresh, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenFormatBrush", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("180° 快速翻转方向/极性"), wxString::FromUTF8("Shift+F"),
                     MacIconId::Refresh, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenFlipPolarity", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("删除串联器件并愈合导线"), wxString::FromUTF8("Shift+Del"),
                     MacIconId::AdWireWaves, MacSemanticTint::Red, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenDeleteHealWire", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchPowerPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    auto addPwr = [&](std::vector<LixteenMenuEntry>& out, int modeIdx, const char* label,
                      MacIconId ic, const char* actionName)
    {
        out.push_back({LixteenMenuEntry::Kind::Action,
                       wxString::FromUTF8(label),
                       wxEmptyString,
                       ic, MacSemanticTint::Red, true, m_schPowerMode == modeIdx, false, true,
                       [this, modeIdx, act = std::string(actionName)]()
                       {
                           m_schPowerMode = modeIdx;
                           m_paintCacheValid = false;
                           Refresh(false);
                           m_host->RunEditorAction(FRAME_SCH, act, true);
                       }});
    };

    // Authentic Altium Designer Power Port dropdown menu (1-click direct placement, zero library popup)
    std::vector<LixteenMenuEntry> items;
    addPwr(items, 0,  "放置 GND 端口",        MacIconId::AdPowerGnd,       "eeschema.InteractiveDrawing.placePowerGND");
    addPwr(items, 1,  "放置 VCC 电源端口",     MacIconId::AdPowerVcc,       "eeschema.InteractiveDrawing.placePowerVCC");
    addPwr(items, 2,  "放置 +3V3 电源端口",    MacIconId::AdPowerVcc,       "eeschema.InteractiveDrawing.placePower3V3");
    addPwr(items, 3,  "放置 +5V 电源端口",     MacIconId::AdPowerVcc,       "eeschema.InteractiveDrawing.placePower5V");
    addPwr(items, 4,  "放置 +12V 电源端口",    MacIconId::AdPowerVcc,       "eeschema.InteractiveDrawing.placePower12V");
    addPwr(items, 5,  "放置 -5V 电源端口",     MacIconId::AdPowerVcc,       "eeschema.InteractiveDrawing.placePowerNeg5V");
    items.push_back({LixteenMenuEntry::Kind::Separator});
    addPwr(items, 6,  "放置 箭头型电源端口",    MacIconId::AdPowerArrow,     "eeschema.InteractiveDrawing.placePowerArrow");
    addPwr(items, 7,  "放置 波纹型电源端口",    MacIconId::AdPowerWave,      "eeschema.InteractiveDrawing.placePowerWave");
    addPwr(items, 8,  "放置 Bar 型电源端口",   MacIconId::AdPowerBar,       "eeschema.InteractiveDrawing.placePowerBar");
    addPwr(items, 9,  "放置 环型电源端口",     MacIconId::AdPowerCircle,    "eeschema.InteractiveDrawing.placePowerCircle");
    addPwr(items, 10, "放置 信号地电源端口",    MacIconId::AdPowerSignalGnd, "eeschema.InteractiveDrawing.placePowerSignalGND");
    addPwr(items, 11, "放置 大地端口",         MacIconId::AdPowerEarth,     "eeschema.InteractiveDrawing.placePowerEarth");
    items.push_back({LixteenMenuEntry::Kind::Separator});
    addPwr(items, 12, "放置 PWR_FLAG 供电标志", MacIconId::QuickPower,       "eeschema.InteractiveDrawing.placePowerFlag");
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("打开完整电源符号库..."), wxEmptyString,
                     MacIconId::PartsDb, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placePowerSymbolLibrary", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchLabelPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    const std::string labelSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placeLabel", "N");
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("放置网络标签（默认全局直连 · 引脚自动引线）"), wxString::FromUTF8(labelSc),
                     MacIconId::AdNetLabelTag, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeLabel", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("智能粘贴网络阵列 (Smart Paste)..."), wxString::FromUTF8("Ctrl+Shift+V"),
                     MacIconId::AdNetLabelTag, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenSmartPaste", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("全局重命名网络 (跨页同步)..."), wxString::FromUTF8("Alt+N"),
                     MacIconId::TextLabel, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenGlobalRenameNet", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("一键连续引线与自动增量标号"), wxString::FromUTF8("Alt+B"),
                     MacIconId::AdNetLabelTag, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenAutoPinStubs", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("自定义连续引线 / 总线标号 (D0..D7)..."), wxString::FromUTF8("Ctrl+Alt+B"),
                     MacIconId::DrawBus, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenCustomPinStubs", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("打开全局网络查找侧边栏"), wxString::FromUTF8("Ctrl+Alt+N"),
                     MacIconId::SearchSpotlight, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->ShowGlobalNetSearchDialog(); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchWirePopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    const std::string wireSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawingLineWireBus.drawWires", "W");
    const std::string busSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawingLineWireBus.drawBuses", "B");
    const std::string busEntrySc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placeBusWireEntry", "U");
    const std::string labelSc =
        m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placeLabel", "N");
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("线 (Wire)"), wxString::FromUTF8(wireSc),
                     MacIconId::AdWireWaves, MacSemanticTint::Blue, true, m_schWireMode == 0, false, true,
                     [this]() {
                         m_schWireMode = 0; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawingLineWireBus.drawWires", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("总线 (Bus)"), wxString::FromUTF8(busSc),
                     MacIconId::DrawBus, MacSemanticTint::Amber, true, m_schWireMode == 1, false, true,
                     [this]() {
                         m_schWireMode = 1; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawingLineWireBus.drawBuses", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("总线入口 (Bus Entry)"), wxString::FromUTF8(busEntrySc),
                     MacIconId::DrawBus, MacSemanticTint::Teal, true, m_schWireMode == 2, false, true,
                     [this]() {
                         m_schWireMode = 2; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeBusWireEntry", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("网络标签 (Net Label)"), wxString::FromUTF8(labelSc),
                     MacIconId::AdNetLabelTag, MacSemanticTint::Blue, true, m_schWireMode == 3, false, true,
                     [this]() {
                         m_schWireMode = 3; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeLabel", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("多引脚零交叉自动连线 (框选相对器件)"), wxString::FromUTF8("Ctrl+Alt+W"),
                     MacIconId::AdWireWaves, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenAutoConnectMultiPins", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("放置电气连接结点 (Junction)"), wxString::FromUTF8("J"),
                     MacIconId::CrossProbe, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeJunction", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchAnnotatePopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("静默补全未编号器件 (?)（无弹窗）"), wxString::FromUTF8("Alt+A"),
                     MacIconId::Annotate, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenQuietAnnotate", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("按页码×100 重排位号 (R101 / R201...)"), wxEmptyString,
                     MacIconId::Annotate, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenPageAnnotate", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("完整自动编号设置对话框..."), wxEmptyString,
                     MacIconId::Annotate, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.annotate", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchBusPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制信号总线 / 线束 (Bus)"), wxString::FromUTF8("B"),
                     MacIconId::DrawBus, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawingLineWireBus.drawBuses", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("总线分支入口 (Bus Entry)"), wxString::FromUTF8("U"),
                     MacIconId::DrawBus, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeBusWireEntry", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("一键连续引线与增量标号"), wxString::FromUTF8("Alt+B"),
                     MacIconId::AdNetLabelTag, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenAutoPinStubs", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("自定义连续总线标号 (D0..D7)..."), wxString::FromUTF8("Ctrl+Alt+B"),
                     MacIconId::DrawBus, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenCustomPinStubs", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchSheetPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制层次子图纸框 (Sheet)"), wxString::FromUTF8("S"),
                     MacIconId::SubSheet, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawSheet", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("放置子图纸端口引脚 (Sheet Pin)"), wxEmptyString,
                     MacIconId::AdPortYellow, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeSheetPin", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("同步子图纸端口引脚"), wxEmptyString,
                     MacIconId::Refresh, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.syncAllSheetsPins", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchPortPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("端口 / 层次页间端口 (Port)"), wxString::FromUTF8("H"),
                     MacIconId::AdPortYellow, MacSemanticTint::Amber, true, m_schPortMode == 0, false, true,
                     [this]() {
                         m_schPortMode = 0; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeHierarchicalLabel", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("离图连接器 / 全局跨页标签"), wxString::FromUTF8("Ctrl+L"),
                     MacIconId::AdOffSheetConn, MacSemanticTint::Red, true, m_schPortMode == 1, false, true,
                     [this]() {
                         m_schPortMode = 1; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeGlobalLabel", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("电气连接结点 (Junction)"), wxString::FromUTF8("J"),
                     MacIconId::CrossProbe, MacSemanticTint::Green, true, m_schPortMode == 2, false, true,
                     [this]() {
                         m_schPortMode = 2; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeJunction", true);
                     }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchDirectivePopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("参数设置 / 阻抗网络类标志"), wxEmptyString,
                     MacIconId::AdDirectiveParam, MacSemanticTint::Red, true, m_schDirectiveMode == 0, false, true,
                     [this]() {
                         m_schDirectiveMode = 0; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeClassLabel", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("通用 No ERC 标号 / 空脚 NC"), wxString::FromUTF8("Q"),
                     MacIconId::AdDirectiveNoErc, MacSemanticTint::Red, true, m_schDirectiveMode == 1, false, true,
                     [this]() {
                         m_schDirectiveMode = 1; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeNoConnect", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("差分对标志（红双波 + 命名校验）"), wxEmptyString,
                     MacIconId::AdDirectiveDiffPair, MacSemanticTint::Red, true, m_schDirectiveMode == 2, false, true,
                     [this]() {
                         m_schDirectiveMode = 2; m_paintCacheValid = false; Refresh(false);
                         m_host->PromptPlaceSchematicDiffPair();
                     }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("覆盖区 / 规则约束区域 (Blanket)"), wxEmptyString,
                     MacIconId::AdBlanketArea, MacSemanticTint::Red, true, m_schDirectiveMode == 3, false, true,
                     [this]() {
                         m_schDirectiveMode = 3; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawRuleArea", true);
                     }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchTextPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("文本字符串 (Text)"), wxString::FromUTF8("T"),
                     MacIconId::AdTextSerifA, MacSemanticTint::Blue, true, m_schTextMode == 0, false, true,
                     [this]() {
                         m_schTextMode = 0; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeSchematicText", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("文本框 (Text Frame)"), wxEmptyString,
                     MacIconId::DocumentSheet, MacSemanticTint::Blue, true, m_schTextMode == 1, false, true,
                     [this]() {
                         m_schTextMode = 1; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawTextBox", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("参数说明表格 / 注释"), wxEmptyString,
                     MacIconId::PartsDb, MacSemanticTint::Teal, true, m_schTextMode == 2, false, true,
                     [this]() {
                         m_schTextMode = 2; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawTable", true);
                     }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchGraphicPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("弧 (Arc)"), wxEmptyString,
                     MacIconId::AdGraphicArc, MacSemanticTint::Blue, true, m_schGraphicMode == 0, false, true,
                     [this]() {
                         m_schGraphicMode = 0; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawArc", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("圆圈 (Circle)"), wxEmptyString,
                     MacIconId::AdGraphicCircle, MacSemanticTint::Amber, true, m_schGraphicMode == 1, false, true,
                     [this]() {
                         m_schGraphicMode = 1; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawCircle", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("线 / 图形折线 (Line)"), wxString::FromUTF8("I"),
                     MacIconId::AdGraphicLine, MacSemanticTint::Blue, true, m_schGraphicMode == 2, false, true,
                     [this]() {
                         m_schGraphicMode = 2; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawingLineWireBus.drawLines", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("矩形 (Rectangle)"), wxEmptyString,
                     MacIconId::AdGraphicRect, MacSemanticTint::Blue, true, m_schGraphicMode == 3, false, true,
                     [this]() {
                         m_schGraphicMode = 3; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawRectangle", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("贝塞尔曲线 (Bezier)"), wxEmptyString,
                     MacIconId::AdGraphicBezier, MacSemanticTint::Blue, true, m_schGraphicMode == 4, false, true,
                     [this]() {
                         m_schGraphicMode = 4; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawBezier", true);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("图像 (Image)..."), wxEmptyString,
                     MacIconId::AdGraphicImage, MacSemanticTint::Blue, true, m_schGraphicMode == 5, false, true,
                     [this]() {
                         m_schGraphicMode = 5; m_paintCacheValid = false; Refresh(false);
                         m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeImage", true);
                     }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbRoutePopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("单端推挤交互布线"), wxString::FromUTF8("X"),
                     MacIconId::RouteTrack, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveRouter.SingleTrack", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("差分对等距高速布线"), wxString::FromUTF8("6"),
                     MacIconId::DiffPair, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveRouter.DiffPair", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("单线蛇形等长调谐"), wxString::FromUTF8("7"),
                     MacIconId::MeasureRuler, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneSingleTrack", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("差分对耦合等长调谐"), wxString::FromUTF8("8"),
                     MacIconId::DiffPair, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneDiffPair", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("差分组内去偏 Skew 调谐"), wxString::FromUTF8("9"),
                     MacIconId::DiffPair, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneDiffPairSkew", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("一键扇出封装 (BGA/QFN + 电源地过孔)..."), wxString::FromUTF8("Alt+F"),
                     MacIconId::PlaceVia, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenFanoutFootprint", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("选中走线一键光滑整理 (Gloss Selected)"), wxString::FromUTF8("Ctrl+Alt+G"),
                     MacIconId::RouteTrack, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenGlossSelected", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("批量生成 / 调整焊盘泪滴..."), wxEmptyString,
                     MacIconId::PlaceVia, MacSemanticTint::Copper, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.editTeardrops", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("推挤布线器线宽与约束参数..."), wxEmptyString,
                     MacIconId::DesignRules, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveRouter.SettingsDialog", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbTuneMeanderPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("单线蛇形等长调谐"), wxString::FromUTF8("7"),
                     MacIconId::MeasureRuler, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneSingleTrack", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("差分对耦合等长调谐"), wxString::FromUTF8("8"),
                     MacIconId::DiffPair, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneDiffPair", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("差分组内去偏 Skew 调谐"), wxString::FromUTF8("9"),
                     MacIconId::DiffPair, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneDiffPairSkew", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("等长组与 xSignal 目标配置..."), wxEmptyString,
                     MacIconId::DesignRules, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->OpenBoardSetupDialog("tuning_profiles"); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbZonePopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制动态覆铜区 (免弹窗 · 支持多边形/矩形/圆形)"), wxString::FromUTF8("Ctrl+Shift+Z"),
                     MacIconId::CopperZone, MacSemanticTint::Copper, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.zone", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制静态实心铜皮 (Solid Region · 自动拾网)"), wxEmptyString,
                     MacIconId::CopperZone, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.staticCopper", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("挖空铜皮 (Zone Cutout · 多边形/矩形/圆形)"), wxString::FromUTF8("Shift+C"),
                     MacIconId::GraphicShapes, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.zoneCutout", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制净空 / 禁布区 (Keepout · 场景预设)"), wxString::FromUTF8("Ctrl+Shift+K"),
                     MacIconId::DesignRules, MacSemanticTint::Red, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.ruleArea", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("自由修边铜皮 (Edit Boundary)"), wxEmptyString,
                     MacIconId::CopperZone, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenZoneEditBoundary", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("一刀切分铜皮 (Slice · 如 AGND/DGND 分地)"), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenZoneSlice", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("动态 ⇄ 静态铜皮一键互转"), wxEmptyString,
                     MacIconId::CopperZone, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenZoneConvertDynamicStatic", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("铜皮布尔相减 (第 2 块裁切第 1 块)"), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenZoneBooleanSubtract", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("冻结 / 解冻铜皮填充 (按 B 重铺跳过)"), wxEmptyString,
                     MacIconId::DesignRules, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenZoneToggleFreezeFill", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("一键重灌全板覆铜区域"), wxString::FromUTF8("B"),
                     MacIconId::FillZone, MacSemanticTint::Copper, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.zoneFillAll", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("局部重灌选区铜皮 (不重算整板)"), wxString::FromUTF8("Alt+B"),
                     MacIconId::FillZone, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.lixteenZoneRefillRegion", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("切换覆铜实心 / 仅线框显示 (不破坏连通)"), wxString::FromUTF8("Shift+B"),
                     MacIconId::HighContrast, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.Control.zoneDisplayToggle", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("局部清除选区铜皮填充"), wxString::FromUTF8("Ctrl+Alt+B"),
                     MacIconId::HighContrast, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.lixteenZoneClearRegion", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("彻底清空全部覆铜填充 (需重按 B 重灌)"), wxString::FromUTF8("Ctrl+B"),
                     MacIconId::HighContrast, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.zoneUnfillAll", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("打开覆铜区域管理器..."), wxEmptyString,
                     MacIconId::LayersStack, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.Control.zonesManager", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbEdgePopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    const wxString scDxf = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin", "Ctrl+Shift+O"));
    const wxString scOutline = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.boardOutline", ""));
    const wxString scOutlineRect = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.boardOutlineRect", ""));
    const wxString scCutout = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.boardCutout", ""));
    const wxString scCutoutCircle = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.boardCutoutCircle", ""));
    const wxString scLine = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.line", "Ctrl+Shift+L"));
    const wxString scArc = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.arc", "Ctrl+Shift+A"));

    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制板框外轮廓 (Edge.Cuts 多段线)"), scOutline,
                     MacIconId::DrawWire, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.boardOutline", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制矩形板框 / 矩形挖槽 (Edge.Cuts)"), scOutlineRect,
                     MacIconId::GraphicShapes, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.boardOutlineRect", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制板内异形挖槽 / 镂空 (Edge.Cuts)"), scCutout,
                     MacIconId::GraphicShapes, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.boardCutout", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("绘制圆形定位孔 / 圆形挖槽 (Edge.Cuts)"), scCutoutCircle,
                     MacIconId::GraphicShapes, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.boardCutoutCircle", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("参数化板框向导与一键倒角 (Fillet / Chamfer)..."), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenBoardOutlineWizard", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("放置参数化挖槽 / 槽孔 (NPTH 隔离槽 / PTH 金属化槽)..."), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenPlaceSlot", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("Lixteen 智能拼板工作台 (V-Cut / 邮票孔 / 工艺边)..."), wxEmptyString,
                     MacIconId::ArrayPattern, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenPanelizeBoard", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("当前活动层绘制线段"), scLine,
                     MacIconId::DrawWire, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.line", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("当前活动层绘制圆弧线段"), scArc,
                     MacIconId::GraphicShapes, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.arc", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("当前活动层绘制矩形 / 圆形"), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.rectangle", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("非正交 DXF 板框导入与原点定位... (Edge.Cuts)"), scDxf,
                     MacIconId::GraphicShapes, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbTextPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    const wxString scActive = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.text", "Ctrl+Shift+T"));
    const wxString scSilk = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.textSilk", "Alt+T"));
    const wxString scComments = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.textComments", "Alt+Shift+T"));
    const wxString scTextBox = wxString::FromUTF8(
        m_host->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.textbox", ""));

    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("放置图层文本 (默认当前活动层 · 右侧编辑属性)"), scActive,
                     MacIconId::TextLabel, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.text", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("快捷放置丝印层文本 (T.Silk / B.Silk)"), scSilk,
                     MacIconId::TextLabel, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.textSilk", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("快捷放置 PCB 说明文本 (User.Comments)"), scComments,
                     MacIconId::TextLabel, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.textComments", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("放置多行文本框 (Text Box)"), scTextBox,
                     MacIconId::TextLabel, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.textbox", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbDimensionPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("对齐线性尺寸标注 (Aligned)"), wxEmptyString,
                     MacIconId::MeasureRuler, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.alignedDimension", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("正交水平 / 垂直尺寸标注 (Orthogonal)"), wxEmptyString,
                     MacIconId::MeasureRuler, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.orthogonalDimension", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("径向 / 半径尺寸标注 (Radial)"), wxEmptyString,
                     MacIconId::MeasureRuler, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.radialDimension", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("引线文字标注 (Leader)"), wxEmptyString,
                     MacIconId::TextLabel, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.leader", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("圆心十字标注 (Center)"), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.centerDimension", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbViaPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("放置独立过孔 (右侧可锁网络 / 孔径模板)"), wxString::FromUTF8("V / 布线双击"),
                     MacIconId::PlaceVia, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.via", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("快速创建过孔 / 器件阵列 (矩形/环形)..."), wxString::FromUTF8("Ctrl+T"),
                     MacIconId::ArrayPattern, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.Array.createArray", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("区域自动缝合过孔阵列 (Via Stitching)..."), wxEmptyString,
                     MacIconId::PlaceVia, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenViaStitching", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("沿走线 / 板边屏蔽地孔墙 (Via Shielding / Fence)..."), wxEmptyString,
                     MacIconId::PlaceVia, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenViaShielding", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("配置盲埋孔 / HDI 微孔规格..."), wxEmptyString,
                     MacIconId::DesignRules, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->OpenBoardSetupDialog("tracks_vias"); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbAlignPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("左对齐 (Align Left)"), wxEmptyString,
                     MacIconId::AlignLeft, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignLeft", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("右对齐 (Align Right)"), wxEmptyString,
                     MacIconId::AlignRight, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignRight", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("顶对齐 (Align Top)"), wxEmptyString,
                     MacIconId::AlignTop, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignTop", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("底对齐 (Align Bottom)"), wxEmptyString,
                     MacIconId::AlignBottom, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignBottom", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("水平居中对齐 (Center X)"), wxEmptyString,
                     MacIconId::AlignCenterH, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignCenterX", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("垂直居中对齐 (Center Y)"), wxEmptyString,
                     MacIconId::AlignCenterV, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignCenterY", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("自动水平等距分布 (按中心)"), wxEmptyString,
                     MacIconId::DistributeH, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.distributeHorizontallyCenters", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("自动水平等间距分布 (按净空)"), wxEmptyString,
                     MacIconId::DistributeH, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.distributeHorizontallyGaps", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("自动垂直等距分布 (按中心)"), wxEmptyString,
                     MacIconId::DistributeV, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.distributeVerticallyCenters", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("自动垂直等间距分布 (按净空)"), wxEmptyString,
                     MacIconId::DistributeV, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.distributeVerticallyGaps", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("原地各自旋转 90° (Rotate Individually)"), wxString::FromUTF8("Alt+R"),
                     MacIconId::Refresh, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenRotateIndividually", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("一键矩形聚拢排布选中器件 (Pack in Rect)"), wxEmptyString,
                     MacIconId::ArrayPattern, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenPackSelectionRect", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("光标处快速对齐浮条 (Align Quick Bar)"), wxString::FromUTF8("Shift+A"),
                     MacIconId::AlignLeft, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenAlignQuickBar", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("按精确坐标移动物体 (Move Exactly)..."), wxString::FromUTF8("Shift+M"),
                     MacIconId::MoveExact, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.moveExact", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("相对参考点精确定位 (Position Relative)..."), wxString::FromUTF8("Shift+P"),
                     MacIconId::MoveExact, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.PositionRelative.positionRelative", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("创建器件 / 过孔阵列 (Create Array)..."), wxString::FromUTF8("Ctrl+T"),
                     MacIconId::ArrayPattern, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.Array.createArray", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("带参考点复制 (便于跨板精确对齐)"), wxString::FromUTF8("Ctrl+Shift+C"),
                     MacIconId::DocumentSheet, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveMove.copyWithReference", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("特殊粘贴 (保留原网络名 / 跨 PCB 粘贴)..."), wxString::FromUTF8("Ctrl+Alt+V"),
                     MacIconId::PasteSpecial, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "common.Interactive.pasteSpecial", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbModularPopup(const wxRect& aRect)
{
    if (!m_host) return;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("复用布局到同类通道..."), wxEmptyString,
                     MacIconId::AlignLeft, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->OpenModularLayoutDialog(0); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("保存当前选中为跨工程复用模块..."), wxEmptyString,
                     MacIconId::PlaceComponent, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->PromptSaveSelectedAsModularTemplate(); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("打开跨工程复用模块库 (.lxmod.json)..."), wxEmptyString,
                     MacIconId::PartsDb, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->OpenModularLayoutDialog(1); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("将选中项创建为模块组..."), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->ModularGroupSelectedPcbItems(); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("按功能一键模块化分块（智能聚类）"), wxEmptyString,
                     MacIconId::AlignLeft, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->ModularAutoClusterPcbBoard(); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("模块整块旋转 +90°"), wxEmptyString,
                     MacIconId::FlipBoard, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->ModularTransformSelectedPcbGroup("rotate_90"); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("模块整块翻面 (Top ↔ Bottom)"), wxEmptyString,
                     MacIconId::FlipBoard, MacSemanticTint::Copper, false, false, false, true,
                     [h = m_host]() { h->ModularTransformSelectedPcbGroup("flip_layer"); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("锁定 / 解锁选中模块组"), wxEmptyString,
                     MacIconId::DesignRules, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->ModularTransformSelectedPcbGroup("toggle_lock"); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("解散选中模块组"), wxEmptyString,
                     MacIconId::None, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->ModularTransformSelectedPcbGroup("ungroup"); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showCrosshairPopup(bool aIsSch, const wxRect& aRect)
{
    if (!m_host) return;
    const FRAME_T fr = aIsSch ? FRAME_SCH : FRAME_PCB_EDITOR;
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("全局大十字光标 (0°/90° 全屏)"), wxEmptyString,
                     MacIconId::CrossProbe, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host, fr]() { h->RunEditorAction(fr, "common.Control.cursorFullCrosshairs", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("45° 全屏斜十字光标"), wxEmptyString,
                     MacIconId::CrossProbe, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host, fr]() { h->RunEditorAction(fr, "common.Control.cursor45Crosshairs", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("标准小十字光标"), wxEmptyString,
                     MacIconId::CrossProbe, MacSemanticTint::None, false, false, false, true,
                     [h = m_host, fr]() { h->RunEditorAction(fr, "common.Control.cursorSmallCrosshairs", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("切换始终显示十字光标"), wxEmptyString,
                     MacIconId::HighContrast, MacSemanticTint::None, false, false, false, true,
                     [h = m_host, fr]() { h->RunEditorAction(fr, "common.Control.toggleCursor", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchUpdateSymPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("从库一键刷新器件符号与信息..."), wxEmptyString,
                     MacIconId::Refresh, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.updateSymbols", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("快速换封装与 LCSC 料号..."), wxString::FromUTF8("Alt+Q"),
                     MacIconId::PartsDb, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenQuickSwapPart", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("全工程器件快速替换与参数一致性管理..."), wxEmptyString,
                     MacIconId::FilterFunnel, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->OpenProjectPartAuditDialog(true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("批量分配封装..."), wxEmptyString,
                     MacIconId::PcbBoard, MacSemanticTint::Violet, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.assignFootprints", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("批量编辑属性字段表..."), wxEmptyString,
                     MacIconId::TextLabel, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.editSymbolFields", true); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showSchFindPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("查找与替换 (当前图纸 / 全工程)..."), wxString::FromUTF8("Ctrl+H"),
                     MacIconId::SearchSpotlight, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.findReplace", true); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("打开左侧全局网络查找栏"), wxString::FromUTF8("Ctrl+Alt+N"),
                     MacIconId::NetLabel, MacSemanticTint::Teal, true, m_host->IsGlobalNetPaneShown(), false, true,
                     [h = m_host]() { h->ToggleGlobalNetPane(); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcb3DPopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("打开 3D 板卡装配预览"), wxString::FromUTF8("Alt+3"),
                     MacIconId::View3D, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.show3DViewer", true); }});
    items.push_back({LixteenMenuEntry::Kind::Separator});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("导出整板 3D STEP 模型 (.step)..."), wxEmptyString,
                     MacIconId::View3D, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->PromptExportPcb3dModel(); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("导出整板 2D 结构外框 DXF (.dxf)..."), wxEmptyString,
                     MacIconId::GraphicShapes, MacSemanticTint::Amber, false, false, false, true,
                     [h = m_host]() { h->PromptExportPcbMechanicalDxf(); }});
    items.push_back({LixteenMenuEntry::Kind::Action, wxString::FromUTF8("导出 PCB 正反面位号装配图 PDF..."), wxEmptyString,
                     MacIconId::DocumentSheet, MacSemanticTint::Copper, false, false, false, true,
                     [h = m_host]() { h->PromptExportPcbAssemblyRefDesPdf(); }});
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::invokeAction(ActionId aAction, const wxRect& aRect)
{
    hideTooltipPopup();
    if (!m_host)
    {
        return;
    }

    switch (aAction)
    {
    case ActionId::ProjectMenu:
        m_host->ShowWorkspaceProjectsMenu(this, wxPoint(aRect.x, aRect.GetBottom() + 2));
        break;
    case ActionId::ProjectDocMenu:
        m_host->ShowProjectGroupedDocumentMenu(this, wxPoint(aRect.x, aRect.GetBottom() + 2));
        break;
    case ActionId::QuickFind:
        m_host->ShowQuickFindDialog();
        break;
    case ActionId::FindPrev:
        m_host->StepQuickFindHit(-1);
        break;
    case ActionId::FindNext:
        m_host->StepQuickFindHit(+1);
        break;
    case ActionId::NetFocus:
        if (m_ctx.net_sheets.size() >= 2)
        {
            m_host->ShowActiveNetSheetMenu(this, wxPoint(aRect.x, aRect.GetBottom() + 2));
        }
        else if (!m_ctx.net_name.empty())
        {
            m_host->JumpToNetSheet(m_ctx.net_name, m_ctx.current_sheet_path);
        }
        break;
    case ActionId::SheetPrev:
        m_host->CycleActiveNetSheet(-1);
        break;
    case ActionId::SheetMenu:
        m_host->ShowActiveNetSheetMenu(this, wxPoint(aRect.x, aRect.GetBottom() + 2));
        break;
    case ActionId::SheetNext:
        m_host->CycleActiveNetSheet(+1);
        break;
    case ActionId::ClearHighlight:
        m_host->ClearActiveHighlight();
        break;
    case ActionId::ShuttleCounterpart:
        m_host->ShuttleCrossProbeToCounterpart();
        break;

    // Quick Parts
    case ActionId::QuickBasic:
        showQuickCategoryPopup("basic", aRect);
        break;
    case ActionId::QuickMos:
        showQuickCategoryPopup("mos", aRect);
        break;
    case ActionId::QuickIc:
        showQuickCategoryPopup("ic", aRect);
        break;
    case ActionId::QuickPower:
        showQuickCategoryPopup("power", aRect);
        break;
    case ActionId::QuickConnector:
        showQuickCategoryPopup("connector", aRect);
        break;
    case ActionId::QuickCollapsed:
        showCollapsedQuickPartsPopup(aRect);
        break;
    case ActionId::QuickPlaceR:
        placeQuickPassiveByKind("R");
        break;
    case ActionId::QuickPlaceC:
        placeQuickPassiveByKind("C");
        break;
    case ActionId::QuickPassivePkg:
        m_quickPassivePkgIdx = (m_quickPassivePkgIdx + 1) % 3;
        m_paintCacheValid    = false;
        Refresh(false);
        break;
    case ActionId::QuickPassivePkgMenu:
        showQuickPassivePkgPopup(aRect);
        break;

    // Schematic authoring & analysis (AD Active Bar style)
    case ActionId::SchFilter:
        m_host->ToggleActiveSelectionFilter();
        m_paintCacheValid = false;
        Refresh(false);
        break;
    case ActionId::SchMove:
        m_host->RunEditorAction(FRAME_SCH,
            m_schMoveMode == 1 ? "eeschema.InteractiveMove.move" : "eeschema.InteractiveMove.drag", true);
        break;
    case ActionId::SchMoveMenu:
        showSchMovePopup(aRect);
        break;
    case ActionId::SchSelectMode:
        m_host->RunEditorAction(FRAME_SCH, "common.Interactive.cancel", true);
        m_host->RunEditorAction(FRAME_SCH,
            m_schSelectMode == 1 ? "common.Interactive.selectSetLasso" : "common.Interactive.selectSetRect", true);
        break;
    case ActionId::SchSelectModeMenu:
        showSchSelectPopup(aRect);
        break;
    case ActionId::SchAlignMenu:
        showSchAlignPopup(aRect);
        break;
    case ActionId::SchPlaceSymbol:
        m_host->OpenPartsDatabaseDialog("parts");
        break;
    case ActionId::SchPlaceSymbolMenu:
        showSchSymbolPopup(aRect);
        break;
    case ActionId::SchDrawWire:
    {
        static const char* kWireActs[] = {
            "eeschema.InteractiveDrawingLineWireBus.drawWires",
            "eeschema.InteractiveDrawingLineWireBus.drawBuses",
            "eeschema.InteractiveDrawing.placeBusWireEntry",
            "eeschema.InteractiveDrawing.placeLabel"
        };
        m_host->RunEditorAction(FRAME_SCH, kWireActs[std::clamp(m_schWireMode, 0, 3)], true);
        break;
    }
    case ActionId::SchDrawWireMenu:
        showSchWirePopup(aRect);
        break;
    case ActionId::SchNetLabel:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeLabel", true);
        break;
    case ActionId::SchNetLabelMenu:
        showSchLabelPopup(aRect);
        break;
    case ActionId::SchPlaceDiffPair:
        m_host->PromptPlaceSchematicDiffPair();
        break;
    case ActionId::SchPowerPort:
    {
        static const char* kPwrActs[] = {
            "eeschema.InteractiveDrawing.placePowerGND",
            "eeschema.InteractiveDrawing.placePowerVCC",
            "eeschema.InteractiveDrawing.placePower3V3",
            "eeschema.InteractiveDrawing.placePower5V",
            "eeschema.InteractiveDrawing.placePower12V",
            "eeschema.InteractiveDrawing.placePowerNeg5V",
            "eeschema.InteractiveDrawing.placePowerArrow",
            "eeschema.InteractiveDrawing.placePowerWave",
            "eeschema.InteractiveDrawing.placePowerBar",
            "eeschema.InteractiveDrawing.placePowerCircle",
            "eeschema.InteractiveDrawing.placePowerSignalGND",
            "eeschema.InteractiveDrawing.placePowerEarth",
            "eeschema.InteractiveDrawing.placePowerFlag"
        };
        m_host->RunEditorAction(FRAME_SCH, kPwrActs[std::clamp(m_schPowerMode, 0, 12)], true);
        break;
    }
    case ActionId::SchPowerPortMenu:
        showSchPowerPopup(aRect);
        break;
    case ActionId::SchBus:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawingLineWireBus.drawBuses", true);
        break;
    case ActionId::SchBusMenu:
        showSchBusPopup(aRect);
        break;
    case ActionId::SchSheet:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawSheet", true);
        break;
    case ActionId::SchSheetMenu:
        showSchSheetPopup(aRect);
        break;
    case ActionId::SchPort:
    {
        static const char* kPortActs[] = {
            "eeschema.InteractiveDrawing.placeHierarchicalLabel",
            "eeschema.InteractiveDrawing.placeGlobalLabel",
            "eeschema.InteractiveDrawing.placeJunction"
        };
        m_host->RunEditorAction(FRAME_SCH, kPortActs[std::clamp(m_schPortMode, 0, 2)], true);
        break;
    }
    case ActionId::SchPortMenu:
        showSchPortPopup(aRect);
        break;
    case ActionId::SchDirective:
        if (m_schDirectiveMode == 0)
            m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeClassLabel", true);
        else if (m_schDirectiveMode == 2)
            m_host->PromptPlaceSchematicDiffPair();
        else if (m_schDirectiveMode == 3)
            m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.drawRuleArea", true);
        else
            m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeNoConnect", true);
        break;
    case ActionId::SchDirectiveMenu:
        showSchDirectivePopup(aRect);
        break;
    case ActionId::SchNoConnect:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeNoConnect", true);
        break;
    case ActionId::SchPlaceText:
    {
        static const char* kTextActs[] = {
            "eeschema.InteractiveDrawing.placeSchematicText",
            "eeschema.InteractiveDrawing.drawTextBox",
            "eeschema.InteractiveDrawing.drawTable"
        };
        m_host->RunEditorAction(FRAME_SCH, kTextActs[std::clamp(m_schTextMode, 0, 2)], true);
        break;
    }
    case ActionId::SchPlaceTextMenu:
        showSchTextPopup(aRect);
        break;
    case ActionId::SchGraphic:
    {
        static const char* kGfxActs[] = {
            "eeschema.InteractiveDrawing.drawArc",
            "eeschema.InteractiveDrawing.drawCircle",
            "eeschema.InteractiveDrawingLineWireBus.drawLines",
            "eeschema.InteractiveDrawing.drawRectangle",
            "eeschema.InteractiveDrawing.drawBezier",
            "eeschema.InteractiveDrawing.placeImage"
        };
        m_host->RunEditorAction(FRAME_SCH, kGfxActs[std::clamp(m_schGraphicMode, 0, 5)], true);
        break;
    }
    case ActionId::SchGraphicMenu:
        showSchGraphicPopup(aRect);
        break;
    case ActionId::SchHighlightNet:
        m_host->RunEditorAction(FRAME_SCH, "common.Interactive.highlightNetTool", true);
        break;
    case ActionId::SchAnnotate:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenQuietAnnotate", true);
        break;
    case ActionId::SchAnnotateMenu:
        showSchAnnotatePopup(aRect);
        break;
    case ActionId::SchUpdateSym:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.updateSymbols", true);
        break;
    case ActionId::SchUpdateSymMenu:
        showSchUpdateSymPopup(aRect);
        break;
    case ActionId::SchFind:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.findReplace", true);
        break;
    case ActionId::SchFindMenu:
        showSchFindPopup(aRect);
        break;
    case ActionId::SchCrosshair:
    {
        const bool wantFull = !m_liveState.full_crosshair;
        m_host->RunEditorAction(FRAME_SCH, wantFull ? "common.Control.cursorFullCrosshairs"
                                                    : "common.Control.cursorSmallCrosshairs", true);
        break;
    }
    case ActionId::SchCrosshairMenu:
        showCrosshairPopup(true, aRect);
        break;
    case ActionId::SchZoomFit:
        m_host->RunEditorAction(FRAME_SCH, "common.Control.zoomFitScreen", true);
        break;
    case ActionId::SchPageSize:
        showSchPageSizePopup(aRect);
        break;
    case ActionId::SchCalculator:
        m_host->OpenEngineeringCalculatorDialog("rc_delay");
        break;
    case ActionId::SchSimulate:
        m_host->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.showSimulator", true);
        break;

    // PCB layout & SI analysis
    case ActionId::PcbPlaceFootprint:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.placeFootprint", true);
        break;
    case ActionId::PcbRouteTrack:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveRouter.SingleTrack", true);
        break;
    case ActionId::PcbRouteMenu:
        showPcbRoutePopup(aRect);
        break;
    case ActionId::PcbTuneMeander:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneSingleTrack", true);
        break;
    case ActionId::PcbTuneMeanderMenu:
        showPcbTuneMeanderPopup(aRect);
        break;
    case ActionId::PcbVia:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.via", true);
        break;
    case ActionId::PcbViaMenu:
        showPcbViaPopup(aRect);
        break;
    case ActionId::PcbZoneFill:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.zoneFillAll", true);
        break;
    case ActionId::PcbZoneMenu:
        showPcbZonePopup(aRect);
        break;
    case ActionId::PcbEdgeMenu:
        showPcbEdgePopup(aRect);
        break;
    case ActionId::PcbPlaceText:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.text", true);
        break;
    case ActionId::PcbPlaceTextMenu:
        showPcbTextPopup(aRect);
        break;
    case ActionId::PcbPlaceDimension:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveDrawing.alignedDimension", true);
        break;
    case ActionId::PcbPlaceDimensionMenu:
        showPcbDimensionPopup(aRect);
        break;
    case ActionId::PcbAlignMenu:
        showPcbAlignPopup(aRect);
        break;
    case ActionId::PcbModularMenu:
        showPcbModularPopup(aRect);
        break;
    case ActionId::PcbMeasureRuler:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "common.Interactive.measureTool", true);
        break;
    case ActionId::PcbHighlightNet:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "common.Interactive.highlightNetTool", true);
        break;
    case ActionId::PcbHighContrast:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.highContrastMode", true);
        break;
    case ActionId::PcbCrosshair:
    {
        const bool wantFull = !m_liveState.full_crosshair;
        m_host->RunEditorAction(FRAME_PCB_EDITOR, wantFull ? "common.Control.cursorFullCrosshairs"
                                                           : "common.Control.cursorSmallCrosshairs", true);
        break;
    }
    case ActionId::PcbCrosshairMenu:
        showCrosshairPopup(false, aRect);
        break;
    case ActionId::PcbZoomFit:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.zoomFitScreen", true);
        break;
    case ActionId::PcbPageSize:
        showPcbPageSizePopup(aRect);
        break;
    case ActionId::PcbRatsnest:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.Control.showRatsnest", true);
        break;
    case ActionId::PcbFlipBoard:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.Control.flipBoard", true);
        break;
    case ActionId::PcbView3D:
        m_host->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.show3DViewer", false);
        break;
    case ActionId::PcbView3DMenu:
        showPcb3DPopup(aRect);
        break;
    case ActionId::PcbCalculator:
        m_host->OpenEngineeringCalculatorDialog("pcb_impedance");
        break;
    case ActionId::PcbSimulate:
        m_host->OpenMultiphysicsSimDialog(0);
        break;
    case ActionId::ActiveToolCancel:
        m_host->RunEditorAction(m_ctx.editor == "pcb" ? FRAME_PCB_EDITOR : FRAME_SCH,
                                "common.Interactive.cancel", true);
        break;
    case ActionId::ToolsOverflow:
        showOverflowToolsPopup(aRect);
        break;

    default:
        break;
    }

    // Refresh active/selected button state on the very next frame after action execution
    CallAfter([this]()
    {
        if (!IsBeingDeleted())
        {
            syncLiveToolState(true);
        }
    });
}

void LIXTEEN_CANVAS_LINK_BAR::showSchPageSizePopup(const wxRect& aRect)
{
    if (!m_host)
    {
        return;
    }

    std::string curType = "A4";
    bool        curPortrait = false;
    bool        curCustom = false;
    bool        curProtect = m_ctx.page_protect;
    int         outsideCount = 0;
    double      curW = 297.0, curH = 210.0;

    if (m_host->QuerySchematicPageSummary(curType, curPortrait, curCustom, curW, curH, curProtect, outsideCount))
    {
        // queried live state
    }

    std::vector<LixteenMenuEntry> items;
    auto addIso = [&](const char* aCode, const char* aDesc)
    {
        const bool isCur = !curCustom && (curType == aCode);
        items.push_back({LixteenMenuEntry::Kind::Action,
                         wxString::FromUTF8(std::string(aCode) + "  (" + aDesc + ")"),
                         isCur ? wxString::FromUTF8("当前") : wxString(),
                         MacIconId::DocumentSheet,
                         isCur ? MacSemanticTint::Blue : MacSemanticTint::None,
                         true, isCur, false, true,
                         [h = m_host, code = std::string(aCode), curPortrait]() {
                             h->ApplySchematicQuickPageSize(code, curPortrait, 0.0, 0.0, "");
                         }});
    };
    addIso("A4", "297 × 210 mm");
    addIso("A3", "420 × 297 mm");
    addIso("A2", "594 × 420 mm");
    addIso("A1", "841 × 594 mm");
    addIso("A0", "1189 × 841 mm");

    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8(curPortrait ? "切换为横向 (Landscape)" : "切换为纵向 (Portrait)"),
                     wxEmptyString, MacIconId::FlipBoard, MacSemanticTint::None, false, false, false, true,
                     [h = m_host, nextPortrait = !curPortrait]() {
                         h->ApplySchematicQuickPageSize("", nextPortrait, 0.0, 0.0, "");
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("自定义图幅尺寸 (宽 × 高 mm)..."),
                     curCustom ? wxString::Format("%.0f×%.0f", curW, curH) : wxString(),
                     MacIconId::MeasureRuler, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() { h->ShowCustomSchematicPageSizeDialog(); }});

    items.push_back({LixteenMenuEntry::Kind::Separator});

    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("按已摆放器件自动适配图幅 (标准 A4~A0)"),
                     wxEmptyString, MacIconId::Refresh, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() { h->ApplySchematicQuickPageSize("", false, 0.0, 0.0, "standard"); }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("按已摆放器件紧贴适配 (自定义图幅)"),
                     wxEmptyString, MacIconId::DocumentSheet, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() { h->ApplySchematicQuickPageSize("", false, 0.0, 0.0, "custom"); }});
    if (outsideCount > 0)
    {
        items.push_back({LixteenMenuEntry::Kind::Action,
                         wxString::Format(wxString::FromUTF8("将 %d 个超界对象一键归位 / 自动扩页"), outsideCount),
                         wxEmptyString, MacIconId::AlignLeft, MacSemanticTint::Amber, false, false, false, true,
                         [h = m_host]() { h->ApplySchematicQuickPageSize("", false, 0.0, 0.0, "recenter_inside"); }});
    }

    items.push_back({LixteenMenuEntry::Kind::Separator});

    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("开启原理图页边界保护（禁止超界）"),
                     wxEmptyString, MacIconId::None, MacSemanticTint::Green,
                     true, curProtect, false, true,
                     [h = m_host, nextProtect = !curProtect]() {
                         h->SetSchematicPageProtection(nextProtect);
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("完整页面与标题栏设置..."),
                     wxEmptyString, MacIconId::None, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() { h->RunEditorAction(FRAME_SCH, "common.Control.pageSettings", true); }});

    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showPcbPageSizePopup(const wxRect& aRect)
{
    if (!m_host)
        return;

    std::string curType      = "A4";
    bool        curPortrait  = false;
    bool        curCustom    = false;
    bool        curShowFrame = m_ctx.show_frame;
    bool        curWarn      = m_ctx.page_warn;
    double      curW         = 297.0;
    double      curH         = 210.0;

    m_host->QueryPcbPageSummary(curType, curPortrait, curCustom, curW, curH, curShowFrame, curWarn);

    std::vector<LixteenMenuEntry> items;
    auto addIso = [&](const char* aCode, const char* aDesc) {
        const bool isCur = !curCustom && (curType == aCode);
        items.push_back({LixteenMenuEntry::Kind::Action,
                         wxString::FromUTF8(std::string(aCode) + "  (" + aDesc + ")"),
                         isCur ? wxString::FromUTF8("当前") : wxString(),
                         MacIconId::DocumentSheet,
                         isCur ? MacSemanticTint::Blue : MacSemanticTint::None,
                         true, isCur, false, true,
                         [h = m_host, code = std::string(aCode), curPortrait]() {
                             h->ApplyPcbQuickPagePatch({{"size_code", code}, {"portrait", curPortrait}});
                         }});
    };
    addIso("A4", "297 × 210 mm");
    addIso("A3", "420 × 297 mm");
    addIso("A2", "594 × 420 mm");
    addIso("A1", "841 × 594 mm");
    addIso("A0", "1189 × 841 mm");

    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8(curPortrait ? "切换为横向 (Landscape)" : "切换为纵向 (Portrait)"),
                     wxEmptyString, MacIconId::FlipBoard, MacSemanticTint::None, false, false, false, true,
                     [h = m_host, nextPortrait = !curPortrait]() {
                         h->ApplyPcbQuickPagePatch({{"portrait", nextPortrait}});
                     }});

    items.push_back({LixteenMenuEntry::Kind::Separator});

    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("按板卡自动适配图幅 (A4~A0 · 不移板卡坐标)"),
                     curWarn ? wxString::FromUTF8("推荐避让") : wxString(),
                     MacIconId::Refresh, MacSemanticTint::Green, false, false, false, true,
                     [h = m_host]() {
                         h->ApplyPcbQuickPagePatch({{"auto_fit", "standard"}, {"keep_coords", true}});
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("按板卡自动适配并居中归位 (A4~A0)"),
                     wxEmptyString, MacIconId::AlignLeft, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() {
                         h->ApplyPcbQuickPagePatch({{"auto_fit", "standard"}, {"keep_coords", false}});
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("紧贴板卡自定义图幅"),
                     curCustom ? wxString::Format("%.0f×%.0f", curW, curH) : wxString(),
                     MacIconId::DocumentSheet, MacSemanticTint::Teal, false, false, false, true,
                     [h = m_host]() {
                         h->ApplyPcbQuickPagePatch({{"auto_fit", "custom"}, {"keep_coords", true}});
                     }});

    items.push_back({LixteenMenuEntry::Kind::Separator});

    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("显示 PCB 图框与标题栏"),
                     wxEmptyString, MacIconId::None, MacSemanticTint::Green,
                     true, curShowFrame, false, true,
                     [h = m_host, nextVis = !curShowFrame]() {
                         h->ApplyPcbQuickPagePatch({{"show_frame", nextVis}});
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("定位放大右下角标题栏"),
                     wxEmptyString, MacIconId::ZoomFit, MacSemanticTint::Blue, false, false, false, true,
                     [h = m_host]() {
                         h->ApplyPcbQuickPagePatch({{"focus_title_block", true}});
                     }});
    items.push_back({LixteenMenuEntry::Kind::Action,
                     wxString::FromUTF8("完整页面与图框标题栏设置..."),
                     wxEmptyString, MacIconId::None, MacSemanticTint::None, false, false, false, true,
                     [h = m_host]() {
                         h->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.pageSettings", true);
                     }});

    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::showOverflowToolsPopup(const wxRect& aRect)
{
    if (!m_host || m_overflowTools.empty())
    {
        return;
    }
    std::vector<LixteenMenuEntry> items;
    for (const auto& ov : m_overflowTools)
    {
        LixteenMenuEntry entry;
        entry.label = ov.label;
        entry.icon  = static_cast<MacIconId>(ov.icon);
        entry.tint  = static_cast<MacSemanticTint>(ov.tint);
        const ActionId act = ov.id;
        entry.action       = [this, act, aRect]() { invokeAction(act, aRect); };
        items.push_back(std::move(entry));
    }
    ShowLixteenPopupMenu(this, items, wxPoint(aRect.x, aRect.GetBottom() + 2));
}

void LIXTEEN_CANVAS_LINK_BAR::onPaint(wxPaintEvent&)
{
    wxPaintDC paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    const MacThemePalette pal       = GetMacPalette(m_dark);
    const int             themeMode = static_cast<int>(pal.mode);
    const int             dpi100    = FromDIP(100) * 256 + LixteenGetUiFontTenths();
    const bool            filterActiveNow = m_host && m_host->IsActiveSelectionFilterShown();
    const std::string     shuttleScNow =
        m_host ? m_host->GetEffectiveShortcut("lixteen.cross_probe_shuttle") : std::string("F4");
    const std::string     dragScNow =
        m_host ? m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveMove.drag", "Shift+D")
               : std::string("Shift+D");
    if (m_paintCacheValid && m_paintCacheBmp.IsOk() &&
        m_paintCacheSize == sz && m_paintCacheTheme == themeMode &&
        m_paintCacheDpi100 == dpi100 &&
        m_paintCacheHover == m_hovered && m_paintCachePress == m_pressed &&
        m_paintCacheFilterActive == filterActiveNow &&
        m_paintCachePassivePkgIdx == m_quickPassivePkgIdx &&
        m_paintCacheShuttleSc == shuttleScNow &&
        m_paintCacheDragSc == dragScNow &&
        m_paintCacheLiveState == m_liveState)
    {
        m_hitZones      = m_paintCacheZones;
        m_overflowTools = m_paintCacheOverflow;
        paintDc.DrawBitmap(m_paintCacheBmp, 0, 0, false);
        return;
    }

    if (!m_paintCacheBmp.IsOk() || m_paintCacheBmp.GetSize() != sz)
    {
        m_paintCacheBmp = wxBitmap(sz.x, sz.y, 24);
    }
    if (!m_paintCacheBmp.IsOk())
    {
        return;
    }

    m_hitZones.clear();
    m_overflowTools.clear();
    bool rendered = false;
    wxMemoryDC dc(m_paintCacheBmp);

    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(pal.subBarBg));
    dc.DrawRectangle(0, 0, sz.x, sz.y);

    // 1px bottom hairline
    dc.SetPen(wxPen(pal.hairline, 1));
    dc.DrawLine(0, sz.y - 1, sz.x, sz.y - 1);

    struct LinkTextRun
    {
        wxString text;
        wxFont   font;
        wxColour color;
        int      x = 0;
        int      y = 0;
    };
    std::vector<LinkTextRun> textRuns;

    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (gc)
        {
            rendered = true;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const wxFont boldFont   = LixteenScaleFontForMemoryDC(this, dc, MakeBoldBarFont(this));
    const wxFont activeFont = LixteenScaleFontForMemoryDC(this, dc, LixteenMakeUiFont(wxFONTWEIGHT_MEDIUM, -1.5));
    const double padX     = FromDIP(10);
    const double pillH    = std::max(FromDIP(LixteenScaleUiDip(26)), sz.y - FromDIP(8));
    const double pillY    = (sz.y - pillH) * 0.5;
    const double radius   = FromDIP(7);
    const double gap      = FromDIP(3);
    const double chevZone = FromDIP(14);

    auto measureTextW = [&](const wxString& aText) -> double
    {
        if (aText.IsEmpty())
        {
            return 0.0;
        }
        dc.SetFont(boldFont);
        int w = 0, h = 0;
        dc.GetTextExtent(aText, &w, &h);
        return static_cast<double>(w);
    };

    auto drawPill = [&](double aX,
                        double aW,
                        ActionId aPrimaryId,
                        const wxString& aText,
                        const wxString& aTip,
                        MacSemanticTint aTint,
                        MacIconId aIcon,
                        bool aLit,
                        bool aHasDropdown = false,
                        ActionId aDropId  = ActionId::None,
                        bool aStatusDot   = false,
                        bool aStatusOn    = false)
    {
        const wxRect rc(static_cast<int>(std::round(aX)),
                        static_cast<int>(std::round(pillY)),
                        static_cast<int>(std::round(aW)),
                        static_cast<int>(std::round(pillH)));

        wxColour tMain, tBg, tFg;
        ResolveRibbonTint(pal, aTint, tMain, tBg, tFg);

        const bool splitDrop = aHasDropdown && (aDropId != ActionId::None);
        const bool hotPrim   = (m_hovered == aPrimaryId);
        const bool hotDrop   = splitDrop && (m_hovered == aDropId);
        const bool pressed   = (m_pressed == aPrimaryId || (splitDrop && m_pressed == aDropId));
        const bool showPill  = aLit || hotPrim || hotDrop || pressed;

        // Tier-2 refined ink at rest (subordinate to Tier-1 primary top toolbar), full primary ink on hover/press
        const wxColour tier2IdleFg = pal.dark
                                         ? wxColour(188, 194, 206)
                                         : (pal.mode == LIXTEEN_THEME_MODE::EYECARE
                                                ? wxColour(48, 66, 56)
                                                : wxColour(58, 63, 74));
        const SequoiaActivePillColors act = GetSequoiaActivePillColors(pal);
        wxColour fill  = aLit ? act.fill : pal.btnHoverBg;
        wxColour fgCol = aLit ? act.text
                              : ((hotPrim || hotDrop || pressed) ? pal.textPrimary : tier2IdleFg);
        wxColour icCol = aLit
                             ? act.icon
                             : ((aTint != MacSemanticTint::None)
                                    ? tMain
                                    : ((hotPrim || hotDrop) ? pal.textPrimary : tier2IdleFg));

        if (aLit)
        {
            if (pressed)
                fill = act.pressFill;
            else if (hotPrim || hotDrop)
                fill = act.hoverFill;
        }
        else if (pressed)
        {
            fill = pal.btnPressBg;
        }
        else if (hotPrim || hotDrop)
        {
            fill = pal.btnHoverBg;
        }

        if (showPill)
        {
            gc->SetBrush(gc->CreateBrush(wxBrush(fill)));
            if (aLit)
            {
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(act.border, 1.05)));
            }
            else
            {
                gc->SetPen(*wxTRANSPARENT_PEN);
            }
            gc->DrawRoundedRectangle(rc.x + 0.5, rc.y + 0.5, rc.width - 1.0, rc.height - 1.0, radius);
        }

        double curX = rc.x + FromDIP(7);
        if (aStatusDot)
        {
            const double   dotR   = FromDIP(3);
            const wxColour dotCol = aLit ? act.icon : (aStatusOn ? pal.accentGreen : pal.textSecondary);
            gc->SetBrush(gc->CreateBrush(wxBrush(dotCol)));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawEllipse(curX, rc.y + (rc.height - dotR * 2.0) * 0.5, dotR * 2.0, dotR * 2.0);
            curX += dotR * 2.0 + FromDIP(5);
        }
        if (aIcon != MacIconId::None)
        {
            const double icSz = FromDIP(LixteenScaleUiDip(14));
            DrawMacVectorIcon(*gc, aIcon, curX, rc.y + (rc.height - icSz) * 0.5, icSz, icCol, aLit ? 1.7 : 1.45);
            curX += icSz + FromDIP(4);
        }
        if (!aText.IsEmpty())
        {
            const wxFont& txtFont = aLit ? activeFont : boldFont;
            dc.SetFont(txtFont);
            int twI = 0, thI = 0;
            dc.GetTextExtent(aText, &twI, &thI);
            textRuns.push_back({aText, txtFont, fgCol,
                                static_cast<int>(std::lround(curX)),
                                static_cast<int>(std::lround(rc.y + (rc.height - thI) * 0.5))});
        }

        wxString parsedTitle, parsedSc, parsedDesc;
        ParseTooltipTitleAndShortcut(aTip, aText, parsedTitle, parsedSc, parsedDesc);
        const bool zoneToggle = isActionToggle(aPrimaryId);
        const bool zoneTool   = isActionExclusiveTool(aPrimaryId);

        if (aHasDropdown)
        {
            if (splitDrop)
            {
                const double splitX = rc.x + rc.width - chevZone;
                if (showPill)
                {
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                        aLit ? act.divider : pal.hairline, 1.0)));
                    gc->StrokeLine(splitX, rc.y + FromDIP(5), splitX, rc.GetBottom() - FromDIP(4));
                }
                const wxRect leftRc(rc.x, rc.y, std::max(4, rc.width - static_cast<int>(chevZone)), rc.height);
                const wxRect rightRc(leftRc.GetRight() + 1, rc.y, std::max(4, rc.GetRight() - leftRc.GetRight()), rc.height);
                m_hitZones.push_back({aPrimaryId, leftRc, rc, parsedDesc, parsedTitle, parsedSc, aLit, zoneToggle, zoneTool});
                m_hitZones.push_back({aDropId, rightRc, rc, parsedDesc + wxString::FromUTF8(" · 点击下拉展开更多选项"),
                                      parsedTitle, parsedSc, aLit, zoneToggle, zoneTool});
            }
            else if (aPrimaryId != ActionId::None)
            {
                m_hitZones.push_back({aPrimaryId, rc, rc, parsedDesc, parsedTitle, parsedSc, aLit, zoneToggle, zoneTool});
            }
            const double chX = rc.x + rc.width - FromDIP(7.5);
            const double chY = rc.y + rc.height * 0.5;
            DrawMacChevronDown(*gc, chX, chY, FromDIP(2.9),
                               aLit ? act.icon : ((hotPrim || hotDrop) ? fgCol : pal.textSecondary), 1.4);
        }
        else if (aPrimaryId != ActionId::None)
        {
            m_hitZones.push_back({aPrimaryId, rc, rc, parsedDesc, parsedTitle, parsedSc, aLit, zoneToggle, zoneTool});
        }
    };

    auto calcPillW = [&](const wxString& aText, MacIconId aIcon, bool aHasDrop, bool aSplitDrop, bool aDot = false) -> double
    {
        double w = FromDIP(14);
        if (aDot)
            w += FromDIP(11);
        if (aIcon != MacIconId::None)
            w += FromDIP(14) + (aText.IsEmpty() ? 0.0 : FromDIP(4));
        w += measureTextW(aText);
        if (aHasDrop)
            w += aSplitDrop ? FromDIP(18) : FromDIP(12);
        return std::ceil(w);
    };

    const bool isSch = (m_ctx.editor != "pcb");

    // =========================================================================
    // 1. Contextual Right-Anchored Cluster: [查找命中◀▶] [⚡网络▾/页跳转✕] [⇄PCB:目标]
    //    (Only shown when actively searching, highlighting a net, or targeting a part)
    // =========================================================================
    double rightEdge = sz.x - padX;

    // Always-visible F4 Counterpart Quick-Jump Pill (lights up with target name when selected)
    std::string targetBrief = m_ctx.ref;
    if (!targetBrief.empty() && !m_ctx.pin_or_pad.empty())
    {
        targetBrief += "." + m_ctx.pin_or_pad;
    }
    else if (targetBrief.empty() && !m_ctx.net_name.empty())
    {
        targetBrief = m_ctx.net_name;
    }
    targetBrief = EllipsizeUtf8(targetBrief, 12);

    const std::string scSuffix = shuttleScNow.empty() ? std::string() : (" " + shuttleScNow);
    const bool        hasTarget = !targetBrief.empty();
    const std::string shuttleTextUtf8 = hasTarget
        ? ((isSch ? ("PCB:" + targetBrief) : ("原理图:" + targetBrief)) + scSuffix)
        : ((isSch ? "跳到PCB" : "跳到原理图") + scSuffix);
    const std::string shuttleTipUtf8 =
        (isSch ? "原理图 → PCB 联动定位跳转" : "PCB → 原理图 联动定位跳转") +
        (shuttleScNow.empty() ? std::string() : (" (" + shuttleScNow + ")")) +
        " · 立即切换到对侧画布并居中高亮当前器件、引脚或网络";
    const wxString shuttleLabel = wxString::FromUTF8(shuttleTextUtf8);
    const double   shuttleW     = calcPillW(shuttleLabel, MacIconId::CrossProbe, false, false);
    rightEdge -= shuttleW;
    drawPill(rightEdge, shuttleW, ActionId::ShuttleCounterpart, shuttleLabel,
             wxString::FromUTF8(shuttleTipUtf8),
             MacSemanticTint::Blue, MacIconId::CrossProbe, hasTarget);
    rightEdge -= gap;

    // Active Highlighted Net + Cross-Sheet Jump (shown when a net is highlighted)
    if (!m_ctx.net_name.empty())
    {
        const double clearW = FromDIP(24);
        rightEdge -= clearW;
        drawPill(rightEdge, clearW, ActionId::ClearHighlight, wxString::FromUTF8("✕"),
                 wxString::FromUTF8("清除当前高亮网络"), MacSemanticTint::Red, MacIconId::None, false);
        rightEdge -= FromDIP(3);

        const int sheetCount = static_cast<int>(m_ctx.net_sheets.size());
        if (sheetCount >= 2 && sz.x >= FromDIP(780))
        {
            const double navW = FromDIP(22);
            rightEdge -= navW;
            drawPill(rightEdge, navW, ActionId::SheetNext, wxString::FromUTF8("▶"),
                     wxString::FromUTF8("下一张同网络图纸"), MacSemanticTint::None, MacIconId::None, false);
            rightEdge -= FromDIP(3);

            int activeIdx = 0;
            for (int i = 0; i < sheetCount; ++i)
            {
                if (m_ctx.net_sheets[static_cast<size_t>(i)].sheet_path == m_ctx.current_sheet_path)
                {
                    activeIdx = i;
                    break;
                }
            }
            const wxString shLbl = wxString::Format("%d/%d页", activeIdx + 1, sheetCount);
            const double   shW   = calcPillW(shLbl, MacIconId::DocumentSheet, true, false);
            rightEdge -= shW;
            drawPill(rightEdge, shW, ActionId::SheetMenu, shLbl,
                     wxString::FromUTF8("展开同网络跨页清单并快速跳转"),
                     MacSemanticTint::Teal, MacIconId::DocumentSheet, false, true);
            rightEdge -= FromDIP(3);

            rightEdge -= navW;
            drawPill(rightEdge, navW, ActionId::SheetPrev, wxString::FromUTF8("◀"),
                     wxString::FromUTF8("上一张同网络图纸"), MacSemanticTint::None, MacIconId::None, false);
            rightEdge -= gap;
        }

        const wxString netWx = wxString::FromUTF8("⚡ " + EllipsizeUtf8(m_ctx.net_name, 14));
        const double   netW  = calcPillW(netWx, MacIconId::None, sheetCount >= 2, false);
        if (rightEdge - netW >= FromDIP(340))
        {
            rightEdge -= netW;
            drawPill(rightEdge, netW, ActionId::NetFocus, netWx,
                     wxString::FromUTF8("当前高亮网络（点击居中聚焦或跨页跳转）"),
                     MacSemanticTint::Teal, MacIconId::None, true, sheetCount >= 2);
            rightEdge -= gap;
        }
    }

    // Contextual Quick Find Hit Stepper (shown only when a search has active hits)
    if (m_ctx.find_hit_count > 0 && sz.x >= FromDIP(760))
    {
        if (m_ctx.find_hit_count > 1)
        {
            const double navW = FromDIP(22);
            rightEdge -= navW;
            drawPill(rightEdge, navW, ActionId::FindNext, wxString::FromUTF8("▶"),
                     wxString::FromUTF8("下一个查找匹配 (F3)"), MacSemanticTint::None, MacIconId::None, false);
            rightEdge -= FromDIP(3);

            rightEdge -= navW;
            drawPill(rightEdge, navW, ActionId::FindPrev, wxString::FromUTF8("◀"),
                     wxString::FromUTF8("上一个查找匹配 (Shift+F3)"), MacSemanticTint::None, MacIconId::None, false);
            rightEdge -= FromDIP(3);
        }

        std::string qBrief = EllipsizeUtf8(m_ctx.find_query, 8);
        if (qBrief.empty())
        {
            qBrief = "查找";
        }
        const int      idx1    = std::max(0, m_ctx.find_hit_index) + 1;
        const wxString findLbl = wxString::Format("%s (%d/%d)", wxString::FromUTF8(qBrief), idx1, m_ctx.find_hit_count);
        const double   findW   = calcPillW(findLbl, MacIconId::SearchSpotlight, false, false);
        if (rightEdge - findW >= FromDIP(420))
        {
            rightEdge -= findW;
            drawPill(rightEdge, findW, ActionId::QuickFind, findLbl,
                     wxString::FromUTF8("当前查找命中（点击打开快捷查找 Ctrl+F）"),
                     MacSemanticTint::None, MacIconId::SearchSpotlight, true);
            rightEdge -= gap;
        }
    }

    // Right-aligned live active-tool status pill (shown whenever an interactive tool is running)
    const wxString activeStatusLbl = activeToolStatusLabel();
    if (!activeStatusLbl.IsEmpty() && sz.x >= FromDIP(900))
    {
        const wxString pillTxt = activeStatusLbl + wxString::FromUTF8(" · Esc");
        const double   stW     = calcPillW(pillTxt, MacIconId::None, false, false, true);
        if (rightEdge - stW >= FromDIP(480))
        {
            rightEdge -= stW;
            drawPill(rightEdge, stW, ActionId::ActiveToolCancel, pillTxt,
                     wxString::FromUTF8("当前运行中的工具 · 点击或按 Esc 退出回到选择模式"),
                     MacSemanticTint::Blue, MacIconId::None, true, false, ActionId::None, true, true);
            rightEdge -= gap;
        }
    }

    // =========================================================================
    // 2. Left/Center Hardware-Engineer Bold Authoring + Analysis Ribbon
    //    (Retiring the old 46 DIP left vertical dock completely)
    // =========================================================================
    double leftX = padX;
    const double maxLeftStop    = rightEdge - FromDIP(8);
    const double overflowPillW  = FromDIP(24);
    bool         overflowActive = false;

    auto tryDrawTool = [&](ActionId aId,
                           const char* aLabel,
                           const char* aTip,
                           MacSemanticTint aTint,
                           MacIconId aIcon,
                           bool aHasDrop = false,
                           ActionId aDropId = ActionId::None,
                           bool aIsLast = false) -> bool
    {
        const wxString lbl = wxString::FromUTF8(aLabel);
        const bool     splitDrop = aHasDrop && (aDropId != ActionId::None);
        const double   w         = calcPillW(lbl, aIcon, aHasDrop, splitDrop);
        const double   stopLimit = aIsLast ? maxLeftStop : (maxLeftStop - overflowPillW - gap);
        if (overflowActive || leftX + w > stopLimit)
        {
            overflowActive = true;
            m_overflowTools.push_back({aId, lbl, static_cast<int>(aIcon), static_cast<int>(aTint)});
            return false;
        }
        const bool lit = isActionLit(aId);
        drawPill(leftX, w, aId, lbl, wxString::FromUTF8(aTip), aTint, aIcon, lit, aHasDrop, aDropId);
        leftX += w + gap;
        return true;
    };

    auto drawDiv = [&]() -> bool
    {
        const double divW = FromDIP(6);
        if (overflowActive || leftX + divW >= maxLeftStop)
        {
            return false;
        }
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        gc->StrokeLine(leftX + FromDIP(2), pillY + FromDIP(4), leftX + FromDIP(2), pillY + pillH - FromDIP(4));
        leftX += divW;
        return true;
    };

    const bool compactLbl = (maxLeftStop < FromDIP(1080));
    if (isSch)
    {
        // =====================================================================
        // Authentic Altium Designer Active Bar Capsule (14 compact icon tiles
        // with bottom-right corner dropdown triangles + sticky last-used icon)
        // =====================================================================
        const double tileW   = FromDIP(30);
        const double tileH   = std::max(static_cast<double>(FromDIP(26)), static_cast<double>(pillH));
        const double tileY   = (sz.y - tileH) * 0.5;
        const double tileGap = FromDIP(2);
        const double capPadX = FromDIP(5);
        const double capDivW = FromDIP(7);
        const int    kNumTiles = 14;
        const double capW = capPadX * 2.0 + kNumTiles * tileW + (kNumTiles - 1) * tileGap + capDivW;
        const double capStop = std::min(leftX + capW - capPadX + 1.0,
                                        maxLeftStop - overflowPillW - capPadX - FromDIP(10));

        // Precompute how many tiles fit so the capsule border never over-allocates width and the '»' pill always fits.
        int fitCount = 0;
        double probeAx = leftX + capPadX;
        double fittedEndX = leftX;
        for (int idx = 0; idx < kNumTiles; ++idx)
        {
            if (idx == 4) probeAx += capDivW;
            if (probeAx + tileW > capStop + 1.0) break;
            ++fitCount;
            fittedEndX = probeAx + tileW;
            probeAx += tileW + tileGap;
        }
        const double drawnCapW = (fitCount <= 0)
                                     ? 0.0
                                     : ((fitCount == kNumTiles) ? capW : (fittedEndX - leftX + capPadX));

        const wxColour capFill   = pal.dark ? wxColour(38, 43, 54) : pal.surfaceBg;
        const wxColour capBorder = pal.dark ? wxColour(64, 72, 86) : wxColour(210, 217, 228);
        // Draw sleek AD Active Bar floating capsule tray (only when at least 1 tile fits)
        if (drawnCapW > 0.0)
        {
            gc->SetBrush(gc->CreateBrush(wxBrush(capFill)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(capBorder, 1.0)));
            gc->DrawRoundedRectangle(leftX + 0.5, tileY - FromDIP(1) + 0.5,
                                     drawnCapW - 1.0,
                                     tileH + FromDIP(2) - 1.0, FromDIP(8));
        }

        double ax = leftX + capPadX;

        auto drawAdTile = [&](ActionId aPrimaryId,
                              ActionId aDropId,
                              MacIconId aIcon,
                              MacSemanticTint aTint,
                              const char* aTipUtf8,
                              bool aLitOverride = false)
        {
            const wxString tip = wxString::FromUTF8(aTipUtf8);
            if (ax + tileW > capStop + 2.0)
            {
                overflowActive = true;
                m_overflowTools.push_back({aPrimaryId, tip.BeforeFirst(L' '), static_cast<int>(aIcon), static_cast<int>(aTint)});
                return;
            }
            const wxRect rc(static_cast<int>(std::round(ax)),
                            static_cast<int>(std::round(tileY)),
                            static_cast<int>(std::round(tileW)),
                            static_cast<int>(std::round(tileH)));

            const bool aLit    = aLitOverride || isActionLit(aPrimaryId);
            const bool hasDrop = (aDropId != ActionId::None);
            const bool hotPrim = (m_hovered == aPrimaryId);
            const bool hotDrop = hasDrop && (m_hovered == aDropId);
            const bool pressed = (m_pressed == aPrimaryId || (hasDrop && m_pressed == aDropId));

            wxColour tMain, tBg, tFg;
            ResolveRibbonTint(pal, aTint, tMain, tBg, tFg);

            // High-contrast Apple Sequoia active tile + Morandi muted rest icons
            const SequoiaActivePillColors act = GetSequoiaActivePillColors(pal);
            if (aLit)
            {
                const wxColour tileFill = pressed ? act.pressFill
                                                  : ((hotPrim || hotDrop) ? act.hoverFill : act.fill);
                gc->SetBrush(gc->CreateBrush(wxBrush(tileFill)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(act.border, 1.05)));
                gc->DrawRoundedRectangle(rc.x + 0.5, rc.y + 0.5, rc.width - 1.0, rc.height - 1.0, FromDIP(6));
            }
            else if (pressed || hotPrim || hotDrop)
            {
                const wxColour tileFill = pressed ? pal.btnPressBg : pal.btnHoverBg;
                gc->SetBrush(gc->CreateBrush(wxBrush(tileFill)));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(rc.x + 0.5, rc.y + 0.5, rc.width - 1.0, rc.height - 1.0, FromDIP(6));
            }

            const double icSz = FromDIP(17);
            const wxColour icCol = aLit
                                       ? act.icon
                                       : ((aTint != MacSemanticTint::None)
                                              ? tMain
                                              : ((hotPrim || hotDrop) ? pal.textPrimary : pal.textToolbarIdle));
            DrawMacVectorIcon(*gc, aIcon,
                              rc.x + (rc.width - icSz) * 0.5 - (hasDrop ? FromDIP(1.0) : 0.0),
                              rc.y + (rc.height - icSz) * 0.5,
                              icSz, icCol, aLit ? 1.75 : 1.55);

            wxString parsedTitle, parsedSc, parsedDesc;
            ParseTooltipTitleAndShortcut(tip, wxEmptyString, parsedTitle, parsedSc, parsedDesc);
            const bool zoneToggle = isActionToggle(aPrimaryId);
            const bool zoneTool   = isActionExclusiveTool(aPrimaryId);

            if (hasDrop)
            {
                // Refined corner triangle matching active/idle contrast
                const double triSz = FromDIP(4.2);
                const double rx = rc.GetRight() - FromDIP(2.0);
                const double by = rc.GetBottom() - FromDIP(2.0);
                wxGraphicsPath tri = gc->CreatePath();
                tri.MoveToPoint(rx, by);
                tri.AddLineToPoint(rx - triSz, by);
                tri.AddLineToPoint(rx, by - triSz);
                tri.CloseSubpath();
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(
                    aLit
                        ? act.icon
                        : ((hotDrop || hotPrim)
                               ? (pal.dark ? wxColour(235, 240, 248) : pal.textPrimary)
                               : (pal.dark ? wxColour(176, 186, 204, 150) : wxColour(110, 122, 140, 145))))));
                gc->FillPath(tri);

                // Bottom-right corner opens dropdown immediately; rest of tile invokes active tool
                const int dropW = FromDIP(11);
                const int dropH = FromDIP(13);
                const wxRect dropRc(rc.GetRight() - dropW + 1, rc.GetBottom() - dropH + 1, dropW, dropH);
                m_hitZones.push_back({aDropId, dropRc, rc,
                                      parsedDesc + wxString::FromUTF8(" · 点右下角 / 长按 / 右键展开菜单"),
                                      parsedTitle, parsedSc, aLit, zoneToggle, zoneTool});
                m_hitZones.push_back({aPrimaryId, rc, rc, parsedDesc, parsedTitle, parsedSc, aLit, zoneToggle, zoneTool});
            }
            else
            {
                m_hitZones.push_back({aPrimaryId, rc, rc, parsedDesc, parsedTitle, parsedSc, aLit, zoneToggle, zoneTool});
            }

            ax += tileW + tileGap;
        };

        // 1..4: AD Left Manipulation Group (Filter, Move/Drag, Select, Align)
        const bool filterActive = m_host && m_host->IsActiveSelectionFilterShown();
        drawAdTile(ActionId::SchFilter, ActionId::None, MacIconId::FilterFunnel, MacSemanticTint::Blue,
                   "对象选择筛选器（快速按器件/导线/标号/电源筛选）", filterActive);
        const std::string moveTip =
            m_schMoveMode == 1
                ? ("移动对象 (" + (m_host ? m_host->GetEffectiveKicadActionShortcut("eeschema.InteractiveMove.move", "M") : std::string("M"))
                   + ") · 按 Tab 即时切带线拖动 · 右键或点右下角切换拖动/旋转/翻转")
                : ("拖动对象保持连线 (" + dragScNow + ") · 右键或点右下角切换移动/旋转/翻转");
        drawAdTile(ActionId::SchMove, ActionId::SchMoveMenu, MacIconId::AdMoveCross, MacSemanticTint::Blue,
                   moveTip.c_str());
        drawAdTile(ActionId::SchSelectMode, ActionId::SchSelectModeMenu, MacIconId::SelectMarquee, MacSemanticTint::Blue,
                   m_schSelectMode == 1 ? "Lasso 自由套索选择 · 右键或点右下角切换框选/全选/连接"
                                        : "矩形区域框选 (Esc) · 右键或点右下角切换套索/全选/连接");
        drawAdTile(ActionId::SchAlignMenu, ActionId::SchAlignMenu, MacIconId::AlignLeft, MacSemanticTint::None,
                   "对齐与等距分布（左/右/顶/底对齐 · 居中 · 水平/垂直等距）");

        // Internal capsule divider between Edit & Place groups (matching AD Active Bar)
        if (fitCount > 4)
        {
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(capBorder, 1.0)));
            gc->StrokeLine(ax + FromDIP(2.5), tileY + FromDIP(4), ax + FromDIP(2.5), tileY + tileH - FromDIP(4));
            ax += capDivW;
        }

        // 5..14: AD Main Place Group
        drawAdTile(ActionId::SchPlaceSymbol, ActionId::SchPlaceSymbolMenu, MacIconId::ChipIc, MacSemanticTint::Amber,
                   "放置元器件（分类筛选库 Ctrl+Shift+L · 右键或点右下角含完整符号库 A）");

        const MacIconId wireIc = (m_schWireMode == 1 || m_schWireMode == 2) ? MacIconId::DrawBus
                                 : (m_schWireMode == 3 ? MacIconId::AdNetLabelTag : MacIconId::AdWireWaves);
        drawAdTile(ActionId::SchDrawWire, ActionId::SchDrawWireMenu, wireIc, MacSemanticTint::Blue,
                   "绘制电气连线 (W / Ctrl+W) · 右键或点右下角切换总线 (B) / 总线入口 (U) / 网络标签 (N)");

        drawAdTile(ActionId::SchNetLabel, ActionId::SchNetLabelMenu, MacIconId::AdNetLabelTag, MacSemanticTint::Blue,
                   "放置网络标签 (N，兼容 L · 全局直连 · Tab 改名 · 点击已有标号原位直改)");

        static const MacIconId kPwrIcons[] = {
            MacIconId::AdPowerGnd, MacIconId::AdPowerVcc, MacIconId::AdPowerVcc,
            MacIconId::AdPowerVcc, MacIconId::AdPowerVcc, MacIconId::AdPowerVcc,
            MacIconId::AdPowerArrow, MacIconId::AdPowerWave, MacIconId::AdPowerBar,
            MacIconId::AdPowerCircle, MacIconId::AdPowerSignalGnd, MacIconId::AdPowerEarth,
            MacIconId::QuickPower
        };
        static const char* kPwrNames[] = {
            "GND", "VCC", "+3V3", "+5V", "+12V", "-5V",
            "箭头型", "波纹型", "Bar 型", "环型", "信号地", "大地", "PWR_FLAG"
        };
        const int pIdx = std::clamp(m_schPowerMode, 0, 12);
        const std::string pwrTip = std::string("直接放置电源端口 (P) · 当前: ") + kPwrNames[pIdx]
                                   + " · Tab 改网络名 · 点右下角或右键切换 GND/VCC/3V3/5V/箭头/波纹/信号地";
        drawAdTile(ActionId::SchPowerPort, ActionId::SchPowerPortMenu, kPwrIcons[pIdx], MacSemanticTint::Red,
                   pwrTip.c_str());

        drawAdTile(ActionId::SchBus, ActionId::SchBusMenu, MacIconId::DrawBus, MacSemanticTint::Blue,
                   "总线与连续引线 (B) · 右键或点右下角含总线入口 (U) / 自动增量引线 (Alt+B)");

        drawAdTile(ActionId::SchSheet, ActionId::SchSheetMenu, MacIconId::SubSheet, MacSemanticTint::Green,
                   "层次子图纸框 (S) · 右键或点右下角含子图引脚与同步");

        const MacIconId portIc = (m_schPortMode == 1) ? MacIconId::AdOffSheetConn
                                 : (m_schPortMode == 2 ? MacIconId::CrossProbe : MacIconId::AdPortYellow);
        drawAdTile(ActionId::SchPort, ActionId::SchPortMenu, portIc, MacSemanticTint::Amber,
                   "端口 / 离图连接器 · 右键或点右下角切换层次端口 (H) / 离图连接器 (Ctrl+L) / 结点 (J)");

        const MacIconId dirIc = (m_schDirectiveMode == 0) ? MacIconId::AdDirectiveParam
                                : (m_schDirectiveMode == 2 ? MacIconId::AdDirectiveDiffPair
                                   : (m_schDirectiveMode == 3 ? MacIconId::AdBlanketArea : MacIconId::AdDirectiveNoErc));
        drawAdTile(ActionId::SchDirective, ActionId::SchDirectiveMenu, dirIc, MacSemanticTint::Red,
                   "放置指令标志 · 右键或点右下角切换 参数设置 / No ERC (Q) / 差分对 (红双波) / 覆盖区");

        const MacIconId txtIc = (m_schTextMode == 1) ? MacIconId::DocumentSheet
                                : (m_schTextMode == 2 ? MacIconId::PartsDb : MacIconId::AdTextSerifA);
        drawAdTile(ActionId::SchPlaceText, ActionId::SchPlaceTextMenu, txtIc, MacSemanticTint::Blue,
                   "放置文本字符串 (T) · 右键或点右下角切换文本框 / 参数表格");

        static const MacIconId kGfxIcons[] = {
            MacIconId::AdGraphicArc, MacIconId::AdGraphicCircle, MacIconId::AdGraphicLine,
            MacIconId::AdGraphicRect, MacIconId::AdGraphicBezier, MacIconId::AdGraphicImage
        };
        drawAdTile(ActionId::SchGraphic, ActionId::SchGraphicMenu,
                   kGfxIcons[std::clamp(m_schGraphicMode, 0, 5)], MacSemanticTint::Blue,
                   "放置绘图图形 · 右键或点右下角切换 弧 / 圆圈 / 线 (I) / 矩形 / 贝塞尔曲线 / 图像");

        if (drawnCapW > 0.0)
        {
            leftX += drawnCapW + FromDIP(8);
        }

        // Quick-Passive Placement & Package Size Selector Pill (0402 / 0603 / 0805)
        if (m_ctx.show_quick_parts_bar)
        {
            const std::string curPkg  = GetActiveQuickPassivePackage();
            const std::string rTip    = "一键放置贴片电阻 R (" + curPkg + ") · 点右侧规格胶囊可切换 0402 / 0603 / 0805";
            const std::string cTip    = "一键放置去耦电容 C · 100nF (" + curPkg + ") · 点右侧规格胶囊可切换 0402 / 0603 / 0805";
            const std::string pkgTip  = "快捷阻容感封装尺寸 (" + curPkg
                                        + ") · 单击循环切换 0402 / 0603 / 0805 · 点下拉箭头或右键选择规格并直接放置 R/C/L/FB/LED";
            tryDrawTool(ActionId::QuickPlaceR, "R", rTip.c_str(),
                        MacSemanticTint::Blue, MacIconId::QuickPassive);
            tryDrawTool(ActionId::QuickPlaceC, "C", cTip.c_str(),
                        MacSemanticTint::Teal, MacIconId::QuickPassive);
            tryDrawTool(ActionId::QuickPassivePkg, curPkg.c_str(), pkgTip.c_str(),
                        MacSemanticTint::Blue, MacIconId::None, true, ActionId::QuickPassivePkgMenu);
            drawDiv();
        }

        // Compact Engineering Utility Cluster after AD Active Bar
        tryDrawTool(ActionId::SchHighlightNet, compactLbl ? "高亮" : "高亮网", "点击导线高亮追踪同网络信号与跨页连接",
                    MacSemanticTint::Amber, MacIconId::HighlightNet);
        tryDrawTool(ActionId::SchAnnotate, "编号", "单击无弹窗静默补全 (?) 位号 (Alt+A) · 下拉按页码×100 重排或打开完整编号设置",
                    MacSemanticTint::Teal, MacIconId::Annotate, true, ActionId::SchAnnotateMenu);
        tryDrawTool(ActionId::SchUpdateSym, compactLbl ? "更新" : "更新器件", "一键从库刷新器件符号与信息 · 下拉快速换封装、分配封装与编辑属性表",
                    MacSemanticTint::Blue, MacIconId::Refresh, true, ActionId::SchUpdateSymMenu);
        tryDrawTool(ActionId::SchFind, "查找", "查找与替换器件/文本 (Ctrl+H) · 下拉打开左侧全局网络查找",
                    MacSemanticTint::Blue, MacIconId::SearchSpotlight, true, ActionId::SchFindMenu);
        tryDrawTool(ActionId::SchCrosshair, "大十字", "一键切换全局大十字 / 标准小十字光标 · 下拉含 45° 斜十字",
                    MacSemanticTint::None, MacIconId::CrossProbe, true, ActionId::SchCrosshairMenu);
        tryDrawTool(ActionId::SchZoomFit, compactLbl ? "全图" : "适配全图", "一键缩放适配整张原理图图纸 (Home)",
                    MacSemanticTint::Blue, MacIconId::ZoomFit);
        {
            const std::string pLbl = m_ctx.page_label.empty() ? "A4" : m_ctx.page_label;
            const std::string pTip = std::string("快捷切换原理图图幅尺寸 (A4/A3/A2/A1/A0/自定义)、按器件自动适配与页边界保护")
                                     + (m_ctx.page_protect ? " · 页保护已开启" : " · 页保护已关闭");
            tryDrawTool(ActionId::SchPageSize, pLbl.c_str(), pTip.c_str(),
                        m_ctx.page_protect ? MacSemanticTint::Green : MacSemanticTint::None,
                        MacIconId::DocumentSheet, true);
        }
        tryDrawTool(ActionId::SchCalculator, compactLbl ? "计算" : "计算器", "硬件工程计算器 (RC/晶振/分压/并联/滤波/DC-DC FB/阻抗/单位换算)",
                    MacSemanticTint::Blue, MacIconId::MeasureRuler);
        tryDrawTool(ActionId::SchSimulate, "仿真", "打开 SPICE 电路仿真器",
                    MacSemanticTint::Amber, MacIconId::HighlightNet, false, ActionId::None, true);
    }
    else
    {
        tryDrawTool(ActionId::PcbPlaceFootprint, compactLbl ? "封装" : "封装 O", "在当前板卡放置 PCB 封装 (A / O)",
                    MacSemanticTint::Green, MacIconId::PlaceComponent);
        tryDrawTool(ActionId::PcbRouteTrack, compactLbl ? "布线" : "布线 X", "交互推挤布线 (X) · 下拉含差分对/扇出/泪滴/参数",
                    MacSemanticTint::Blue, MacIconId::RouteTrack, true, ActionId::PcbRouteMenu);
        tryDrawTool(ActionId::PcbTuneMeander, compactLbl ? "蛇形" : "蛇形 7", "单线蛇形等长调谐 (7) · 右侧属性栏实时设规则 · 下拉含差分等长 (8) 与组内去偏 (9)",
                    MacSemanticTint::Amber, MacIconId::MeasureRuler, true, ActionId::PcbTuneMeanderMenu);
        tryDrawTool(ActionId::PcbVia, "过孔", "放置过孔 · 下拉含快速过孔阵列 (Ctrl+T) 与盲埋孔设置",
                    MacSemanticTint::Blue, MacIconId::PlaceVia, true, ActionId::PcbViaMenu);
        tryDrawTool(ActionId::PcbZoneFill, compactLbl ? "覆铜" : "覆铜 B", "一键重灌全板覆铜 (B) · 下拉画动态铜皮/禁布区",
                    MacSemanticTint::Copper, MacIconId::CopperZone, true, ActionId::PcbZoneMenu);
        tryDrawTool(ActionId::PcbEdgeMenu, compactLbl ? "图形" : "板框/图形", "默认在 Edge.Cuts 层绘制板框外轮廓、矩形/多边形挖槽与圆形孔 · 下拉含当前层图形与 DXF 导入",
                    MacSemanticTint::None, MacIconId::GraphicShapes, true);
        tryDrawTool(ActionId::PcbPlaceText, "文本", "无弹窗在当前活动层放置文本，右侧属性栏实时编辑内容与切换图层 · 下拉含丝印层文本 (Alt+T) 与 PCB 说明文本 (Alt+Shift+T)",
                    MacSemanticTint::None, MacIconId::TextLabel, true, ActionId::PcbPlaceTextMenu);
        tryDrawTool(ActionId::PcbPlaceDimension, "尺寸", "放置线性尺寸标注（选中后可在右侧属性栏调整单位/精度/字高）· 下拉含正交/径向/引线标注",
                    MacSemanticTint::Amber, MacIconId::MeasureRuler, true, ActionId::PcbPlaceDimensionMenu);
        tryDrawTool(ActionId::PcbAlignMenu, compactLbl ? "对齐" : "对齐/排列", "器件与过孔左/右/顶/底对齐、水平/垂直等距分布、精确坐标移动、阵列与带网络特殊粘贴",
                    MacSemanticTint::Blue, MacIconId::AlignLeft, true);
        tryDrawTool(ActionId::PcbModularMenu, compactLbl ? "模块" : "模块化", "模块化布局：同板多通道自动匹配一键复用、跨工程模块库 (.lxmod.json)、按功能一键分块与整块旋转/翻面/锁定",
                    MacSemanticTint::Violet, MacIconId::PartsDb, true);
        drawDiv();
        tryDrawTool(ActionId::PcbMeasureRuler, compactLbl ? "测量" : "测量尺", "交互精确测量焊盘/过孔/器件中心间距、dx/dy 与角度（右侧属性栏可选抓取中心）",
                    MacSemanticTint::Amber, MacIconId::MeasureRuler);
        tryDrawTool(ActionId::PcbHighlightNet, compactLbl ? "高亮" : "高亮网", "高亮选中网络全板走线与焊盘飞线",
                    MacSemanticTint::Teal, MacIconId::HighlightNet);
        tryDrawTool(ActionId::PcbHighContrast, compactLbl ? "单层" : "单层专注", "高对比度弱化非当前活动层背景走线",
                    MacSemanticTint::None, MacIconId::HighContrast);
        tryDrawTool(ActionId::PcbCrosshair, "大十字", "一键切换全局大十字 / 标准小十字光标 · 下拉含 45° 斜十字",
                    MacSemanticTint::None, MacIconId::CrossProbe, true, ActionId::PcbCrosshairMenu);
        tryDrawTool(ActionId::PcbZoomFit, compactLbl ? "全图" : "适配全图", "一键缩放适配整块 PCB 电路板 (Home)",
                    MacSemanticTint::Blue, MacIconId::ZoomFit);
        {
            const std::string pLbl = m_ctx.page_label.empty() ? "A4" : m_ctx.page_label;
            const std::string pTip =
                std::string("快捷切换 PCB 图幅尺寸 (A4~A0/自定义)、按板卡自动适配防压框与图框显隐")
                + (m_ctx.page_warn ? " · ⚠ 当前板卡压住标题栏或超出图幅"
                                   : (m_ctx.show_frame ? " · 图框已显示" : " · 图框已隐藏"));
            const MacSemanticTint pTint = m_ctx.page_warn
                                              ? MacSemanticTint::Amber
                                              : (m_ctx.show_frame ? MacSemanticTint::Green : MacSemanticTint::None);
            tryDrawTool(ActionId::PcbPageSize, pLbl.c_str(), pTip.c_str(),
                        pTint, MacIconId::DocumentSheet, true);
        }
        tryDrawTool(ActionId::PcbRatsnest, "飞线", "显示 / 隐藏未连接信号网络飞线",
                    MacSemanticTint::None, MacIconId::Ratsnest);
        tryDrawTool(ActionId::PcbFlipBoard, "翻面", "正 / 反面透视翻转浏览电路板底层布局",
                    MacSemanticTint::None, MacIconId::FlipBoard);
        tryDrawTool(ActionId::PcbView3D, compactLbl ? "3D" : "3D 预览", "打开 3D PCB 装配视图 (Alt+3) · 下拉导出整板 STEP / DXF / 位号图 PDF",
                    MacSemanticTint::Green, MacIconId::View3D, true, ActionId::PcbView3DMenu);
        drawDiv();
        tryDrawTool(ActionId::PcbCalculator, compactLbl ? "计算" : "计算器", "硬件工程计算器 (PCB 阻抗/载流/滤波/DC-DC/单位换算)",
                    MacSemanticTint::Blue, MacIconId::MeasureRuler);
        tryDrawTool(ActionId::PcbSimulate, "仿真", "多物理场仿真 (SI 信号完整性 / PI 压降 / 热场 / RF 天线)",
                    MacSemanticTint::Violet, MacIconId::HighlightNet, false, ActionId::None, true);
    }

    if (!m_overflowTools.empty() && leftX + overflowPillW <= maxLeftStop + FromDIP(2))
    {
        drawPill(leftX, overflowPillW, ActionId::ToolsOverflow, wxString::FromUTF8("»"),
                 wxString::FromUTF8("展开被窄屏折叠的常用工具（编号/更新器件/查找/计算器/仿真等）"),
                 MacSemanticTint::Blue, MacIconId::None, false);
    }
        }
    }

    if (rendered && !textRuns.empty())
    {
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (const auto& run : textRuns)
        {
            dc.SetFont(run.font);
            dc.SetTextForeground(run.color);
            dc.DrawText(run.text, run.x, run.y);
        }
    }

    dc.SelectObject(wxNullBitmap);
    if (!rendered)
    {
        m_paintCacheValid = false;
        return;
    }
    m_paintCacheSize         = sz;
    m_paintCacheTheme        = themeMode;
    m_paintCacheDpi100       = dpi100;
    m_paintCacheHover        = m_hovered;
    m_paintCachePress        = m_pressed;
    m_paintCacheFilterActive  = filterActiveNow;
    m_paintCachePassivePkgIdx = m_quickPassivePkgIdx;
    m_paintCacheShuttleSc     = shuttleScNow;
    m_paintCacheDragSc        = dragScNow;
    m_paintCacheLiveState     = m_liveState;
    m_paintCacheZones        = m_hitZones;
    m_paintCacheOverflow = m_overflowTools;
    m_paintCacheValid    = true;
    paintDc.DrawBitmap(m_paintCacheBmp, 0, 0, false);
}

}  // namespace lixteen::wb
