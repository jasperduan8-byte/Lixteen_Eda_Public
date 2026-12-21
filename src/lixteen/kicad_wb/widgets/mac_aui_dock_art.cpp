#include "kicad_wb/widgets/mac_widgets_internal.h"

namespace lixteen::wb
{
using namespace mac_widgets_detail;

LixteenAuiDockArt::LixteenAuiDockArt(bool aDark) :
        WX_AUI_DOCK_ART(),
        m_darkTheme(aDark)
{
    ApplyTheme(aDark);
}

wxAuiDockArt* LixteenAuiDockArt::Clone()
{
    return new LixteenAuiDockArt(m_darkTheme);
}

void LixteenAuiDockArt::ApplyTheme(bool aDark)
{
    m_darkTheme    = aDark;
    m_gradientType = wxAUI_GRADIENT_NONE;
    m_borderSize   = 0;
    {
        wxScreenDC sdc;
        const double dpiScale = std::clamp(static_cast<double>(sdc.GetPPI().x) / 96.0, 1.0, 3.0);
        // Generous 6 DIP invisible hit slop while keeping a crisp 1px visual hairline at rest
        m_sashSize = std::max(5, static_cast<int>(std::lround(6.0 * dpiScale)));
    }
    wxFont capFont = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 0.0);
    const int pxH  = std::max(14, capFont.GetPixelSize().y);
    m_captionSize  = std::max(LixteenScaleUiDip(32), pxH + 14);
    m_buttonSize   = std::max(14, pxH + 2);

    const MacThemePalette pal = GetMacPalette(aDark);
    SetColour(wxAUI_DOCKART_BACKGROUND_COLOUR, pal.chromeBg);
    SetColour(wxAUI_DOCKART_SASH_COLOUR, pal.chromeBg);
    SetColour(wxAUI_DOCKART_BORDER_COLOUR, pal.hairline);
    SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_COLOUR, pal.chromeBg);
    SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_GRADIENT_COLOUR, pal.chromeBg);
    SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_TEXT_COLOUR, pal.textToolbarIdle);
    SetColour(wxAUI_DOCKART_ACTIVE_CAPTION_COLOUR, pal.chromeBg);
    SetColour(wxAUI_DOCKART_ACTIVE_CAPTION_GRADIENT_COLOUR, pal.chromeBg);
    SetColour(wxAUI_DOCKART_ACTIVE_CAPTION_TEXT_COLOUR, pal.textPrimary);

    m_captionFont = capFont;
}

bool LixteenAuiDockArt::GetPaneStackPosition(const wxString& aPaneName,
                                             int& aOutIdx,
                                             int& aOutCount) const
{
    aOutIdx   = -1;
    aOutCount = static_cast<int>(m_stackedPaneOrder.size());
    for (int i = 0; i < aOutCount; ++i)
    {
        if (m_stackedPaneOrder[static_cast<size_t>(i)] == aPaneName)
        {
            aOutIdx = i;
            return true;
        }
    }
    return false;
}

void LixteenAuiDockArt::ComputeCaptionExtras(wxWindow* aWindow,
                                             const wxRect& aCapRect,
                                             int aButtonSize,
                                             bool aHasCloseBtn,
                                             bool aShowDockBtn,
                                             bool aShowUpDown,
                                             wxRect* aOutDockRect,
                                             wxRect* aOutUpRect,
                                             wxRect* aOutDownRect)
{
    if (aOutDockRect) *aOutDockRect = wxRect();
    if (aOutUpRect)   *aOutUpRect   = wxRect();
    if (aOutDownRect) *aOutDownRect = wxRect();

    auto dip = [&](int v) -> int { return aWindow ? aWindow->FromDIP(v) : v; };
    const int closeReserve = aHasCloseBtn ? (std::max(dip(18), aButtonSize) + dip(8)) : dip(6);
    const int btnH         = std::clamp(aCapRect.height - dip(10), dip(16), dip(22));
    const int btnY         = aCapRect.y + (aCapRect.height - btnH) / 2;
    const int gap          = dip(2);
    int       rightX       = aCapRect.GetRight() - closeReserve;

    if (aShowDockBtn)
    {
        const int w = dip(22);
        if (rightX - w > aCapRect.x + dip(48))
        {
            if (aOutDockRect) *aOutDockRect = wxRect(rightX - w, btnY, w, btnH);
            rightX -= (w + gap);
        }
    }
    if (aShowUpDown)
    {
        const int w = dip(18);
        if (rightX - (w * 2 + gap) > aCapRect.x + dip(48))
        {
            if (aOutDownRect) *aOutDownRect = wxRect(rightX - w, btnY, w, btnH);
            rightX -= (w + gap);
            if (aOutUpRect) *aOutUpRect = wxRect(rightX - w, btnY, w, btnH);
        }
    }
}

void LixteenAuiDockArt::DrawSash(wxDC& aDc, wxWindow*, int aOrientation, const wxRect& aRect)
{
    const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
    const MacThemePalette    pal  = GetMacPalette(m_darkTheme);
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.SetBrush(wxBrush(pal.chromeBg));
    aDc.DrawRectangle(aRect);

    const bool isHot = !m_hotSashRect.IsEmpty() &&
                       (m_hotSashRect == aRect || m_hotSashRect.Intersects(aRect));
    // Slim monochrome neutral hover line (NO loud blue color!)
    wxColour lineCol = pal.hairline;
    if (isHot)
    {
        if (mode == LIXTEEN_THEME_MODE::DARK)
            lineCol = wxColour(122, 132, 150);
        else if (mode == LIXTEEN_THEME_MODE::EYECARE)
            lineCol = wxColour(115, 143, 124);
        else
            lineCol = wxColour(138, 148, 164);
    }

    const int lineThick = isHot ? 2 : 1;
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.SetBrush(wxBrush(lineCol));
    if (aOrientation == wxVERTICAL)
    {
        const int x = aRect.x + (aRect.width - lineThick) / 2;
        aDc.DrawRectangle(x, aRect.y, lineThick, aRect.height);
    }
    else
    {
        const int y = aRect.y + (aRect.height - lineThick) / 2;
        aDc.DrawRectangle(aRect.x, y, aRect.width, lineThick);
    }
}

void LixteenAuiDockArt::DrawBackground(wxDC& aDc, wxWindow*, int, const wxRect& aRect)
{
    const MacThemePalette pal = GetMacPalette(m_darkTheme);
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.SetBrush(wxBrush(pal.chromeBg));
    aDc.DrawRectangle(aRect);
}

void LixteenAuiDockArt::DrawCaption(wxDC& aDc,
                                    wxWindow* aWindow,
                                    const wxString& aText,
                                    const wxRect& aRect,
                                    wxAuiPaneInfo& aPane)
{
    const MacThemePalette pal     = GetMacPalette(m_darkTheme);
    const bool            active  = (aPane.state & wxAuiPaneInfo::optionActive) != 0;
    const bool            hovered = (!m_hoverCaptionPane.IsEmpty() && m_hoverCaptionPane == aPane.name);

    const wxColour capBg = hovered ? BlendCol(pal.chromeBg, pal.btnHoverBg, 0.55) : pal.chromeBg;
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.SetBrush(wxBrush(capBg));
    aDc.DrawRectangle(aRect);

    // Whisper-subtle inset hairline under caption
    aDc.SetPen(wxPen(BlendCol(pal.chromeBg, pal.hairline, 0.72), 1));
    aDc.DrawLine(aRect.x, aRect.GetBottom(), aRect.GetRight() + 1, aRect.GetBottom());

    int stackIdx = -1, stackCnt = 0;
    const bool isStacked = !aPane.IsFloating() && GetPaneStackPosition(aPane.name, stackIdx, stackCnt) && stackCnt > 1;
    const bool showDockBtn = aPane.IsMovable() && !aPane.IsToolbar();
    wxRect dockRect, upRect, downRect;
    ComputeCaptionExtras(aWindow, aRect, m_buttonSize, aPane.HasCloseButton(),
                         showDockBtn, isStacked, &dockRect, &upRect, &downRect);

    auto dip = [&](int v) -> int { return aWindow ? aWindow->FromDIP(v) : v; };
    const int leftBase = dip(10);
    int       textX    = aRect.x + leftBase;

    // Subtle 6-dot monochrome drag grip on left when hovering movable caption
    if (showDockBtn)
    {
        if (std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc)); gc)
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            const unsigned char gripAlpha = hovered ? 185 : 75;
            const wxColour      gripCol(pal.textSecondary.Red(), pal.textSecondary.Green(),
                                        pal.textSecondary.Blue(), gripAlpha);
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(gc->CreateBrush(wxBrush(gripCol)));
            const double dotR = std::max(1.0, static_cast<double>(dip(1)));
            const double gx0  = static_cast<double>(aRect.x + dip(6));
            const double gx1  = gx0 + static_cast<double>(dip(3));
            const double cy   = static_cast<double>(aRect.y) + static_cast<double>(aRect.height) * 0.5;
            const double dy   = static_cast<double>(dip(3));
            for (double gy : {cy - dy, cy, cy + dy})
            {
                gc->DrawEllipse(gx0 - dotR, gy - dotR, dotR * 2.0, dotR * 2.0);
                gc->DrawEllipse(gx1 - dotR, gy - dotR, dotR * 2.0, dotR * 2.0);
            }
            textX = aRect.x + dip(16);

            auto drawMiniBtnBg = [&](const wxRect& aR, bool aHot)
            {
                if (!aHot || aR.IsEmpty()) return;
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.btnHoverBg)));
                gc->DrawRoundedRectangle(aR.x, aR.y, aR.width, aR.height, dip(4));
            };

            // ⇄ Dock position quick button
            if (!dockRect.IsEmpty())
            {
                const bool hot = hovered && (m_hoverExtraBtn == CapBtnDock);
                drawMiniBtnBg(dockRect, hot);
                const wxColour fg = hot ? pal.textPrimary : pal.textToolbarIdle;
                const double   cx = dockRect.x + dockRect.width * 0.5;
                const double   cyB = dockRect.y + dockRect.height * 0.5;
                const double   hw = dip(4);
                const double   vy = dip(2);
                const double   ah = dip(2);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, 1.35).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                // Top right-pointing arrow
                gc->StrokeLine(cx - hw, cyB - vy, cx + hw, cyB - vy);
                gc->StrokeLine(cx + hw - ah, cyB - vy - ah, cx + hw, cyB - vy);
                gc->StrokeLine(cx + hw - ah, cyB - vy + ah, cx + hw, cyB - vy);
                // Bottom left-pointing arrow
                gc->StrokeLine(cx + hw, cyB + vy, cx - hw, cyB + vy);
                gc->StrokeLine(cx - hw + ah, cyB + vy - ah, cx - hw, cyB + vy);
                gc->StrokeLine(cx - hw + ah, cyB + vy + ah, cx - hw, cyB + vy);
            }

            // ↑ Move layer up button (when stacked)
            if (!upRect.IsEmpty())
            {
                const bool enabled = (stackIdx > 0);
                const bool hot     = enabled && hovered && (m_hoverExtraBtn == CapBtnUp);
                drawMiniBtnBg(upRect, hot);
                const wxColour fg = !enabled
                                        ? BlendCol(pal.chromeBg, pal.textSecondary, 0.35)
                                        : (hot ? pal.textPrimary : pal.textToolbarIdle);
                const double cx  = upRect.x + upRect.width * 0.5;
                const double cyB = upRect.y + upRect.height * 0.5;
                const double arm = dip(3);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, 1.4).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                gc->StrokeLine(cx, cyB + arm, cx, cyB - arm);
                gc->StrokeLine(cx - arm * 0.85, cyB - arm * 0.1, cx, cyB - arm);
                gc->StrokeLine(cx + arm * 0.85, cyB - arm * 0.1, cx, cyB - arm);
            }

            // ↓ Move layer down button (when stacked)
            if (!downRect.IsEmpty())
            {
                const bool enabled = (stackIdx >= 0 && stackIdx + 1 < stackCnt);
                const bool hot     = enabled && hovered && (m_hoverExtraBtn == CapBtnDown);
                drawMiniBtnBg(downRect, hot);
                const wxColour fg = !enabled
                                        ? BlendCol(pal.chromeBg, pal.textSecondary, 0.35)
                                        : (hot ? pal.textPrimary : pal.textToolbarIdle);
                const double cx  = downRect.x + downRect.width * 0.5;
                const double cyB = downRect.y + downRect.height * 0.5;
                const double arm = dip(3);
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, 1.4).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                gc->StrokeLine(cx, cyB - arm, cx, cyB + arm);
                gc->StrokeLine(cx - arm * 0.85, cyB + arm * 0.1, cx, cyB + arm);
                gc->StrokeLine(cx + arm * 0.85, cyB + arm * 0.1, cx, cyB + arm);
            }
        }
    }

    int rightLimit = aRect.GetRight() - dip(26);
    if (!upRect.IsEmpty())
        rightLimit = std::min(rightLimit, upRect.x - dip(4));
    else if (!dockRect.IsEmpty())
        rightLimit = std::min(rightLimit, dockRect.x - dip(4));

    aDc.SetFont(m_captionFont.IsOk() ? m_captionFont : LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 0.0));
    aDc.SetTextForeground(active ? pal.textPrimary : pal.textToolbarIdle);

    wxRect clipRect(textX, aRect.y, std::max(1, rightLimit - textX), aRect.height);

    {
        wxDCClipper clipper(aDc, clipRect);
        int         tw = 0;
        int         th = 0;
        aDc.GetTextExtent(aText, &tw, &th);
        const int ty = aRect.y + std::max(0, (aRect.height - th) / 2);
        aDc.DrawText(aText, clipRect.x, ty);
    }
}

void LixteenAuiDockArt::DrawBorder(wxDC& aDc, wxWindow*, const wxRect& aRect, wxAuiPaneInfo& aPane)
{
    if (!aPane.IsFloating())
    {
        return;
    }
    const MacThemePalette pal = GetMacPalette(m_darkTheme);
    aDc.SetPen(wxPen(pal.hairline, 1));
    aDc.SetBrush(*wxTRANSPARENT_BRUSH);
    aDc.DrawRectangle(aRect);
}

void LixteenAuiDockArt::DrawPaneButton(wxDC& aDc,
                                       wxWindow*,
                                       int aButton,
                                       int aButtonState,
                                       const wxRect& aRect,
                                       wxAuiPaneInfo&)
{
    const MacThemePalette pal = GetMacPalette(m_darkTheme);
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.SetBrush(wxBrush(pal.chromeBg));
    aDc.DrawRectangle(aRect);

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
    if (!gc)
    {
        return;
    }
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const bool hover   = (aButtonState & wxAUI_BUTTON_STATE_HOVER) != 0;
    const bool pressed = (aButtonState & wxAUI_BUTTON_STATE_PRESSED) != 0;

    if (hover || pressed)
    {
        gc->SetBrush(gc->CreateBrush(wxBrush(pressed ? pal.btnPressBg : pal.btnHoverBg)));
        gc->SetPen(*wxTRANSPARENT_PEN);
        const double d = std::min(aRect.width, aRect.height) - 1.0;
        gc->DrawEllipse(aRect.x + (aRect.width - d) * 0.5,
                        aRect.y + (aRect.height - d) * 0.5, d, d);
    }

    const wxColour fg = (hover || pressed) ? pal.textPrimary : pal.textToolbarIdle;
    const double   cx = aRect.x + aRect.width * 0.5;
    const double   cy = aRect.y + aRect.height * 0.5;
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, 1.4).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));

    if (aButton == wxAUI_BUTTON_CLOSE)
    {
        const double r = 3.2;
        gc->StrokeLine(cx - r, cy - r, cx + r, cy + r);
        gc->StrokeLine(cx + r, cy - r, cx - r, cy + r);
    }
    else if (aButton == wxAUI_BUTTON_MAXIMIZE_RESTORE || aButton == wxAUI_BUTTON_PIN)
    {
        gc->DrawRoundedRectangle(cx - 3.5, cy - 3.5, 7.0, 7.0, 1.2);
    }
    else
    {
        gc->StrokeLine(cx - 3.5, cy, cx + 3.5, cy);
    }
}

void HiddenAuiTabArt::DrawBorder(wxDC&, wxWindow*, const wxRect&)
{
}

void HiddenAuiTabArt::DrawBackground(wxDC&, wxWindow*, const wxRect&)
{
}

void HiddenAuiTabArt::DrawTab(wxDC&,
                              wxWindow*,
                              const wxAuiNotebookPage&,
                              const wxRect&,
                              int,
                              wxRect* aOutTabRect,
                              wxRect* aOutButtonRect,
                              int* aXExtent)
{
    if (aOutTabRect)
    {
        *aOutTabRect = wxRect();
    }
    if (aOutButtonRect)
    {
        *aOutButtonRect = wxRect();
    }
    if (aXExtent)
    {
        *aXExtent = 0;
    }
}

int HiddenAuiTabArt::DrawPageTab(wxDC&, wxWindow*, wxAuiNotebookPage&, const wxRect&)
{
    return 0;
}

wxSize HiddenAuiTabArt::GetTabSize(wxReadOnlyDC&,
                                   wxWindow*,
                                   const wxString&,
                                   const wxBitmapBundle&,
                                   bool,
                                   int,
                                   int* aXExtent)
{
    if (aXExtent)
    {
        *aXExtent = 0;
    }
    return wxSize(0, 0);
}

wxSize HiddenAuiTabArt::GetPageTabSize(wxReadOnlyDC&,
                                       wxWindow*,
                                       const wxAuiNotebookPage&,
                                       int* aXExtent)
{
    if (aXExtent)
    {
        *aXExtent = 0;
    }
    return wxSize(0, 0);
}

}  // namespace lixteen::wb
