#include "kicad_wb/lixteen_dock_ux_controller.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/popupwin.h>
#include <wx/textctrl.h>
#include <wx/utils.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <dwmapi.h>
#elif defined(__WXOSX__)
#include "kicad_wb/lixteen_macos_embed.h"
#endif

#include <algorithm>
#include <cmath>
#include <memory>

namespace lixteen::wb
{

namespace
{

void ConfigureClickThroughOverlayHwnd(wxWindow* aWin, bool aRoundedCorners, unsigned char aAlpha = 255)
{
#ifdef __WXMSW__
    if (!aWin)
    {
        return;
    }
    HWND hwnd = static_cast<HWND>(aWin->GetHWND());
    if (!hwnd)
    {
        return;
    }
    LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex |= (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    ::SetLayeredWindowAttributes(hwnd, 0, aAlpha, LWA_ALPHA);
    if (aRoundedCorners)
    {
        const DWM_WINDOW_CORNER_PREFERENCE roundPref = DWMWCP_ROUND;
        ::DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */,
                                &roundPref, sizeof(roundPref));
    }
#elif defined(__WXOSX__)
    LixteenMacConfigureClickThroughOverlayWindow(aWin, aRoundedCorners, aAlpha);
#else
    (void)aWin;
    (void)aRoundedCorners;
    (void)aAlpha;
#endif
}

void MoveOverlayFast(wxWindow* aWin, int aX, int aY, int aW = -1, int aH = -1, bool aShow = false)
{
    if (!aWin)
    {
        return;
    }
#ifdef __WXMSW__
    if (HWND hwnd = static_cast<HWND>(aWin->GetHWND()))
    {
        UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        if (aW < 0 || aH < 0)
        {
            flags |= SWP_NOSIZE;
        }
        if (aShow)
        {
            flags |= SWP_SHOWWINDOW;
        }
        ::SetWindowPos(hwnd, HWND_TOP, aX, aY, std::max(1, aW), std::max(1, aH), flags);
        return;
    }
#endif
    if (aW > 0 && aH > 0)
    {
        aWin->SetSize(aX, aY, aW, aH);
    }
    else
    {
        aWin->Move(aX, aY);
    }
    if (aShow && !aWin->IsShown())
    {
        aWin->Show();
    }
}

void HideOverlayFast(wxWindow* aWin)
{
    if (!aWin)
    {
        return;
    }
#ifdef __WXMSW__
    if (HWND hwnd = static_cast<HWND>(aWin->GetHWND()))
    {
        ::ShowWindow(hwnd, SW_HIDE);
        return;
    }
#endif
    if (aWin->IsShown())
    {
        aWin->Hide();
    }
}

}  // namespace

// ============================================================================
// Lightweight 60fps Click-Through Overlay Popups
// ============================================================================

class LixteenDockUxController::WidthBadgePopup final : public wxPopupWindow
{
public:
    explicit WidthBadgePopup(wxWindow* aParent) :
            wxPopupWindow(aParent, wxBORDER_NONE)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetSize(FromDIP(wxSize(120, 26)));
        ConfigureClickThroughOverlayHwnd(this, true, 242);
        Bind(wxEVT_PAINT, &WidthBadgePopup::onPaint, this);
    }

    void UpdateBadge(const wxPoint& aScreenPt, const wxString& aText)
    {
        const bool textChanged = (aText != m_text);
        m_text                 = aText;

        wxInfoDC dc(this);
        const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5);
        dc.SetFont(f);
        int tw = 0, th = 0;
        dc.GetTextExtent(m_text, &tw, &th);
        const int w = std::max(FromDIP(64), tw + FromDIP(18));
        const int h = std::max(FromDIP(24), th + FromDIP(8));

        int x = aScreenPt.x + FromDIP(14);
        int y = aScreenPt.y - h / 2;
        if (int dIdx = wxDisplay::GetFromPoint(aScreenPt); dIdx != wxNOT_FOUND)
        {
            const wxRect work = wxDisplay(static_cast<unsigned>(dIdx)).GetClientArea();
            if (x + w > work.GetRight() - 4)
            {
                x = aScreenPt.x - w - FromDIP(14);
            }
            y = std::clamp(y, work.GetTop() + 4, work.GetBottom() - h - 4);
        }

        const bool sizeChanged = (GetSize().x != w || GetSize().y != h);
        MoveOverlayFast(this, x, y, w, h, true);
        if (textChanged || sizeChanged)
        {
            Refresh(false);
            Update();
        }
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
        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        const bool               dark = (mode == LIXTEEN_THEME_MODE::DARK);
        const wxColour bg = dark ? wxColour(238, 242, 248) : wxColour(28, 34, 46);
        const wxColour fg = dark ? wxColour(18, 22, 28) : wxColour(255, 255, 255);
        dc.SetBackground(wxBrush(bg));
        dc.Clear();

        const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5);
        dc.SetFont(f);
        dc.SetTextForeground(fg);
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        int tw = 0, th = 0;
        dc.GetTextExtent(m_text, &tw, &th);
        dc.DrawText(m_text, (sz.x - tw) / 2, (sz.y - th) / 2);
    }

    wxString m_text;
};

class LixteenDockUxController::DropPreviewPopup final : public wxPopupWindow
{
public:
    explicit DropPreviewPopup(wxWindow* aParent) :
            wxPopupWindow(aParent, wxBORDER_NONE)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetSize(FromDIP(wxSize(160, 160)));
        ConfigureClickThroughOverlayHwnd(this, true, 78);
        Bind(wxEVT_PAINT, &DropPreviewPopup::onPaint, this);
    }

    void ShowAtRect(const wxRect& aScreenRect)
    {
        if (aScreenRect.width < 12 || aScreenRect.height < 12)
        {
            HideOverlayFast(this);
            return;
        }
        const bool changed = (aScreenRect != m_lastRect);
        m_lastRect         = aScreenRect;
        MoveOverlayFast(this, aScreenRect.x, aScreenRect.y, aScreenRect.width, aScreenRect.height, true);
        if (changed)
        {
            Refresh(false);
            Update();
        }
    }

    void ClearCache() { m_lastRect = wxRect(); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }
        const wxColour fill(0, 113, 227);
        const wxColour rim(0, 92, 198);
        dc.SetBrush(wxBrush(fill));
        dc.SetPen(wxPen(rim, 3));
        dc.DrawRectangle(0, 0, sz.x, sz.y);
    }

    wxRect m_lastRect;
};

class LixteenDockUxController::CompassPopup final : public wxPopupWindow
{
public:
    explicit CompassPopup(wxWindow* aParent) :
            wxPopupWindow(aParent, wxBORDER_NONE)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetSize(FromDIP(wxSize(236, 76)));
        ConfigureClickThroughOverlayHwnd(this, true, 244);
        Bind(wxEVT_PAINT, &CompassPopup::onPaint, this);
    }

    void PositionCenteredIn(const wxRect& aStageScreenRect, int aHotZone)
    {
        const int w = FromDIP(236);
        const int h = FromDIP(76);
        const int x = aStageScreenRect.x + (aStageScreenRect.width - w) / 2;
        const int y = aStageScreenRect.y + (aStageScreenRect.height - h) / 2;
        const bool hotChanged = (aHotZone != m_hotZone);
        m_hotZone             = aHotZone;
        m_screenRect          = wxRect(x, y, w, h);
        MoveOverlayFast(this, x, y, w, h, true);
        if (hotChanged || !m_drawnOnce)
        {
            m_drawnOnce = true;
            Refresh(false);
            Update();
        }
    }

    // Returns 0=LeftSingleTab, 1=Float, 2=Right, or -1 if outside
    int HitTestZoneScreen(const wxPoint& aScreenPt) const
    {
        if (m_screenRect.IsEmpty())
        {
            return -1;
        }
        const wxRect inflated = wxRect(m_screenRect).Inflate(FromDIP(6));
        if (!inflated.Contains(aScreenPt))
        {
            return -1;
        }
        const int relX = aScreenPt.x - m_screenRect.x;
        const int third = std::max(1, m_screenRect.width / 3);
        return std::clamp(relX / third, 0, 2);
    }

    void ResetDrawn() { m_drawnOnce = false; m_hotZone = -1; }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.cardBg));
        dc.Clear();

        struct BtnRun { wxString arrow; wxString label; int cx; int cyTop; int cyBot; wxColour fg; };
        std::vector<BtnRun> runs;
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
            if (!gc)
            {
                return;
            }
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            // Outer hairline frame
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
            gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(12));

            const int pad = FromDIP(8);
            const int gap = FromDIP(8);
            const int bw  = std::max(FromDIP(50), (sz.x - pad * 2 - gap * 2) / 3);
            const int bh  = std::max(FromDIP(42), sz.y - pad * 2);

            static const char* kLabels[3] = {"左单栏", "浮动", "右侧"};

            for (int i = 0; i < 3; ++i)
            {
                const int  bx  = pad + i * (bw + gap);
                const int  by  = pad;
                const bool hot = (i == m_hotZone);

                const wxColour fill = hot ? pal.accent : pal.pillSlotBg;
                const wxColour rim  = hot ? pal.accent : pal.hairline;
                const wxColour fg   = hot ? *wxWHITE : pal.textPrimary;

                gc->SetBrush(gc->CreateBrush(wxBrush(fill)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rim, 1.0)));
                gc->DrawRoundedRectangle(bx, by, bw, bh, FromDIP(9));

                // Draw crisp vector glyphs (zero Unicode font fallback tofu!)
                const double icx = bx + bw * 0.5;
                const double icy = by + FromDIP(18);
                const double strokeW = std::max(1.3, FromDIP(14) / 10.0);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, strokeW).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                gc->SetBrush(*wxTRANSPARENT_BRUSH);

                if (i == 0)
                {
                    // Left single-column dock icon: frame + left bar + left arrow
                    const double fw = FromDIP(18);
                    const double fh = FromDIP(13);
                    const double fx = icx - fw * 0.5;
                    const double fy = icy - fh * 0.5;
                    gc->DrawRoundedRectangle(fx, fy, fw, fh, FromDIP(2));
                    const wxColour barFill(fg.Red(), fg.Green(), fg.Blue(), hot ? 230 : 195);
                    gc->SetBrush(gc->CreateBrush(wxBrush(barFill)));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(fx + FromDIP(2), fy + FromDIP(2), FromDIP(4), fh - FromDIP(4), 1.0);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, strokeW).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                    const double ax0 = fx + FromDIP(15);
                    const double ax1 = fx + FromDIP(9);
                    gc->StrokeLine(ax0, icy, ax1, icy);
                    gc->StrokeLine(ax1 + FromDIP(2.5), icy - FromDIP(2.5), ax1, icy);
                    gc->StrokeLine(ax1 + FromDIP(2.5), icy + FromDIP(2.5), ax1, icy);
                }
                else if (i == 1)
                {
                    // Overlapping floating window icon (2 crisp offset rounded cards)
                    const double w1 = FromDIP(12);
                    const double h1 = FromDIP(9);
                    const double bx1 = icx - FromDIP(8);
                    const double by1 = icy - FromDIP(6);
                    gc->DrawRoundedRectangle(bx1, by1, w1, h1, FromDIP(2));
                    const double bx2 = icx - FromDIP(4);
                    const double by2 = icy - FromDIP(2);
                    gc->SetBrush(gc->CreateBrush(wxBrush(fill)));
                    gc->DrawRoundedRectangle(bx2, by2, w1, h1, FromDIP(2));
                    gc->StrokeLine(bx2 + FromDIP(1.5), by2 + FromDIP(3), bx2 + w1 - FromDIP(1.5), by2 + FromDIP(3));
                }
                else
                {
                    // Right stacked dock icon: frame + right bar + right arrow
                    const double fw = FromDIP(18);
                    const double fh = FromDIP(13);
                    const double fx = icx - fw * 0.5;
                    const double fy = icy - fh * 0.5;
                    gc->DrawRoundedRectangle(fx, fy, fw, fh, FromDIP(2));
                    const wxColour barFill(fg.Red(), fg.Green(), fg.Blue(), hot ? 230 : 195);
                    gc->SetBrush(gc->CreateBrush(wxBrush(barFill)));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(fx + fw - FromDIP(6), fy + FromDIP(2), FromDIP(4), fh - FromDIP(4), 1.0);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, strokeW).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                    const double ax0 = fx + FromDIP(3);
                    const double ax1 = fx + FromDIP(9);
                    gc->StrokeLine(ax0, icy, ax1, icy);
                    gc->StrokeLine(ax1 - FromDIP(2.5), icy - FromDIP(2.5), ax1, icy);
                    gc->StrokeLine(ax1 - FromDIP(2.5), icy + FromDIP(2.5), ax1, icy);
                }

                runs.push_back({wxEmptyString,
                                wxString::FromUTF8(kLabels[i]),
                                bx + bw / 2,
                                by + FromDIP(9),
                                by + bh - FromDIP(22),
                                fg});
            }
        }

        const wxFont lblF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.5);
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (const auto& r : runs)
        {
            dc.SetTextForeground(r.fg);
            int lw = 0, lh = 0;
            dc.SetFont(lblF);
            dc.GetTextExtent(r.label, &lw, &lh);
            dc.DrawText(r.label, r.cx - lw / 2, r.cyBot);
        }
    }

    int    m_hotZone   = -1;
    bool   m_drawnOnce = false;
    wxRect m_screenRect;
};

class LixteenDockUxController::DragGhostPopup final : public wxPopupWindow
{
public:
    explicit DragGhostPopup(wxWindow* aParent) :
            wxPopupWindow(aParent, wxBORDER_NONE)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetSize(FromDIP(wxSize(220, 32)));
        ConfigureClickThroughOverlayHwnd(this, true, 245);
        Bind(wxEVT_PAINT, &DragGhostPopup::onPaint, this);
    }

    void UpdateGhost(const wxPoint& aScreenPt, const wxString& aTitle, const wxString& aTargetLabel)
    {
        const bool textChanged = (aTitle != m_title || aTargetLabel != m_targetLabel);
        m_title                = aTitle;
        m_targetLabel          = aTargetLabel;

        wxInfoDC dc(this);
        const wxFont titleF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0);
        const wxFont pillF  = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.0);
        int tw = 0, th = 0, pw = 0, ph = 0;
        dc.SetFont(titleF);
        dc.GetTextExtent(m_title, &tw, &th);
        dc.SetFont(pillF);
        dc.GetTextExtent(m_targetLabel, &pw, &ph);

        const int w = std::clamp(FromDIP(26) + tw + FromDIP(12) + pw + FromDIP(22),
                                 FromDIP(140), FromDIP(460));
        const int h = std::max(FromDIP(30), std::max(th, ph) + FromDIP(12));

        int x = aScreenPt.x + FromDIP(14);
        int y = aScreenPt.y + FromDIP(16);
        if (int dIdx = wxDisplay::GetFromPoint(aScreenPt); dIdx != wxNOT_FOUND)
        {
            const wxRect work = wxDisplay(static_cast<unsigned>(dIdx)).GetClientArea();
            if (x + w > work.GetRight() - 4)
            {
                x = std::max(work.GetLeft() + 4, aScreenPt.x - w - FromDIP(10));
            }
            if (y + h > work.GetBottom() - 4)
            {
                y = std::max(work.GetTop() + 4, aScreenPt.y - h - FromDIP(10));
            }
        }

        const bool sizeChanged = (GetSize().x != w || GetSize().y != h);
        MoveOverlayFast(this, x, y, w, h, true);
        if (textChanged || sizeChanged)
        {
            Refresh(false);
            Update();
        }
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
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.cardBg));
        dc.Clear();

        const wxFont titleF = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0);
        const wxFont pillF  = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.0);
        int tw = 0, th = 0, pw = 0, ph = 0;
        dc.SetFont(titleF);
        dc.GetTextExtent(m_title, &tw, &th);
        dc.SetFont(pillF);
        dc.GetTextExtent(m_targetLabel, &pw, &ph);

        const int titleX = FromDIP(14);
        const int pillX  = titleX + tw + FromDIP(8);
        const int pillW  = std::max(1, sz.x - pillX - FromDIP(8));
        const int pillH  = std::max(FromDIP(18), ph + FromDIP(6));
        const int pillY  = (sz.y - pillH) / 2;

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(*wxTRANSPARENT_BRUSH);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(8));

                if (!m_targetLabel.IsEmpty() && pillW > FromDIP(20))
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentSoftBg)));
                    gc->DrawRoundedRectangle(pillX, pillY, pillW, pillH, pillH * 0.5);
                }
            }
        }

        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(titleF);
        dc.SetTextForeground(pal.textPrimary);
        dc.DrawText(m_title, titleX, (sz.y - th) / 2);

        if (!m_targetLabel.IsEmpty() && pillW > FromDIP(20))
        {
            dc.SetFont(pillF);
            dc.SetTextForeground(pal.accentSoftFg);
            dc.DrawText(m_targetLabel, pillX + std::max(FromDIP(6), (pillW - pw) / 2),
                        pillY + (pillH - ph) / 2);
        }
    }

    wxString m_title;
    wxString m_targetLabel;
};

// ============================================================================
// LixteenDockUxController
// ============================================================================

LixteenDockUxController::LixteenDockUxController(LIXTEEN_WORKBENCH_HOST* aHost,
                                                 wxWindow* aWorkbenchFrame) :
        m_host(aHost),
        m_workbenchFrame(aWorkbenchFrame)
{
    wxEvtHandler::AddFilter(this);
}

LixteenDockUxController::~LixteenDockUxController()
{
    CancelActiveInteractions();
    destroyOverlays();
    wxEvtHandler::RemoveFilter(this);
}

void LixteenDockUxController::RegisterManagedAui(wxWindow* aWindow,
                                                 wxAuiManager* aAui,
                                                 const std::string& aKeyPrefix)
{
    if (!aWindow || !aAui)
    {
        return;
    }
    for (auto& t : m_targets)
    {
        if (t.window == aWindow)
        {
            t.aui    = aAui;
            t.prefix = aKeyPrefix;
            SyncAllStackedOrders();
            return;
        }
    }
    m_targets.push_back({aWindow, aAui, aKeyPrefix});
    aWindow->Bind(wxEVT_SIZE, [this](wxSizeEvent& aEvt) {
        invalidateSashCache();
        aEvt.Skip();
    });
    aWindow->Bind(wxEVT_MOVE, [this](wxMoveEvent& aEvt) {
        invalidateSashCache();
        aEvt.Skip();
    });
    aWindow->Bind(wxEVT_AUI_RENDER, [this](wxAuiManagerEvent& aEvt) {
        invalidateSashCache();
        aEvt.Skip();
    });
    invalidateSashCache();
    SyncAllStackedOrders();
}

void LixteenDockUxController::UnregisterManagedAui(wxWindow* aWindow)
{
    if (!aWindow)
    {
        return;
    }
    if (m_sashTarget && m_sashTarget->window == aWindow)
    {
        CancelActiveInteractions();
    }
    if (m_dragTarget && m_dragTarget->window == aWindow)
    {
        CancelActiveInteractions();
    }
    if (m_hotSashWin == aWindow)
    {
        m_hotSashWin  = nullptr;
        m_hotSashRect = wxRect();
    }
    if (m_hotCapWin == aWindow)
    {
        m_hotCapWin = nullptr;
        m_hotCapPane.Clear();
        m_hotCapBtn = 0;
    }
    m_targets.erase(
        std::remove_if(m_targets.begin(), m_targets.end(),
                       [aWindow](const ManagedTarget& aT) { return aT.window == aWindow; }),
        m_targets.end());
    invalidateSashCache();
}

void LixteenDockUxController::rebuildSashCacheIfNeeded()
{
    const auto now = std::chrono::steady_clock::now();
    if (!m_sashCacheDirty &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - m_sashCacheBuiltAt).count() < 2000)
    {
        return;
    }
    m_sashCacheDirty   = false;
    m_sashCacheBuiltAt = now;
    m_cachedSashStrips.clear();
    m_cachedSashUnionScreen = wxRect();

    for (const auto& t : m_targets)
    {
        if (!t.window || !t.aui || !t.window->IsShownOnScreen())
        {
            continue;
        }
        wxAuiDockArt* art = t.aui->GetArtProvider();
        const int capH  = art ? art->GetMetric(wxAUI_DOCKART_CAPTION_SIZE) : t.window->FromDIP(32);
        const int sashW = std::max(t.window->FromDIP(6),
                                   art ? art->GetMetric(wxAUI_DOCKART_SASH_SIZE) : 6);
        const int slop  = t.window->FromDIP(4);
        const wxPoint orgScr = t.window->ClientToScreen(wxPoint(0, 0));

        auto addStrip = [&](const wxRect& aClientHitRect)
        {
            wxRect scrRect(aClientHitRect.x + orgScr.x, aClientHitRect.y + orgScr.y,
                           aClientHitRect.width, aClientHitRect.height);
            if (scrRect.width <= 0 || scrRect.height <= 0)
                return;
            m_cachedSashStrips.push_back({t.window, scrRect});
            if (m_cachedSashUnionScreen.IsEmpty())
                m_cachedSashUnionScreen = scrRect;
            else
                m_cachedSashUnionScreen.Union(scrRect);
        };

        std::vector<wxRect> rightRects;
        for (size_t i = 0; i < t.aui->GetAllPanes().GetCount(); ++i)
        {
            const wxAuiPaneInfo& p = t.aui->GetAllPanes().Item(i);
            if (!p.IsOk() || !p.IsShown() || !p.IsDocked() || p.IsToolbar() || p.IsFixed() || !p.window)
            {
                continue;
            }
            const wxRect wr    = p.window->GetRect();
            const int    topY  = wr.y - (p.HasCaption() ? capH : 0);
            const int    fullH = wr.height + (p.HasCaption() ? capH : 0);
            if (p.dock_direction == wxAUI_DOCK_LEFT)
            {
                wxRect r(wr.GetRight() + 1, topY, sashW, fullH);
                r.Inflate(slop, 0);
                addStrip(r);
            }
            else if (p.dock_direction == wxAUI_DOCK_RIGHT)
            {
                wxRect r(wr.x - sashW, topY, sashW, fullH);
                r.Inflate(slop, 0);
                addStrip(r);
                rightRects.emplace_back(wr.x, topY, wr.width, fullH);
            }
        }
        if (rightRects.size() >= 2)
        {
            std::sort(rightRects.begin(), rightRects.end(),
                      [](const wxRect& a, const wxRect& b) { return a.y < b.y; });
            for (size_t i = 0; i + 1 < rightRects.size(); ++i)
            {
                const int gapY = rightRects[i].GetBottom() + 1;
                const int gapH = std::max(sashW, rightRects[i + 1].y - gapY);
                wxRect    r(rightRects[i].x, gapY, rightRects[i].width, gapH);
                r.Inflate(0, slop);
                addStrip(r);
            }
        }
    }
}

void LixteenDockUxController::SyncAllStackedOrders()
{
    invalidateSashCache();
    for (auto& t : m_targets)
    {
        if (!t.window || !t.aui)
        {
            continue;
        }
        auto* art = dynamic_cast<LixteenAuiDockArt*>(t.aui->GetArtProvider());
        if (!art)
        {
            continue;
        }

        // Collect visible docked Right-side panes ordered top-to-bottom (by Y / dock_pos)
        struct PaneOrd { wxString name; int layer; int row; int pos; int y; };
        std::vector<PaneOrd> rightList;
        for (size_t i = 0; i < t.aui->GetAllPanes().GetCount(); ++i)
        {
            const wxAuiPaneInfo& p = t.aui->GetAllPanes().Item(i);
            if (!p.IsOk() || !p.IsShown() || !p.IsDocked() || p.IsToolbar() || !p.HasCaption() || !p.window)
            {
                continue;
            }
            if (p.dock_direction == wxAUI_DOCK_RIGHT)
            {
                rightList.push_back({p.name, p.dock_layer, p.dock_row, p.dock_pos, p.window->GetPosition().y});
            }
        }
        std::sort(rightList.begin(), rightList.end(), [](const PaneOrd& a, const PaneOrd& b)
        {
            if (a.layer != b.layer) return a.layer < b.layer;
            if (a.row != b.row) return a.row < b.row;
            if (a.pos != b.pos) return a.pos < b.pos;
            return a.y < b.y;
        });

        std::vector<wxString> ordered;
        ordered.reserve(rightList.size());
        for (const auto& r : rightList)
        {
            ordered.push_back(r.name);
        }
        art->SetStackedOrder(ordered);
    }
}

void LixteenDockUxController::CancelActiveInteractions()
{
    if (m_sashDragging)
    {
        if (m_sashTarget && m_sashTarget->window && m_sashTarget->window->HasCapture())
        {
            m_sashTarget->window->ReleaseMouse();
            m_sashTarget->window->SetCursor(wxNullCursor);
        }
        m_sashDragging = false;
        m_sashTarget   = nullptr;
        hideWidthPill();
        if (m_host)
        {
            m_host->SetLiveSashResizing(false);
        }
    }
    if (m_panePressPending || m_paneDragging)
    {
        if (m_dragTarget && m_dragTarget->window && m_dragTarget->window->HasCapture())
        {
            m_dragTarget->window->ReleaseMouse();
            m_dragTarget->window->SetCursor(wxNullCursor);
        }
        m_panePressPending = false;
        m_paneDragging     = false;
        m_dragTarget       = nullptr;
        hideDragOverlays();
    }
}

void LixteenDockUxController::ensureOverlaysCreated()
{
    if (!m_workbenchFrame)
    {
        return;
    }
    if (!m_widthPill)
    {
        m_widthPill = new WidthBadgePopup(m_workbenchFrame);
    }
    if (!m_dropPreview)
    {
        m_dropPreview = new DropPreviewPopup(m_workbenchFrame);
    }
    if (!m_compassPopup)
    {
        m_compassPopup = new CompassPopup(m_workbenchFrame);
    }
    if (!m_dragGhost)
    {
        m_dragGhost = new DragGhostPopup(m_workbenchFrame);
    }
}

void LixteenDockUxController::destroyOverlays()
{
    auto killPopup = [](auto*& aPtr)
    {
        if (aPtr)
        {
            HideOverlayFast(aPtr);
            aPtr->Destroy();
            aPtr = nullptr;
        }
    };
    killPopup(m_widthPill);
    killPopup(m_dropPreview);
    killPopup(m_compassPopup);
    killPopup(m_dragGhost);
}

void LixteenDockUxController::showWidthPill(const wxPoint& aScreenPt, int aPx, bool aSnappedDefault)
{
    ensureOverlaysCreated();
    if (!m_widthPill)
    {
        return;
    }
    const wxString txt = aSnappedDefault
                             ? wxString::Format(wxString::FromUTF8("%d px · 默认宽"), aPx)
                             : wxString::Format(wxS("%d px"), aPx);
    m_widthPill->UpdateBadge(aScreenPt, txt);
}

void LixteenDockUxController::showHeightPill(const wxPoint& aScreenPt, int aTopH, int aBotH)
{
    ensureOverlaysCreated();
    if (!m_widthPill)
    {
        return;
    }
    const wxString txt = wxString::Format(wxString::FromUTF8("上 %d px  /  下 %d px"), aTopH, aBotH);
    m_widthPill->UpdateBadge(aScreenPt, txt);
}

void LixteenDockUxController::hideWidthPill()
{
    HideOverlayFast(m_widthPill);
}

void LixteenDockUxController::showDragOverlays(const wxPoint& aScreenPt, const DropTarget& aDrop)
{
    ensureOverlaysCreated();
    if (!m_workbenchFrame)
    {
        return;
    }
    const wxRect stageRect = m_workbenchFrame->GetScreenRect();
    if (m_dropPreview)
    {
        m_dropPreview->ShowAtRect(aDrop.screenRect);
    }
    if (m_compassPopup)
    {
        m_compassPopup->PositionCenteredIn(stageRect, aDrop.compassHot);
    }
    if (m_dragGhost)
    {
        m_dragGhost->UpdateGhost(aScreenPt, m_dragTitle, aDrop.label);
    }
}

void LixteenDockUxController::hideDragOverlays()
{
    if (m_dropPreview)
    {
        m_dropPreview->ClearCache();
        HideOverlayFast(m_dropPreview);
    }
    if (m_compassPopup)
    {
        m_compassPopup->ResetDrawn();
        HideOverlayFast(m_compassPopup);
    }
    HideOverlayFast(m_dragGhost);
}

bool LixteenDockUxController::SetDockedColumnWidthPx(wxAuiManager& aAui,
                                                     int aDockDir,
                                                     int aDockLayer,
                                                     int aDockRow,
                                                     int aWidthPx)
{
    if (aWidthPx < 60)
    {
        return false;
    }
    bool anyMatched = false;
    for (size_t i = 0; i < aAui.GetAllPanes().GetCount(); ++i)
    {
        wxAuiPaneInfo& p = aAui.GetAllPanes().Item(i);
        if (p.IsOk() && p.IsShown() && p.IsDocked() && !p.IsToolbar() &&
            p.dock_direction == aDockDir && p.dock_layer == aDockLayer && p.dock_row == aDockRow)
        {
            p.BestSize(aWidthPx, p.best_size.y);
            anyMatched = true;
        }
    }
    if (!anyMatched)
    {
        return false;
    }

    wxString       persp = aAui.SavePerspective();
    const wxString key   = wxString::Format(wxS("dock_size(%d,%d,%d)="), aDockDir, aDockLayer, aDockRow);
    const wxString val   = wxString::Format(wxS("%d"), aWidthPx);
    const size_t   pos   = persp.find(key);
    if (pos != wxString::npos)
    {
        const size_t valStart = pos + key.length();
        const size_t valEnd   = persp.find(wxS('|'), valStart);
        if (valEnd != wxString::npos)
        {
            persp.replace(valStart, valEnd - valStart, val);
        }
        else
        {
            persp.replace(valStart, persp.length() - valStart, val);
        }
    }
    else
    {
        if (!persp.empty() && persp.Last() != wxS('|'))
        {
            persp += wxS('|');
        }
        persp += key + val + wxS('|');
    }
    aAui.LoadPerspective(persp, true);
    return true;
}

void LixteenDockUxController::ShowDropOverlayPreviewForTest(const wxRect& aStageScreenRect,
                                                            const wxString& aPaneTitle,
                                                            int aCompassZone)
{
    ensureOverlaysCreated();
    m_dragTitle = aPaneTitle;
    const int w = std::min(m_workbenchFrame ? m_workbenchFrame->FromDIP(260) : 260,
                           aStageScreenRect.width / 4);
    const int topPad = m_workbenchFrame ? m_workbenchFrame->FromDIP(42) : 42;
    const int botPad = m_workbenchFrame ? m_workbenchFrame->FromDIP(42) : 42;
    const int sidePad = m_workbenchFrame ? m_workbenchFrame->FromDIP(8) : 8;
    const int prevH  = std::max(120, aStageScreenRect.height - topPad - botPad);
    wxRect prevRect;
    wxString lbl;
    if (aCompassZone == 0)
    {
        prevRect = wxRect(aStageScreenRect.x + sidePad, aStageScreenRect.y + topPad, w, prevH);
        lbl = wxString::FromUTF8("并入左侧单栏标签（工程 | 检查 | 查找 | +") + aPaneTitle + wxS("）");
    }
    else if (aCompassZone == 2)
    {
        prevRect = wxRect(aStageScreenRect.GetRight() - w - sidePad, aStageScreenRect.y + topPad, w, prevH);
        lbl = wxString::FromUTF8("停靠到右侧");
    }
    else
    {
        prevRect = wxRect(aStageScreenRect.x + aStageScreenRect.width / 2 - 140,
                          aStageScreenRect.y + aStageScreenRect.height / 2 - 120, 280, 240);
        lbl = wxString::FromUTF8("松手变为独立浮动窗口");
    }
    if (m_dropPreview)
    {
        m_dropPreview->ShowAtRect(prevRect);
    }
    if (m_compassPopup)
    {
        m_compassPopup->PositionCenteredIn(aStageScreenRect, aCompassZone);
    }
    if (m_dragGhost)
    {
        const wxPoint pt(aStageScreenRect.x + aStageScreenRect.width / 2 + 18,
                         aStageScreenRect.y + aStageScreenRect.height / 2 + 46);
        m_dragGhost->UpdateGhost(pt, aPaneTitle, lbl);
    }
}

bool LixteenDockUxController::CaptureFrameWithActiveOverlaysToPng(wxWindow* aFrame,
                                                                  const wxString& aOutPngPath) const
{
#ifdef __WXMSW__
    if (!aFrame)
    {
        return false;
    }
    HWND frameHwnd = static_cast<HWND>(aFrame->GetHWND());
    HDC  screenDc  = ::GetDC(nullptr);
    if (!frameHwnd || !screenDc)
    {
        if (screenDc)
            ::ReleaseDC(nullptr, screenDc);
        return false;
    }

    auto captureHwndRgb = [&](HWND aHwnd, RECT& aOutRect, int& aOutW, int& aOutH,
                              std::vector<uint8_t>& aOutBgra) -> bool
    {
        if (!aHwnd || !::GetWindowRect(aHwnd, &aOutRect))
            return false;
        aOutW = aOutRect.right - aOutRect.left;
        aOutH = aOutRect.bottom - aOutRect.top;
        if (aOutW <= 4 || aOutH <= 4)
            return false;
        ::RedrawWindow(aHwnd, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        HDC     memDc = ::CreateCompatibleDC(screenDc);
        HBITMAP bmp   = ::CreateCompatibleBitmap(screenDc, aOutW, aOutH);
        bool    ok    = false;
        if (memDc && bmp)
        {
            HGDIOBJ oldObj = ::SelectObject(memDc, bmp);
#ifndef PW_RENDERFULLCONTENT
            constexpr UINT PW_RENDERFULLCONTENT = 0x00000002;
#endif
            BOOL printed = ::PrintWindow(aHwnd, memDc, PW_RENDERFULLCONTENT);
            if (!printed)
                printed = ::PrintWindow(aHwnd, memDc, 0);
            ::SelectObject(memDc, oldObj);
            if (printed)
            {
                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth       = aOutW;
                bmi.bmiHeader.biHeight      = -aOutH;
                bmi.bmiHeader.biPlanes      = 1;
                bmi.bmiHeader.biBitCount    = 32;
                bmi.bmiHeader.biCompression = BI_RGB;
                aOutBgra.assign(static_cast<size_t>(aOutW) * static_cast<size_t>(aOutH) * 4u, 0);
                ok = (::GetDIBits(screenDc, bmp, 0, static_cast<UINT>(aOutH), aOutBgra.data(), &bmi, DIB_RGB_COLORS) > 0);
            }
        }
        if (bmp)
            ::DeleteObject(bmp);
        if (memDc)
            ::DeleteDC(memDc);
        return ok;
    };

    RECT                 baseRc{};
    int                  baseW = 0, baseH = 0;
    std::vector<uint8_t> baseBgra;
    const bool           baseOk = captureHwndRgb(frameHwnd, baseRc, baseW, baseH, baseBgra);
    if (!baseOk)
    {
        ::ReleaseDC(nullptr, screenDc);
        return false;
    }

    struct OvLayer { wxWindow* win; double alpha; };
    const OvLayer layers[] = {
        {m_dropPreview, 78.0 / 255.0},
        {m_compassPopup, 244.0 / 255.0},
        {m_dragGhost, 245.0 / 255.0},
    };
    for (const auto& layer : layers)
    {
        if (!layer.win)
            continue;
        HWND ovHwnd = static_cast<HWND>(layer.win->GetHWND());
        if (!ovHwnd || !::IsWindowVisible(ovHwnd))
            continue;
        RECT                 ovRc{};
        int                  ovW = 0, ovH = 0;
        std::vector<uint8_t> ovBgra;
        if (!captureHwndRgb(ovHwnd, ovRc, ovW, ovH, ovBgra))
            continue;
        const int offX = static_cast<int>(ovRc.left - baseRc.left);
        const int offY = static_cast<int>(ovRc.top - baseRc.top);
        const double a = layer.alpha;
        const double inv = 1.0 - a;
        for (int y = 0; y < ovH; ++y)
        {
            const int dy = offY + y;
            if (dy < 0 || dy >= baseH)
                continue;
            for (int x = 0; x < ovW; ++x)
            {
                const int dx = offX + x;
                if (dx < 0 || dx >= baseW)
                    continue;
                const size_t si = (static_cast<size_t>(y) * static_cast<size_t>(ovW) + static_cast<size_t>(x)) * 4u;
                const size_t di = (static_cast<size_t>(dy) * static_cast<size_t>(baseW) + static_cast<size_t>(dx)) * 4u;
                baseBgra[di + 0] = static_cast<uint8_t>(std::clamp(std::lround(ovBgra[si + 0] * a + baseBgra[di + 0] * inv), 0l, 255l));
                baseBgra[di + 1] = static_cast<uint8_t>(std::clamp(std::lround(ovBgra[si + 1] * a + baseBgra[di + 1] * inv), 0l, 255l));
                baseBgra[di + 2] = static_cast<uint8_t>(std::clamp(std::lround(ovBgra[si + 2] * a + baseBgra[di + 2] * inv), 0l, 255l));
            }
        }
    }

    ::ReleaseDC(nullptr, screenDc);

    wxImage img(baseW, baseH, false);
    if (!img.IsOk())
        return false;
    unsigned char* dst = img.GetData();
    for (int y = 0; y < baseH; ++y)
    {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(baseW);
        for (int x = 0; x < baseW; ++x)
        {
            const size_t si = (row + static_cast<size_t>(x)) * 4u;
            const size_t di = (row + static_cast<size_t>(x)) * 3u;
            dst[di + 0]     = baseBgra[si + 2];
            dst[di + 1]     = baseBgra[si + 1];
            dst[di + 2]     = baseBgra[si + 0];
        }
    }
    return img.SaveFile(aOutPngPath, wxBITMAP_TYPE_PNG);
#else
    (void)aFrame;
    (void)aOutPngPath;
    return false;
#endif
}

void LixteenDockUxController::HideDropOverlayPreviewForTest()
{
    hideDragOverlays();
}

LixteenDockUxController::ManagedTarget* LixteenDockUxController::findTargetForWindow(wxWindow* aWin)
{
    if (!aWin)
    {
        return nullptr;
    }
    for (auto& t : m_targets)
    {
        if (t.window == aWin)
        {
            return &t;
        }
    }
    return nullptr;
}

bool LixteenDockUxController::findSashForDescendant(wxWindow* aWin, const wxPoint& aScreenPt,
                                                    ManagedTarget*& aOutTarget, SashHit& aOutHit)
{
    aOutTarget = nullptr;
    aOutHit    = SashHit{};
    if (!aWin)
    {
        return false;
    }
    for (wxWindow* cur = aWin; cur; cur = cur->GetParent())
    {
        if (ManagedTarget* t = findTargetForWindow(cur))
        {
            if (t->window && t->window->IsShownOnScreen())
            {
                const wxPoint localPt = t->window->ScreenToClient(aScreenPt);
                const SashHit hit     = hitTestSash(*t, localPt);
                if (hit.valid)
                {
                    aOutTarget = t;
                    aOutHit    = hit;
                    return true;
                }
            }
        }
    }
    return false;
}

LixteenDockUxController::SashHit LixteenDockUxController::hitTestSash(
    const ManagedTarget& aTarget, const wxPoint& aClientPt) const
{
    SashHit out;
    if (!aTarget.window || !aTarget.aui)
    {
        return out;
    }
    wxAuiDockArt* art = aTarget.aui->GetArtProvider();
    const int capH  = art ? art->GetMetric(wxAUI_DOCKART_CAPTION_SIZE) : aTarget.window->FromDIP(32);
    const int sashW = std::max(aTarget.window->FromDIP(6),
                               art ? art->GetMetric(wxAUI_DOCKART_SASH_SIZE) : 6);
    const int slop  = aTarget.window->FromDIP(4);

    struct RightEntry { wxString name; std::string key; wxRect fullRect; };
    std::vector<RightEntry> rightEntries;

    for (size_t i = 0; i < aTarget.aui->GetAllPanes().GetCount(); ++i)
    {
        const wxAuiPaneInfo& p = aTarget.aui->GetAllPanes().Item(i);
        if (!p.IsOk() || !p.IsShown() || !p.IsDocked() || p.IsToolbar() || p.IsFixed() || !p.window)
        {
            continue;
        }
        const wxRect wr    = p.window->GetRect();
        const int    topY  = wr.y - (p.HasCaption() ? capH : 0);
        const int    fullH = wr.height + (p.HasCaption() ? capH : 0);

        if (p.dock_direction == wxAUI_DOCK_LEFT)
        {
            const wxRect sashRect(wr.GetRight() + 1, topY, sashW, fullH);
            wxRect hitRect = sashRect;
            hitRect.Inflate(slop, 0);
            if (hitRect.Contains(aClientPt))
            {
                out.valid      = true;
                out.vertical   = true;
                out.dockDir    = wxAUI_DOCK_LEFT;
                out.rect       = sashRect;
                out.paneName   = p.name;
                out.storageKey = m_host ? m_host->ResolveStorageKeyForPane(aTarget.aui, p.name) : std::string();
                return out;
            }
        }
        else if (p.dock_direction == wxAUI_DOCK_RIGHT)
        {
            const wxRect sashRect(wr.x - sashW, topY, sashW, fullH);
            wxRect hitRect = sashRect;
            hitRect.Inflate(slop, 0);
            if (hitRect.Contains(aClientPt))
            {
                out.valid      = true;
                out.vertical   = true;
                out.dockDir    = wxAUI_DOCK_RIGHT;
                out.rect       = sashRect;
                out.paneName   = p.name;
                out.storageKey = m_host ? m_host->ResolveStorageKeyForPane(aTarget.aui, p.name) : std::string();
                return out;
            }
            rightEntries.push_back({p.name,
                                    m_host ? m_host->ResolveStorageKeyForPane(aTarget.aui, p.name) : std::string(),
                                    wxRect(wr.x, topY, wr.width, fullH)});
        }
    }

    // Check horizontal split sash between stacked panes on the Right side
    if (rightEntries.size() >= 2)
    {
        std::sort(rightEntries.begin(), rightEntries.end(),
                  [](const RightEntry& a, const RightEntry& b) { return a.fullRect.y < b.fullRect.y; });
        for (size_t i = 0; i + 1 < rightEntries.size(); ++i)
        {
            const auto& topE = rightEntries[i];
            const auto& botE = rightEntries[i + 1];
            if (std::abs(topE.fullRect.x - botE.fullRect.x) > aTarget.window->FromDIP(12))
            {
                continue;
            }
            const int gapY = topE.fullRect.GetBottom() + 1;
            const int gapH = std::max(sashW, botE.fullRect.y - gapY);
            const wxRect sashRect(topE.fullRect.x, gapY, topE.fullRect.width, gapH);
            wxRect hitRect = sashRect;
            hitRect.Inflate(0, slop);
            if (hitRect.Contains(aClientPt))
            {
                out.valid          = true;
                out.vertical       = false;
                out.dockDir        = wxAUI_DOCK_RIGHT;
                out.rect           = sashRect;
                out.paneName       = topE.name;
                out.secondPaneName = botE.name;
                out.storageKey     = topE.key;
                return out;
            }
        }
    }

    return out;
}

LixteenDockUxController::CaptionHit LixteenDockUxController::hitTestCaption(
    const ManagedTarget& aTarget, const wxPoint& aClientPt) const
{
    CaptionHit out;
    if (!aTarget.window || !aTarget.aui)
    {
        return out;
    }
    wxAuiDockArt* art  = aTarget.aui->GetArtProvider();
    auto*         lArt = dynamic_cast<LixteenAuiDockArt*>(art);
    const int     capH = art ? art->GetMetric(wxAUI_DOCKART_CAPTION_SIZE) : aTarget.window->FromDIP(32);
    const int     btnSz = art ? art->GetMetric(wxAUI_DOCKART_PANE_BUTTON_SIZE) : aTarget.window->FromDIP(16);

    for (size_t i = 0; i < aTarget.aui->GetAllPanes().GetCount(); ++i)
    {
        const wxAuiPaneInfo& p = aTarget.aui->GetAllPanes().Item(i);
        if (!p.IsOk() || !p.IsShown() || !p.IsDocked() || p.IsToolbar() || !p.HasCaption() || !p.window)
        {
            continue;
        }
        const wxRect wr = p.window->GetRect();
        const wxRect capRect(wr.x, wr.y - capH, wr.width, capH);
        if (!capRect.Contains(aClientPt))
        {
            continue;
        }

        out.valid      = true;
        out.capRect    = capRect;
        out.paneName   = p.name;
        out.storageKey = m_host ? m_host->ResolveStorageKeyForPane(aTarget.aui, p.name) : std::string();

        int stackIdx = -1, stackCnt = 0;
        const bool isStacked = lArt && lArt->GetPaneStackPosition(p.name, stackIdx, stackCnt) && stackCnt > 1;
        const bool showDockBtn = p.IsMovable() && !p.IsToolbar();
        wxRect dockRect, upRect, downRect;
        LixteenAuiDockArt::ComputeCaptionExtras(
            aTarget.window, capRect, btnSz, p.HasCloseButton(), showDockBtn, isStacked,
            &dockRect, &upRect, &downRect);

        const int closeReserve = p.HasCloseButton()
                                     ? (std::max(aTarget.window->FromDIP(18), btnSz) + aTarget.window->FromDIP(8))
                                     : 0;
        if (closeReserve > 0 && aClientPt.x >= capRect.GetRight() - closeReserve)
        {
            out.inCloseBtn = true;
        }
        else if (!dockRect.IsEmpty() && dockRect.Contains(aClientPt))
        {
            out.extraBtn = LixteenAuiDockArt::CapBtnDock;
        }
        else if (!upRect.IsEmpty() && upRect.Contains(aClientPt))
        {
            out.extraBtn = LixteenAuiDockArt::CapBtnUp;
        }
        else if (!downRect.IsEmpty() && downRect.Contains(aClientPt))
        {
            out.extraBtn = LixteenAuiDockArt::CapBtnDown;
        }
        return out;
    }

    return out;
}

void LixteenDockUxController::updateHotSash(ManagedTarget* aTarget, const wxRect& aRect)
{
    wxWindow* nextWin = aTarget ? aTarget->window : nullptr;
    if (m_hotSashWin == nextWin && m_hotSashRect == aRect)
    {
        return;
    }
    if (m_hotSashWin && m_hotSashWin != nextWin)
    {
        if (auto* prev = findTargetForWindow(m_hotSashWin); prev && prev->aui)
        {
            if (auto* art = dynamic_cast<LixteenAuiDockArt*>(prev->aui->GetArtProvider()))
            {
                const wxRect oldR = art->GetHotSashRect();
                art->SetHotSashRect(wxRect());
                if (!oldR.IsEmpty())
                {
                    prev->window->RefreshRect(wxRect(oldR).Inflate(2), false);
                }
            }
        }
    }

    m_hotSashWin  = nextWin;
    m_hotSashRect = aRect;

    if (aTarget && aTarget->aui)
    {
        if (auto* art = dynamic_cast<LixteenAuiDockArt*>(aTarget->aui->GetArtProvider()))
        {
            const wxRect oldR = art->GetHotSashRect();
            art->SetHotSashRect(aRect);
            if (!oldR.IsEmpty())
            {
                aTarget->window->RefreshRect(wxRect(oldR).Inflate(2), false);
            }
            if (!aRect.IsEmpty())
            {
                aTarget->window->RefreshRect(wxRect(aRect).Inflate(2), false);
            }
        }
    }
}

void LixteenDockUxController::updateCaptionHover(ManagedTarget* aTarget,
                                                 const wxString& aPaneName,
                                                 int aExtraBtn)
{
    wxWindow* nextWin = aTarget ? aTarget->window : nullptr;
    if (m_hotCapWin == nextWin && m_hotCapPane == aPaneName && m_hotCapBtn == aExtraBtn)
    {
        return;
    }

    auto refreshCaptionOn = [](ManagedTarget* aT, const wxString& aPName)
    {
        if (!aT || !aT->window || !aT->aui || aPName.IsEmpty())
        {
            return;
        }
        const wxAuiPaneInfo& p = aT->aui->GetPane(aPName);
        if (p.IsOk() && p.window)
        {
            wxAuiDockArt* art  = aT->aui->GetArtProvider();
            const int     capH = art ? art->GetMetric(wxAUI_DOCKART_CAPTION_SIZE) : aT->window->FromDIP(32);
            const wxRect  wr   = p.window->GetRect();
            aT->window->RefreshRect(wxRect(wr.x, wr.y - capH, wr.width, capH + 2), false);
        }
    };

    if (m_hotCapWin && m_hotCapWin != nextWin)
    {
        if (auto* prev = findTargetForWindow(m_hotCapWin); prev && prev->aui)
        {
            if (auto* art = dynamic_cast<LixteenAuiDockArt*>(prev->aui->GetArtProvider()))
            {
                const wxString oldP = m_hotCapPane;
                art->SetCaptionHover(wxEmptyString, LixteenAuiDockArt::CapBtnNone);
                refreshCaptionOn(prev, oldP);
            }
        }
    }

    const wxString oldSamePane = (m_hotCapWin == nextWin) ? m_hotCapPane : wxString();
    m_hotCapWin                = nextWin;
    m_hotCapPane               = aPaneName;
    m_hotCapBtn                = aExtraBtn;

    if (aTarget && aTarget->aui)
    {
        if (auto* art = dynamic_cast<LixteenAuiDockArt*>(aTarget->aui->GetArtProvider()))
        {
            art->SetCaptionHover(aPaneName, aExtraBtn);
            if (!oldSamePane.IsEmpty() && oldSamePane != aPaneName)
            {
                refreshCaptionOn(aTarget, oldSamePane);
            }
            if (!aPaneName.IsEmpty())
            {
                refreshCaptionOn(aTarget, aPaneName);
            }
        }
    }
}

void LixteenDockUxController::clearAllHoverStates()
{
    updateHotSash(nullptr, wxRect());
    updateCaptionHover(nullptr, wxEmptyString, LixteenAuiDockArt::CapBtnNone);
}

bool LixteenDockUxController::beginSashDrag(ManagedTarget& aTarget,
                                            const SashHit& aHit,
                                            const wxPoint& aScreenPt)
{
    if (!aHit.valid || !aTarget.window || !aTarget.aui)
    {
        return false;
    }
    const wxAuiPaneInfo& p = aTarget.aui->GetPane(aHit.paneName);
    if (!p.IsOk() || !p.window)
    {
        return false;
    }

    m_sashDragging    = true;
    m_sashTarget      = &aTarget;
    m_activeSash      = aHit;
    m_sashStartScreen = aScreenPt;
    m_sashLastApplied = -1;
    m_lastSashFrameTime = std::chrono::steady_clock::now() - std::chrono::milliseconds(30);

    if (aHit.vertical)
    {
        m_sashStartSize = p.window->GetSize().x;
        const int defDip = m_host ? m_host->GetDefaultWidthDipForPane(aHit.storageKey) : 260;
        const int minDip = m_host ? m_host->GetMinWidthDipForPane(aHit.storageKey) : 185;
        m_sashDefaultSize = aTarget.window->FromDIP(defDip);
        m_sashMinSize     = aTarget.window->FromDIP(minDip);

        const int hostW    = aTarget.window->GetClientSize().x;
        const int maxCap   = std::max(m_sashMinSize + aTarget.window->FromDIP(40),
                                      static_cast<int>(std::lround(hostW * 0.45)));
        const int minCenter = aTarget.window->FromDIP(360);
        m_sashMaxSize = std::max(m_sashMinSize + aTarget.window->FromDIP(40),
                                 std::min(maxCap, hostW - minCenter));
        aTarget.window->SetCursor(wxCursor(wxCURSOR_SIZEWE));
    }
    else
    {
        wxAuiPaneInfo& p1 = aTarget.aui->GetPane(aHit.paneName);
        wxAuiPaneInfo& p2 = aTarget.aui->GetPane(aHit.secondPaneName);
        if (!p1.IsOk() || !p1.window || !p2.IsOk() || !p2.window)
        {
            m_sashDragging = false;
            m_sashTarget   = nullptr;
            return false;
        }
        const int minPaneH = aTarget.window->FromDIP(84);
        // Unlock any locked vertical min_size so stacked panes can always shrink & grow freely
        if (p1.min_size.y <= 0 || p1.min_size.y > aTarget.window->FromDIP(140))
            p1.MinSize(std::max(p1.min_size.x, aTarget.window->FromDIP(176)), minPaneH);
        if (p2.min_size.y <= 0 || p2.min_size.y > aTarget.window->FromDIP(140))
            p2.MinSize(std::max(p2.min_size.x, aTarget.window->FromDIP(176)), minPaneH);

        // Normalize all panes in this stacked column to exact pixel*1000 proportions so
        // dragging the divider between p1 and p2 preserves any 3rd stacked pane without jumping.
        for (size_t i = 0; i < aTarget.aui->GetAllPanes().GetCount(); ++i)
        {
            wxAuiPaneInfo& other = aTarget.aui->GetAllPanes().Item(i);
            if (other.IsOk() && other.IsShown() && other.IsDocked() && !other.IsToolbar() && other.window &&
                other.dock_direction == p1.dock_direction && other.dock_layer == p1.dock_layer &&
                other.dock_row == p1.dock_row)
            {
                const int curH = std::max(minPaneH, other.window->GetSize().y);
                other.dock_proportion = curH * 1000;
            }
        }

        m_stackStartTopH    = std::max(minPaneH, p1.window->GetSize().y);
        m_stackStartBotH    = std::max(minPaneH, p2.window->GetSize().y);
        m_stackTotalH       = std::max(minPaneH * 2, m_stackStartTopH + m_stackStartBotH);
        m_stackStartTopProp = m_stackStartTopH * 1000;
        m_stackStartBotProp = m_stackStartBotH * 1000;
        aTarget.window->SetCursor(wxCursor(wxCURSOR_SIZENS));
    }

    if (m_host)
    {
        m_host->SetLiveSashResizing(true);
    }
    updateHotSash(&aTarget, aHit.rect);
    if (!aTarget.window->HasCapture())
    {
        aTarget.window->CaptureMouse();
    }
    if (aHit.vertical)
    {
        const bool snapped = (std::abs(m_sashStartSize - m_sashDefaultSize) <= aTarget.window->FromDIP(4));
        showWidthPill(aScreenPt, m_sashStartSize, snapped);
    }
    else
    {
        showHeightPill(aScreenPt, m_stackStartTopH, m_stackStartBotH);
    }
    return true;
}

void LixteenDockUxController::updateSashDrag(const wxPoint& aScreenPt)
{
    if (!m_sashDragging || !m_sashTarget || !m_sashTarget->window || !m_sashTarget->aui)
    {
        return;
    }

    if (m_activeSash.vertical)
    {
        const int dx = aScreenPt.x - m_sashStartScreen.x;
        int nextW = (m_activeSash.dockDir == wxAUI_DOCK_LEFT)
                        ? (m_sashStartSize + dx)
                        : (m_sashStartSize - dx);
        nextW = std::clamp(nextW, m_sashMinSize, m_sashMaxSize);

        const int snapTol = m_sashTarget->window->FromDIP(5);
        bool      snapped = false;
        if (std::abs(nextW - m_sashDefaultSize) <= snapTol)
        {
            nextW   = m_sashDefaultSize;
            snapped = true;
        }

        // Always update the lightweight 1:1 width readout pill immediately
        showWidthPill(aScreenPt, nextW, snapped);

        // Coalesce actual AUI relayout to silky ~60fps (15ms) so 1000Hz mice never stutter GL canvas
        const auto now = std::chrono::steady_clock::now();
        if (nextW == m_sashLastApplied)
        {
            return;
        }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastSashFrameTime).count() < 15)
        {
            return;
        }
        m_lastSashFrameTime = now;
        m_sashLastApplied   = nextW;

        wxAuiManager& aui = *m_sashTarget->aui;
        const wxAuiPaneInfo& activeP = aui.GetPane(m_activeSash.paneName);
        if (activeP.IsOk() && activeP.IsDocked())
        {
            SetDockedColumnWidthPx(aui, activeP.dock_direction, activeP.dock_layer, activeP.dock_row, nextW);
        }
        const wxAuiPaneInfo& updatedP = aui.GetPane(m_activeSash.paneName);
        if (updatedP.IsOk() && updatedP.window)
        {
            wxAuiDockArt* art  = aui.GetArtProvider();
            const int     capH = art ? art->GetMetric(wxAUI_DOCKART_CAPTION_SIZE) : m_sashTarget->window->FromDIP(32);
            const int     sashW = std::max(m_sashTarget->window->FromDIP(6),
                                           art ? art->GetMetric(wxAUI_DOCKART_SASH_SIZE) : 6);
            const wxRect  wr   = updatedP.window->GetRect();
            const int     topY = wr.y - (updatedP.HasCaption() ? capH : 0);
            const int     fullH = wr.height + (updatedP.HasCaption() ? capH : 0);
            const wxRect  newSashRect = (m_activeSash.dockDir == wxAUI_DOCK_LEFT)
                                            ? wxRect(wr.GetRight() + 1, topY, sashW, fullH)
                                            : wxRect(wr.x - sashW, topY, sashW, fullH);
            updateHotSash(m_sashTarget, newSashRect);
        }
    }
    else
    {
        const int dy       = aScreenPt.y - m_sashStartScreen.y;
        const int minPaneH = m_sashTarget->window->FromDIP(84);
        const int maxTopH  = std::max(minPaneH, m_stackTotalH - minPaneH);
        const int nextTopH = std::clamp(m_stackStartTopH + dy, minPaneH, maxTopH);
        const int nextBotH = std::max(minPaneH, m_stackTotalH - nextTopH);

        // Update live height pill 1:1 with cursor
        showHeightPill(aScreenPt, nextTopH, nextBotH);

        if (nextTopH == m_sashLastApplied)
        {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastSashFrameTime).count() < 16)
        {
            return;
        }
        m_lastSashFrameTime = now;
        m_sashLastApplied   = nextTopH;

        wxAuiManager&  aui = *m_sashTarget->aui;
        wxAuiPaneInfo& p1  = aui.GetPane(m_activeSash.paneName);
        wxAuiPaneInfo& p2  = aui.GetPane(m_activeSash.secondPaneName);
        if (p1.IsOk() && p2.IsOk())
        {
            p1.dock_proportion = nextTopH * 1000;
            p2.dock_proportion = nextBotH * 1000;
            const int w1 = (p1.best_size.x > 80) ? p1.best_size.x : (p1.window ? p1.window->GetSize().x : 224);
            const int w2 = (p2.best_size.x > 80) ? p2.best_size.x : (p2.window ? p2.window->GetSize().x : 224);
            p1.BestSize(w1, nextTopH);
            p2.BestSize(w2, nextBotH);
            aui.Update();

            if (p1.window && p2.window)
            {
                wxAuiDockArt* art  = aui.GetArtProvider();
                const int     capH = art ? art->GetMetric(wxAUI_DOCKART_CAPTION_SIZE) : m_sashTarget->window->FromDIP(32);
                const int     sashH = std::max(m_sashTarget->window->FromDIP(6),
                                               art ? art->GetMetric(wxAUI_DOCKART_SASH_SIZE) : 6);
                const wxRect  wr1  = p1.window->GetRect();
                const wxRect  wr2  = p2.window->GetRect();
                const int     gapY = wr1.GetBottom() + 1;
                const int     botTop = wr2.y - (p2.HasCaption() ? capH : 0);
                const int     gapH = std::max(sashH, botTop - gapY);
                updateHotSash(m_sashTarget, wxRect(wr1.x, gapY, wr1.width, gapH));
            }
        }
    }
}

void LixteenDockUxController::finishSashDrag()
{
    if (!m_sashDragging)
    {
        return;
    }
    ManagedTarget* t = m_sashTarget;
    m_sashDragging   = false;
    m_sashTarget     = nullptr;

    if (t && t->window)
    {
        if (t->window->HasCapture())
        {
            t->window->ReleaseMouse();
        }
        t->window->SetCursor(wxNullCursor);
    }
    hideWidthPill();
    updateHotSash(nullptr, wxRect());

    if (m_host)
    {
        m_host->SetLiveSashResizing(false);
        if (t && t->aui)
        {
            m_host->CommitLiveSashResize(*t->aui);
        }
    }
}

bool LixteenDockUxController::beginCaptionPress(ManagedTarget& aTarget,
                                                const CaptionHit& aHit,
                                                const wxPoint& aScreenPt)
{
    if (!aHit.valid || !aTarget.window || !aTarget.aui || !m_host)
    {
        return false;
    }
    if (!m_host->IsPaneMovableKey(aHit.storageKey))
    {
        return false;
    }

    m_panePressPending = true;
    m_paneDragging     = false;
    m_dragTarget       = &aTarget;
    m_dragStorageKey   = aHit.storageKey;
    m_dragPaneName     = aHit.paneName;
    m_dragTitle        = m_host->GetFriendlyTitleForKey(aHit.storageKey);
    m_dragShortLabel   = m_host->GetShortTabLabelForKey(aHit.storageKey);
    m_dragStartScreen  = aScreenPt;

    if (!aTarget.window->HasCapture())
    {
        aTarget.window->CaptureMouse();
    }
    return true;
}

LixteenDockUxController::DropTarget LixteenDockUxController::computeDropTarget(
    const wxPoint& aScreenPt) const
{
    DropTarget dt;
    if (!m_workbenchFrame)
    {
        return dt;
    }
    const wxRect stage = m_workbenchFrame->GetScreenRect();
    const int    topOff = m_workbenchFrame->FromDIP(74);
    const int    botOff = m_workbenchFrame->FromDIP(42);
    const wxRect body(stage.x + m_workbenchFrame->FromDIP(6),
                      stage.y + topOff,
                      std::max(160, stage.width - m_workbenchFrame->FromDIP(12)),
                      std::max(140, stage.height - topOff - botOff));

    const int previewW = std::clamp(m_workbenchFrame->FromDIP(260),
                                    m_workbenchFrame->FromDIP(200),
                                    std::max(m_workbenchFrame->FromDIP(200), body.width / 3));

    auto buildZone = [&](int aZoneIdx) -> DropTarget
    {
        DropTarget res;
        if (aZoneIdx == 0)
        {
            res.zone       = DropTarget::Zone::LeftSingleTab;
            res.compassHot = 0;
            res.screenRect = wxRect(body.x, body.y, previewW, body.height);
            res.label      = wxString::FromUTF8("并入左侧单栏标签（工程 | 检查 | 查找 | +") +
                             m_dragShortLabel + wxS("）");
            return res;
        }
        if (aZoneIdx == 2)
        {
            res.compassHot = 2;
            const bool rightHasOther = m_host && m_host->HasOtherRightDockedPanes(m_dragStorageKey);
            if (rightHasOther)
            {
                const bool topHalf = (aScreenPt.y < body.y + body.height / 2);
                res.zone           = topHalf ? DropTarget::Zone::RightTop : DropTarget::Zone::RightBottom;
                const int halfH    = std::max(80, body.height / 2 - m_workbenchFrame->FromDIP(3));
                res.screenRect     = wxRect(body.GetRight() - previewW,
                                            topHalf ? body.y : (body.y + body.height - halfH),
                                            previewW, halfH);
                res.label          = wxString::FromUTF8(topHalf ? "停靠右侧 · 叠放至顶层" : "停靠右侧 · 叠放至底层");
            }
            else
            {
                res.zone       = DropTarget::Zone::RightFull;
                res.screenRect = wxRect(body.GetRight() - previewW, body.y, previewW, body.height);
                res.label      = wxString::FromUTF8("停靠到右侧");
            }
            return res;
        }

        // Float preview cleanly tracks cursor 1:1
        res.zone       = DropTarget::Zone::Float;
        res.compassHot = 1;
        const int fw   = m_workbenchFrame->FromDIP(320);
        const int fh   = m_workbenchFrame->FromDIP(380);
        res.screenRect = wxRect(aScreenPt.x - fw / 2, aScreenPt.y - m_workbenchFrame->FromDIP(18), fw, fh);
        res.label      = wxString::FromUTF8("松手变为独立浮动窗口");
        return res;
    };

    // 1. Check 3-way Central Compass first (Left / Float / Right — NO Bottom!)
    if (m_compassPopup)
    {
        const int hitCompass = m_compassPopup->HitTestZoneScreen(aScreenPt);
        if (hitCompass >= 0)
        {
            return buildZone(hitCompass);
        }
    }

    // 2. Generous Left / Right edge magnetic drop zones (~115 DIP, NO Bottom!)
    const int edgeZone = std::clamp(m_workbenchFrame->FromDIP(115),
                                    m_workbenchFrame->FromDIP(90),
                                    std::max(m_workbenchFrame->FromDIP(90), body.width / 5));
    if (aScreenPt.x <= body.x + edgeZone)
    {
        return buildZone(0);
    }
    if (aScreenPt.x >= body.GetRight() - edgeZone)
    {
        return buildZone(2);
    }

    return buildZone(1);
}

void LixteenDockUxController::updatePaneDrag(const wxPoint& aScreenPt)
{
    if (!m_panePressPending && !m_paneDragging)
    {
        return;
    }
    if (!m_paneDragging)
    {
        const int dx = aScreenPt.x - m_dragStartScreen.x;
        const int dy = aScreenPt.y - m_dragStartScreen.y;
        const int deadzone = m_workbenchFrame ? m_workbenchFrame->FromDIP(5) : 5;
        if (dx * dx + dy * dy < deadzone * deadzone)
        {
            return;
        }
        m_paneDragging = true;
        DismissLixteenPopupMenus();
        if (m_dragTarget && m_dragTarget->window)
        {
            m_dragTarget->window->SetCursor(wxCursor(wxCURSOR_SIZING));
        }
    }

    m_lastDropTarget = computeDropTarget(aScreenPt);
    showDragOverlays(aScreenPt, m_lastDropTarget);
}

void LixteenDockUxController::finishPaneDrag(bool aCommit, const wxPoint& aScreenPt)
{
    const bool        wasDragging = m_paneDragging;
    const std::string key         = m_dragStorageKey;
    ManagedTarget*    target      = m_dragTarget;

    m_panePressPending = false;
    m_paneDragging     = false;
    m_dragTarget       = nullptr;

    if (target && target->window)
    {
        if (target->window->HasCapture())
        {
            target->window->ReleaseMouse();
        }
        target->window->SetCursor(wxNullCursor);
    }
    hideDragOverlays();

    if (!wasDragging || !aCommit || !m_host || key.empty())
    {
        return;
    }

    const DropTarget drop = computeDropTarget(aScreenPt);
    switch (drop.zone)
    {
        case DropTarget::Zone::LeftSingleTab:
            m_host->MovePaneToLeftSingleTab(key);
            break;
        case DropTarget::Zone::RightTop:
            m_host->MovePaneToRightStacked(key, true);
            break;
        case DropTarget::Zone::RightBottom:
        case DropTarget::Zone::RightFull:
            m_host->MovePaneToRightStacked(key, false);
            break;
        case DropTarget::Zone::Float:
            m_host->FloatPaneAtScreenPos(key, aScreenPt);
            break;
    }
    SyncAllStackedOrders();
}

int LixteenDockUxController::FilterEvent(wxEvent& aEvent)
{
    if (!m_host || !m_workbenchFrame)
    {
        return Event_Skip;
    }

    const wxEventType t = aEvent.GetEventType();

    // Never leave floating dock/sash overlays visible when user switches to another application.
    if (t == wxEVT_ACTIVATE_APP)
    {
        if (auto* actEvt = dynamic_cast<wxActivateEvent*>(&aEvent); actEvt && !actEvt->GetActive())
        {
            CancelActiveInteractions();
            hideWidthPill();
            hideDragOverlays();
        }
        return Event_Skip;
    }

    // Esc cancels any active drag cleanly without detaching or changing layout
    if (t == wxEVT_KEY_DOWN && (m_paneDragging || m_panePressPending || m_sashDragging))
    {
        if (auto* keyEvt = dynamic_cast<wxKeyEvent*>(&aEvent))
        {
            if (keyEvt->GetKeyCode() == WXK_ESCAPE)
            {
                CancelActiveInteractions();
                return Event_Processed;
            }
        }
        return Event_Skip;
    }

    // Active sash drag routing
    if (m_sashDragging)
    {
        if (t == wxEVT_SET_CURSOR)
        {
            if (auto* sc = dynamic_cast<wxSetCursorEvent*>(&aEvent))
            {
                sc->SetCursor(wxCursor(m_activeSash.vertical ? wxCURSOR_SIZEWE : wxCURSOR_SIZENS));
                return Event_Processed;
            }
        }
        if (t == wxEVT_MOTION)
        {
            if (auto* me = dynamic_cast<wxMouseEvent*>(&aEvent))
            {
                if (auto* w = dynamic_cast<wxWindow*>(me->GetEventObject()))
                {
                    updateSashDrag(w->ClientToScreen(me->GetPosition()));
                }
            }
            return Event_Processed;
        }
        if (t == wxEVT_LEFT_UP || t == wxEVT_MOUSE_CAPTURE_LOST)
        {
            finishSashDrag();
            return (t == wxEVT_LEFT_UP) ? Event_Processed : Event_Skip;
        }
        return Event_Skip;
    }

    // Active caption drag-to-move routing
    if (m_panePressPending || m_paneDragging)
    {
        if (t == wxEVT_SET_CURSOR && m_paneDragging)
        {
            if (auto* sc = dynamic_cast<wxSetCursorEvent*>(&aEvent))
            {
                sc->SetCursor(wxCursor(wxCURSOR_SIZING));
                return Event_Processed;
            }
        }
        if (t == wxEVT_MOTION)
        {
            if (auto* me = dynamic_cast<wxMouseEvent*>(&aEvent))
            {
                if (auto* w = dynamic_cast<wxWindow*>(me->GetEventObject()))
                {
                    updatePaneDrag(w->ClientToScreen(me->GetPosition()));
                }
            }
            return Event_Processed;
        }
        if (t == wxEVT_LEFT_UP)
        {
            wxPoint scr = wxGetMousePosition();
            if (auto* me = dynamic_cast<wxMouseEvent*>(&aEvent))
            {
                if (auto* w = dynamic_cast<wxWindow*>(me->GetEventObject()))
                {
                    scr = w->ClientToScreen(me->GetPosition());
                }
            }
            finishPaneDrag(true, scr);
            return Event_Processed;
        }
        if (t == wxEVT_RIGHT_DOWN || t == wxEVT_RIGHT_UP || t == wxEVT_MOUSE_CAPTURE_LOST)
        {
            finishPaneDrag(false, wxGetMousePosition());
            return (t == wxEVT_MOUSE_CAPTURE_LOST) ? Event_Skip : Event_Processed;
        }
        return Event_Skip;
    }

    // Idle mouse & cursor inspection on our registered AUI managed windows
    if (t != wxEVT_MOTION && t != wxEVT_LEFT_DOWN && t != wxEVT_LEFT_DCLICK &&
        t != wxEVT_RIGHT_UP && t != wxEVT_LEAVE_WINDOW &&
        t != wxEVT_ENTER_WINDOW && t != wxEVT_SET_CURSOR)
    {
        return Event_Skip;
    }

    auto* srcWin = dynamic_cast<wxWindow*>(aEvent.GetEventObject());
    if (!srcWin)
    {
        return Event_Skip;
    }

    // Fast O(1) bail for modal/modeless wxDialogs (Settings Center, Footprint Picker, Rule Studio, etc.):
    // dialogs never host main-frame AUI sashes, so mouse motion inside dialogs does zero dock-sash work.
    if (wxWindow* topWin = wxGetTopLevelParent(srcWin);
        topWin && wxDynamicCast(topWin, wxDialog) != nullptr)
    {
        return Event_Skip;
    }

    // When the pointer moves or enters ANY other window (e.g. from the 6px sash into a
    // sidebar, topbar, or PCB canvas), immediately clear stale sash/caption hover state
    // and ensure no parent frame keeps a stuck resize cursor.
    if (t == wxEVT_MOTION || t == wxEVT_ENTER_WINDOW)
    {
        if (m_hotSashWin && srcWin != m_hotSashWin)
        {
            wxWindow* prevSashWin = m_hotSashWin;
            updateHotSash(nullptr, wxRect());
            if (prevSashWin && prevSashWin->GetCursor().IsOk())
            {
                prevSashWin->SetCursor(wxNullCursor);
            }
        }
        if (m_hotCapWin && srcWin != m_hotCapWin)
        {
            wxWindow* prevCapWin = m_hotCapWin;
            updateCaptionHover(nullptr, wxEmptyString, LixteenAuiDockArt::CapBtnNone);
            if (prevCapWin && prevCapWin->GetCursor().IsOk())
            {
                prevCapWin->SetCursor(wxNullCursor);
            }
        }
    }

    ManagedTarget* target = findTargetForWindow(srcWin);
    if (!target)
    {
        // Allow grabbing any vertical/horizontal dock sash seamlessly even when the pointer
        // rests 1-4px inside an adjacent docked child pane (e.g. Properties / SelectionFilter / AI).
        if (t == wxEVT_SET_CURSOR || t == wxEVT_MOTION || t == wxEVT_LEFT_DOWN || t == wxEVT_LEFT_DCLICK)
        {
            if (dynamic_cast<wxTextCtrl*>(srcWin) == nullptr)
            {
                rebuildSashCacheIfNeeded();
                if (m_cachedSashStrips.empty())
                {
                    return Event_Skip;
                }
                const wxPoint scrPt = wxGetMousePosition();
                // Test individual 14px sash strips directly (typically 1-3 strips total) instead
                // of m_cachedSashUnionScreen, which spanned Left-to-Right across the entire canvas!
                bool hitAnyStrip = false;
                for (const auto& s : m_cachedSashStrips)
                {
                    if (s.hitScreenRect.Contains(scrPt))
                    {
                        hitAnyStrip = true;
                        break;
                    }
                }
                if (!hitAnyStrip)
                {
                    return Event_Skip;
                }

                ManagedTarget* owner = nullptr;
                SashHit        edgeHit;
                if (findSashForDescendant(srcWin, scrPt, owner, edgeHit) && owner && edgeHit.valid)
                {
                    if (t == wxEVT_SET_CURSOR)
                    {
                        if (auto* scEvt = dynamic_cast<wxSetCursorEvent*>(&aEvent))
                        {
                            scEvt->SetCursor(wxCursor(edgeHit.vertical ? wxCURSOR_SIZEWE : wxCURSOR_SIZENS));
                            return Event_Processed;
                        }
                    }
                    else if (t == wxEVT_MOTION)
                    {
                        updateCaptionHover(nullptr, wxEmptyString, LixteenAuiDockArt::CapBtnNone);
                        updateHotSash(owner, edgeHit.rect);
                        return Event_Processed;
                    }
                    else if (t == wxEVT_LEFT_DCLICK)
                    {
                        if (edgeHit.vertical && !edgeHit.storageKey.empty())
                        {
                            m_host->AutoFitWorkbenchPaneColumn(edgeHit.storageKey);
                        }
                        else if (!edgeHit.vertical && owner->aui)
                        {
                            wxAuiPaneInfo& p1 = owner->aui->GetPane(edgeHit.paneName);
                            wxAuiPaneInfo& p2 = owner->aui->GetPane(edgeHit.secondPaneName);
                            if (p1.IsOk() && p2.IsOk() && p1.window && p2.window)
                            {
                                const int halfH = std::max(owner->window->FromDIP(96),
                                                           (p1.window->GetSize().y + p2.window->GetSize().y) / 2);
                                p1.dock_proportion = halfH * 1000;
                                p2.dock_proportion = halfH * 1000;
                                p1.BestSize(p1.best_size.x > 80 ? p1.best_size.x : p1.window->GetSize().x, halfH);
                                p2.BestSize(p2.best_size.x > 80 ? p2.best_size.x : p2.window->GetSize().x, halfH);
                                owner->aui->Update();
                                m_host->CommitLiveSashResize(*owner->aui);
                            }
                        }
                        return Event_Processed;
                    }
                    else if (t == wxEVT_LEFT_DOWN)
                    {
                        if (beginSashDrag(*owner, edgeHit, scrPt))
                        {
                            return Event_Processed;
                        }
                    }
                }
            }
        }
        return Event_Skip;
    }

    // Never leave a mutated m_cursor on a parent AUI frame while idle; otherwise Win32
    // WM_SETCURSOR propagates the double-arrow cursor onto every sidebar/topbar child.
    if (target->window && target->window->GetCursor().IsOk())
    {
        target->window->SetCursor(wxNullCursor);
    }

    if (t == wxEVT_SET_CURSOR)
    {
        auto* scEvt = dynamic_cast<wxSetCursorEvent*>(&aEvent);
        if (!scEvt || !target->window)
        {
            return Event_Skip;
        }
        const wxPoint scrPt   = wxGetMousePosition();
        wxWindow*     underPt = wxFindWindowAtPoint(scrPt);
        const wxPoint pt      = target->window->ScreenToClient(scrPt);
        const SashHit sHit    = hitTestSash(*target, pt);
        if (sHit.valid)
        {
            scEvt->SetCursor(wxCursor(sHit.vertical ? wxCURSOR_SIZEWE : wxCURSOR_SIZENS));
            return Event_Processed;
        }
        if (underPt && underPt != target->window)
        {
            // Pointer is over a child control (sidebar, topbar, canvas) whose own WM_SETCURSOR
            // did not claim a special cursor (HAND/IBEAM/etc.). Clear any stale sash hover and
            // explicitly return ARROW so wxAuiManager::OnSetCursor can never leak a double-arrow
            // onto sidebar/topbar children.
            if (m_hotSashWin == srcWin)
            {
                updateHotSash(nullptr, wxRect());
            }
            if (m_hotCapWin == srcWin)
            {
                updateCaptionHover(nullptr, wxEmptyString, LixteenAuiDockArt::CapBtnNone);
            }
            scEvt->SetCursor(wxCursor(wxCURSOR_ARROW));
            return Event_Processed;
        }

        const CaptionHit cHit = hitTestCaption(*target, pt);
        if (cHit.valid)
        {
            if (cHit.extraBtn != LixteenAuiDockArt::CapBtnNone || cHit.inCloseBtn ||
                m_host->IsPaneMovableKey(cHit.storageKey))
            {
                scEvt->SetCursor(wxCursor(wxCURSOR_HAND));
            }
            else
            {
                scEvt->SetCursor(wxCursor(wxCURSOR_ARROW));
            }
            return Event_Processed;
        }

        // Preserve native wxAuiManager resize cursor ONLY for shown, resizable Bottom docks
        // (e.g. Search / Net Inspector). Block bogus vertical resize cursors on Topbar gaps.
        bool overResizableBottomSash = false;
        if (target->aui)
        {
            wxAuiDockArt* art   = target->aui->GetArtProvider();
            const int     capH  = art ? art->GetMetric(wxAUI_DOCKART_CAPTION_SIZE) : target->window->FromDIP(32);
            const int     sashH = std::max(target->window->FromDIP(6),
                                           art ? art->GetMetric(wxAUI_DOCKART_SASH_SIZE) : 6);
            const int     slop  = target->window->FromDIP(2);
            for (size_t i = 0; i < target->aui->GetAllPanes().GetCount(); ++i)
            {
                const wxAuiPaneInfo& p = target->aui->GetAllPanes().Item(i);
                if (!p.IsOk() || !p.IsShown() || !p.IsDocked() || p.IsToolbar() || p.IsFixed() || !p.window)
                {
                    continue;
                }
                if (p.dock_direction == wxAUI_DOCK_BOTTOM)
                {
                    const wxRect wr   = p.window->GetRect();
                    const int    topY = wr.y - (p.HasCaption() ? capH : 0);
                    wxRect       sRect(wr.x, topY - sashH, wr.width, sashH);
                    sRect.Inflate(0, slop);
                    if (sRect.Contains(pt))
                    {
                        overResizableBottomSash = true;
                        break;
                    }
                }
            }
        }
        if (overResizableBottomSash)
        {
            return Event_Skip;
        }

        scEvt->SetCursor(wxCursor(wxCURSOR_ARROW));
        return Event_Processed;
    }

    if (t == wxEVT_LEAVE_WINDOW)
    {
        if (m_hotSashWin == srcWin)
        {
            updateHotSash(nullptr, wxRect());
        }
        if (m_hotCapWin == srcWin)
        {
            updateCaptionHover(nullptr, wxEmptyString, LixteenAuiDockArt::CapBtnNone);
        }
        if (target->window && target->window->GetCursor().IsOk())
        {
            target->window->SetCursor(wxNullCursor);
        }
        return Event_Skip;
    }

    if (t == wxEVT_ENTER_WINDOW)
    {
        return Event_Skip;
    }

    auto* me = dynamic_cast<wxMouseEvent*>(&aEvent);
    if (!me)
    {
        return Event_Skip;
    }
    const wxPoint pt = me->GetPosition();

    // 1. Check Sash hit first (6 DIP invisible grab zone)
    const SashHit sHit = hitTestSash(*target, pt);
    if (sHit.valid)
    {
        if (t == wxEVT_MOTION)
        {
            updateCaptionHover(nullptr, wxEmptyString, LixteenAuiDockArt::CapBtnNone);
            updateHotSash(target, sHit.rect);
            return Event_Processed;
        }
        if (t == wxEVT_LEFT_DCLICK)
        {
            if (sHit.vertical && !sHit.storageKey.empty())
            {
                m_host->AutoFitWorkbenchPaneColumn(sHit.storageKey);
            }
            else if (!sHit.vertical && target->aui)
            {
                wxAuiPaneInfo& p1 = target->aui->GetPane(sHit.paneName);
                wxAuiPaneInfo& p2 = target->aui->GetPane(sHit.secondPaneName);
                if (p1.IsOk() && p2.IsOk() && p1.window && p2.window)
                {
                    const int halfH = std::max(target->window->FromDIP(96),
                                               (p1.window->GetSize().y + p2.window->GetSize().y) / 2);
                    p1.dock_proportion = halfH * 1000;
                    p2.dock_proportion = halfH * 1000;
                    p1.BestSize(p1.best_size.x > 80 ? p1.best_size.x : p1.window->GetSize().x, halfH);
                    p2.BestSize(p2.best_size.x > 80 ? p2.best_size.x : p2.window->GetSize().x, halfH);
                    target->aui->Update();
                    m_host->CommitLiveSashResize(*target->aui);
                }
            }
            return Event_Processed;
        }
        if (t == wxEVT_LEFT_DOWN)
        {
            if (beginSashDrag(*target, sHit, target->window->ClientToScreen(pt)))
            {
                return Event_Processed;
            }
        }
        return Event_Skip;
    }

    // Clear stale sash hover if cursor moved off sash
    if (m_hotSashWin == srcWin)
    {
        updateHotSash(nullptr, wxRect());
    }

    // 2. Check Caption bar hit
    const CaptionHit cHit = hitTestCaption(*target, pt);
    if (cHit.valid)
    {
        if (t == wxEVT_MOTION)
        {
            updateCaptionHover(target, cHit.paneName, cHit.extraBtn);
            return Event_Skip;
        }
        if (t == wxEVT_RIGHT_UP)
        {
            if (!cHit.storageKey.empty())
            {
                m_host->ShowPaneDockPopupMenu(cHit.storageKey, target->window, pt);
                return Event_Processed;
            }
            return Event_Skip;
        }
        if (t == wxEVT_LEFT_DCLICK)
        {
            if (!cHit.inCloseBtn && cHit.extraBtn == LixteenAuiDockArt::CapBtnNone &&
                m_host->IsPaneMovableKey(cHit.storageKey))
            {
                m_host->TogglePaneFloatOrRestore(cHit.storageKey);
                return Event_Processed;
            }
            return Event_Skip;
        }
        if (t == wxEVT_LEFT_DOWN)
        {
            if (cHit.inCloseBtn)
            {
                return Event_Skip;  // let wxAuiManager handle native close button
            }
            if (cHit.extraBtn == LixteenAuiDockArt::CapBtnDock)
            {
                if (!cHit.storageKey.empty())
                {
                    m_host->ShowPaneDockPopupMenu(cHit.storageKey, target->window,
                                                  wxPoint(pt.x, cHit.capRect.GetBottom() + 2));
                }
                return Event_Processed;
            }
            if (cHit.extraBtn == LixteenAuiDockArt::CapBtnUp)
            {
                m_host->MoveStackedPaneVertical(cHit.storageKey, -1);
                SyncAllStackedOrders();
                return Event_Processed;
            }
            if (cHit.extraBtn == LixteenAuiDockArt::CapBtnDown)
            {
                m_host->MoveStackedPaneVertical(cHit.storageKey, +1);
                SyncAllStackedOrders();
                return Event_Processed;
            }
            // Start smooth caption drag-to-move with 3-way Compass
            if (beginCaptionPress(*target, cHit, target->window->ClientToScreen(pt)))
            {
                return Event_Processed;
            }
            // For built-in Left single-dock core (工程/检查/查找), consume caption drag so
            // wxAUI doesn't detach the fixed Left single dock unexpectedly
            if (!cHit.storageKey.empty() && !m_host->IsPaneMovableKey(cHit.storageKey))
            {
                return Event_Processed;
            }
        }
        return Event_Skip;
    }

    if (m_hotCapWin == srcWin)
    {
        updateCaptionHover(nullptr, wxEmptyString, LixteenAuiDockArt::CapBtnNone);
        target->window->SetCursor(wxNullCursor);
    }

    return Event_Skip;
}

}  // namespace lixteen::wb
