#include "kicad_wb/widgets/mac_widgets_internal.h"
#ifdef __WXOSX__
#include "kicad_wb/lixteen_macos_embed.h"
#endif

#include <wx/list.h>

#include <chrono>

namespace lixteen::wb
{
using namespace mac_widgets_detail;

namespace
{

std::atomic<bool> g_macRuntimeDark{true};

struct PopupDismissGuard
{
    std::chrono::steady_clock::time_point tick{};
    wxPoint                               screenPt{-10000, -10000};
    wxWindow*                             anchor = nullptr;
};

static PopupDismissGuard& LastPopupDismissGuard()
{
    static PopupDismissGuard s_guard;
    return s_guard;
}

class LixteenPopupMenuCard;
class LixteenPopupMenuSession;

struct LixteenPopupLayoutRow
{
    LixteenMenuEntry entry;
    int              yTop = 0;
    int              height = 0;
};

class LixteenPopupMenuSession final : public wxEventFilter
{
public:
    LixteenPopupMenuSession()
    {
        if (wxTheApp)
        {
            wxEvtHandler::AddFilter(this);
            m_filterInstalled = true;
        }
    }

    ~LixteenPopupMenuSession() override
    {
        UninstallFilter();
        DismissAll();
    }

    void UninstallFilter()
    {
        if (m_filterInstalled)
        {
            wxEvtHandler::RemoveFilter(this);
            m_filterInstalled = false;
        }
    }

    void RegisterCard(LixteenPopupMenuCard* aCard);
    void UnregisterCard(LixteenPopupMenuCard* aCard);
    void DismissFromDepth(size_t aDepth);
    void DismissAll();
    int FilterEvent(wxEvent& aEvent) override;

    std::vector<LixteenPopupMenuCard*> m_cards;
    wxWindow*                          m_anchor = nullptr;
    bool                               m_dismissed = false;
    bool                               m_filterInstalled = false;
};

static std::shared_ptr<LixteenPopupMenuSession>& ActivePopupSession()
{
    static std::shared_ptr<LixteenPopupMenuSession> s_session;
    return s_session;
}

class LixteenPopupMenuCard final : public wxPopupWindow
{
public:
    LixteenPopupMenuCard(wxWindow* aParent,
                         std::shared_ptr<LixteenPopupMenuSession> aSession,
                         const std::vector<LixteenMenuEntry>& aEntries,
                         size_t aDepth,
                         const wxPoint& aScreenPos) :
            wxPopupWindow(aParent, wxBORDER_NONE),
            m_session(std::move(aSession)),
            m_depth(aDepth),
            m_hoverTimer(this),
            m_sliderApplyTimer(this)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);

        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        SetBackgroundColour(pal.cardBg);
        SetForegroundColour(pal.textPrimary);

        m_rows.reserve(aEntries.size());
        for (const auto& entry : aEntries)
        {
            LixteenPopupLayoutRow row;
            row.entry = entry;
            m_rows.push_back(std::move(row));
        }

        relayoutForFontPt(LixteenGetUiBaseFontPt(), true, aScreenPos);

#ifdef __WXMSW__
        if (HWND hwnd = static_cast<HWND>(GetHWND()))
        {
            // Authentic macOS Sequoia full rounded corners on every popup & submenu card
            const DWM_WINDOW_CORNER_PREFERENCE roundPref = DWMWCP_ROUND;
            ::DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */,
                                    &roundPref, sizeof(roundPref));
            const COLORREF borderRef = RGB(pal.hairline.Red(), pal.hairline.Green(), pal.hairline.Blue());
            ::DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */,
                                    &borderRef, sizeof(borderRef));
        }
#elif defined(__WXOSX__)
        LixteenMacApplyRoundedPopupChrome(this, 10.0);
#endif

        Bind(wxEVT_PAINT, &LixteenPopupMenuCard::onPaint, this);
        Bind(wxEVT_MOTION, &LixteenPopupMenuCard::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, &LixteenPopupMenuCard::onLeave, this);
        Bind(wxEVT_LEFT_DOWN, &LixteenPopupMenuCard::onLeftDown, this);
        Bind(wxEVT_LEFT_UP, &LixteenPopupMenuCard::onLeftUp, this);
        Bind(wxEVT_MOUSE_CAPTURE_LOST, &LixteenPopupMenuCard::onCaptureLost, this);
        Bind(wxEVT_MOUSEWHEEL, &LixteenPopupMenuCard::onMouseWheel, this);
        Bind(wxEVT_TIMER, &LixteenPopupMenuCard::onHoverTimer, this, m_hoverTimer.GetId());
        Bind(wxEVT_TIMER, &LixteenPopupMenuCard::onSliderApplyTimer, this, m_sliderApplyTimer.GetId());

        if (m_session)
        {
            m_session->RegisterCard(this);
        }
        Show();
        Raise();
    }

    ~LixteenPopupMenuCard() override
    {
        m_closing = true;
        m_hoverTimer.Stop();
        m_sliderApplyTimer.Stop();
        if (HasCapture())
        {
            ReleaseMouse();
        }
        if (m_session)
        {
            m_session->UnregisterCard(this);
            m_session.reset();
        }
    }

    bool IsClosing() const
    {
        return m_closing || IsBeingDeleted();
    }

    bool SetSliderValue(double aValue)
    {
        if (m_closing || IsBeingDeleted())
        {
            return false;
        }
        for (int i = 0; i < static_cast<int>(m_rows.size()); ++i)
        {
            if (m_rows[static_cast<size_t>(i)].entry.kind == LixteenMenuEntry::Kind::Slider)
            {
                updateSliderRowValue(i, aValue, true);
                return true;
            }
        }
        return false;
    }

    void ReplaceEntriesInPlace(const std::vector<LixteenMenuEntry>& aEntries)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        if (m_session)
        {
            m_session->DismissFromDepth(m_depth + 1);
        }
        m_hoverTimer.Stop();
        m_sliderApplyTimer.Stop();
        m_hoverIndex          = -1;
        m_hoverTrailingRow    = -1;
        m_openSubmenuRow      = -1;
        m_draggingSliderRow   = -1;
        m_hoverSliderTrackRow = -1;
        m_hoverSliderResetRow = -1;
        m_hoverSegmentRow     = -1;
        m_hoverSegmentIdx     = -1;
        m_rows.clear();
        m_rows.reserve(aEntries.size());
        for (const auto& entry : aEntries)
        {
            LixteenPopupLayoutRow row;
            row.entry = entry;
            m_rows.push_back(std::move(row));
        }
        relayoutForFontPt(m_popupBasePt, false);
        Refresh(false);
    }

    void CloseCard()
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        m_closing = true;
        m_session.reset();
        m_hoverTimer.Stop();
        m_sliderApplyTimer.Stop();
        if (HasCapture())
        {
            ReleaseMouse();
        }
        if (m_pendingSliderCommit && m_pendingSliderRow >= 0 &&
            m_pendingSliderRow < static_cast<int>(m_rows.size()))
        {
            const auto& r = m_rows[static_cast<size_t>(m_pendingSliderRow)];
            m_pendingSliderCommit = false;
            if (r.entry.onSliderChanged)
            {
                r.entry.onSliderChanged(r.entry.sliderValue, true);
            }
        }
        Hide();
        // wxPopupWindow inherits from wxNonOwnedWindow (NOT wxTopLevelWindow), so calling
        // wxWindowBase::Destroy() would execute `delete this` synchronously while event
        // handlers / FilterEvent are still unwinding inside wxEvtHandler::TryHereOnly!
        if (!wxPendingDelete.Member(this))
        {
            wxPendingDelete.Append(this);
        }
    }

private:
    int scalePopupDip(int aDip) const
    {
        return std::max(1, static_cast<int>(std::lround(static_cast<double>(aDip) * m_popupScale)));
    }

    wxFont makePopupFontForPt(double aBasePt, wxFontWeight aWeight, double aDeltaPt) const
    {
        return LixteenMakeUiFontForBasePt(aBasePt, aWeight, aDeltaPt);
    }

    wxFont makePopupFont(wxFontWeight aWeight, double aDeltaPt) const
    {
        return makePopupFontForPt(m_popupBasePt, aWeight, aDeltaPt);
    }

    void relayoutForFontPt(double aBasePt, bool aInitialPos, const wxPoint& aPreferredPos = wxPoint())
    {
        m_popupBasePt   = std::clamp(std::round(aBasePt * 10.0) / 10.0,
                                     kLixteenUiFontMinPt, kLixteenUiFontMaxPt);
        m_previewBasePt = m_popupBasePt;
        m_popupScale    = std::clamp(1.0 + (m_popupBasePt - 10.0) * 0.085, 0.88, 1.40);

        const wxFont mainFont    = makePopupFont(wxFONTWEIGHT_NORMAL, -0.5);
        const wxFont checkedFont = makePopupFont(wxFONTWEIGHT_BOLD, -0.5);
        const wxFont secFont     = makePopupFont(wxFONTWEIGHT_BOLD, -1.5);
        const wxFont tickFont    = makePopupFont(wxFONTWEIGHT_NORMAL, -2.0);
        const wxFont resetFont   = makePopupFont(wxFONTWEIGHT_BOLD, -2.0);
        SetFont(mainFont);

        wxInfoDC dc(this);
        int  maxLabelW    = FromDIP(scalePopupDip(124));
        int  maxHintW     = 0;
        int  minSliderW   = 0;
        bool hasSubmenu       = false;
        bool hasCheckCol      = false;
        bool hasIconCol       = false;
        bool hasSliderRow     = false;
        bool hasTrailingClose = false;
        bool hasStatusDot     = false;

        for (const auto& row : m_rows)
        {
            const auto& entry = row.entry;
            if (entry.kind == LixteenMenuEntry::Kind::Action ||
                entry.kind == LixteenMenuEntry::Kind::Submenu)
            {
                if (entry.checkable)
                {
                    hasCheckCol = true;
                }
                if (entry.icon != MacIconId::None || entry.swatchColor.IsOk())
                {
                    hasIconCol = true;
                }
                if (entry.kind == LixteenMenuEntry::Kind::Submenu)
                {
                    hasSubmenu = true;
                }
                if (entry.trailingCloseAction)
                {
                    hasTrailingClose = true;
                }
                if (entry.statusDotColor.IsOk())
                {
                    hasStatusDot = true;
                }
                int tw = 0, th = 0;
                dc.SetFont(((entry.checkable && entry.checked) || entry.isGroupHeader) ? checkedFont : mainFont);
                dc.GetTextExtent(entry.label, &tw, &th);
                maxLabelW = std::max(maxLabelW, tw);
                if (!entry.shortcutHint.IsEmpty())
                {
                    int hw = 0;
                    dc.SetFont(secFont);
                    dc.GetTextExtent(entry.shortcutHint, &hw, &th);
                    maxHintW = std::max(maxHintW, hw);
                }
            }
            else if (entry.kind == LixteenMenuEntry::Kind::SectionHeader)
            {
                int tw = 0, th = 0;
                dc.SetFont(secFont);
                dc.GetTextExtent(entry.label, &tw, &th);
                maxLabelW = std::max(maxLabelW, tw);
            }
            else if (entry.kind == LixteenMenuEntry::Kind::Slider)
            {
                hasSliderRow = true;
                const wxString unitStr = entry.sliderUnit.IsEmpty() ? wxString(wxS("pt")) : entry.sliderUnit;
                const wxString rstLbl  = entry.sliderResetLabel.IsEmpty()
                                             ? wxString::FromUTF8("恢复默认")
                                             : entry.sliderResetLabel;
                const wxString leftLbl = entry.sliderLeftLabel.IsEmpty()
                                             ? wxString::FromUTF8("小")
                                             : entry.sliderLeftLabel;
                const wxString rightLbl = entry.sliderRightLabel.IsEmpty()
                                              ? wxString::FromUTF8("大")
                                              : entry.sliderRightLabel;
                const wxString defTxt = entry.sliderDefaultLabel.IsEmpty()
                                            ? wxString::Format(wxString::FromUTF8("默认 %.1f%s"),
                                                               entry.sliderDefault, unitStr)
                                            : entry.sliderDefaultLabel;
                int lw = 0, lh = 0, vw = 0, vh = 0, rw = 0, rh = 0;
                dc.SetFont(secFont);
                dc.GetTextExtent(entry.label, &lw, &lh);
                dc.SetFont(resetFont);
                dc.GetTextExtent(wxString::Format(wxS("%.1f %s"), entry.sliderMax, unitStr), &vw, &vh);
                dc.GetTextExtent(rstLbl, &rw, &rh);
                const int row1W = FromDIP(24) + lw + FromDIP(7) + (vw + FromDIP(10)) + FromDIP(14) + (rw + FromDIP(12));

                int llw = 0, rlw = 0, mnw = 0, dfw = 0, mxw = 0, dummyH = 0;
                dc.SetFont(secFont);
                dc.GetTextExtent(leftLbl, &llw, &dummyH);
                dc.GetTextExtent(rightLbl, &rlw, &dummyH);
                dc.SetFont(tickFont);
                dc.GetTextExtent(wxString::Format(wxS("%.0f%s"), entry.sliderMin, unitStr), &mnw, &dummyH);
                dc.GetTextExtent(defTxt, &dfw, &dummyH);
                dc.GetTextExtent(wxString::Format(wxS("%.0f%s"), entry.sliderMax, unitStr), &mxw, &dummyH);
                const int row3W = FromDIP(24) + (llw + FromDIP(4)) + (rlw + FromDIP(4)) +
                                  FromDIP(18) + mnw + dfw + mxw + FromDIP(24);
                minSliderW = std::max(minSliderW, std::max(row1W, row3W));
            }
            else if (entry.kind == LixteenMenuEntry::Kind::Segmented)
            {
                hasSliderRow = true;
                int lw = 0, lh = 0, bw = 0, bh = 0, sw = 0, sh = 0;
                dc.SetFont(secFont);
                dc.GetTextExtent(entry.label, &lw, &lh);
                dc.SetFont(resetFont);
                if (!entry.segmentBadge.IsEmpty())
                {
                    dc.GetTextExtent(entry.segmentBadge, &bw, &bh);
                }
                const int hdrW = FromDIP(24) + lw + FromDIP(12) + (bw > 0 ? (bw + FromDIP(14)) : 0);

                int segSumW = FromDIP(28);
                for (const auto& sl : entry.segmentLabels)
                {
                    int ttw = 0, tth = 0;
                    dc.GetTextExtent(sl, &ttw, &tth);
                    segSumW += ttw + FromDIP(16);
                }

                int subW = 0;
                if (!entry.segmentSubtitle.IsEmpty())
                {
                    dc.SetFont(tickFont);
                    dc.GetTextExtent(entry.segmentSubtitle, &sw, &sh);
                    subW = FromDIP(24) + sw;
                }
                minSliderW = std::max(minSliderW, std::max({hdrW, segSumW, subW}));
            }
        }

        m_leftPad        = FromDIP(10);
        m_checkW         = hasCheckCol ? FromDIP(scalePopupDip(16)) : 0;
        m_iconW          = hasIconCol ? FromDIP(scalePopupDip(20)) : 0;
        m_glyphW         = m_checkW + m_iconW;
        m_hintGap        = (maxHintW > 0) ? FromDIP(20) : 0;
        m_statusDotW     = hasStatusDot ? FromDIP(scalePopupDip(16)) : 0;
        m_trailingCloseW = hasTrailingClose ? FromDIP(scalePopupDip(26)) : 0;
        m_subGap         = hasSubmenu ? FromDIP(16) : 0;
        m_rightPad       = FromDIP(11);
        m_hintWidth      = maxHintW;

        const int minCardW = std::max(
            hasSliderRow ? FromDIP(scalePopupDip(272)) : FromDIP(scalePopupDip(192)),
            minSliderW);
        const int width = std::clamp(
            m_leftPad + m_glyphW + maxLabelW + m_hintGap + m_hintWidth + m_statusDotW + m_trailingCloseW + m_subGap + m_rightPad,
            minCardW, FromDIP(scalePopupDip(580)));

        const int topBottomPad = FromDIP(5);
        int       y            = topBottomPad;
        for (auto& row : m_rows)
        {
            row.yTop = y;
            switch (row.entry.kind)
            {
                case LixteenMenuEntry::Kind::Separator:
                    row.height = FromDIP(8);
                    break;
                case LixteenMenuEntry::Kind::SectionHeader:
                    row.height = FromDIP(scalePopupDip(23));
                    break;
                case LixteenMenuEntry::Kind::Slider:
                    row.height = FromDIP(scalePopupDip(74));
                    break;
                case LixteenMenuEntry::Kind::Segmented:
                    row.height = FromDIP(scalePopupDip(76));
                    break;
                case LixteenMenuEntry::Kind::Action:
                case LixteenMenuEntry::Kind::Submenu:
                default:
                    row.height = FromDIP(scalePopupDip(27));
                    break;
            }
            y += row.height;
        }
        m_contentHeight = y + topBottomPad;

        const wxPoint refPt = aInitialPos ? aPreferredPos : GetScreenPosition();
        int dispIdx = wxDisplay::GetFromPoint(refPt);
        if (dispIdx == wxNOT_FOUND)
        {
            dispIdx = wxDisplay::GetFromWindow(GetParent() ? GetParent() : static_cast<wxWindow*>(this));
        }
        wxDisplay disp(dispIdx != wxNOT_FOUND ? static_cast<unsigned>(dispIdx) : 0U);
        const wxRect work   = disp.GetClientArea();
        const int    maxH   = std::max(FromDIP(160), work.GetHeight() - FromDIP(20));
        int          height = std::min(m_contentHeight, maxH);

        wxPoint finalPos;
        if (aInitialPos)
        {
            finalPos = aPreferredPos;
            m_anchorRightAligned = (aPreferredPos.x + width > work.GetRight() - FromDIP(24));
            if (finalPos.x + width > work.GetRight())
            {
                finalPos.x = std::max(work.GetLeft() + FromDIP(6), work.GetRight() - width - FromDIP(6));
            }
            if (finalPos.x < work.GetLeft())
            {
                finalPos.x = work.GetLeft() + FromDIP(6);
            }
            if (finalPos.y + height > work.GetBottom() - FromDIP(6))
            {
                // Flip cleanly ABOVE the anchor point so bottom-edge triggers (like the Grid picker)
                // open upward and NEVER overlap the trigger button under the user's cursor.
                const int availAbove = aPreferredPos.y - work.GetTop() - FromDIP(12);
                if (availAbove >= FromDIP(180))
                {
                    height     = std::min(m_contentHeight, availAbove);
                    finalPos.y = aPreferredPos.y - height - FromDIP(6);
                }
                else
                {
                    finalPos.y = std::max(work.GetTop() + FromDIP(6), work.GetBottom() - height - FromDIP(6));
                }
            }
            if (finalPos.y < work.GetTop())
            {
                finalPos.y = work.GetTop() + FromDIP(6);
            }
            m_anchorScreenLeft  = finalPos.x;
            m_anchorScreenRight = finalPos.x + width;
            m_anchorScreenTop   = finalPos.y;
        }
        else
        {
            finalPos.x = m_anchorRightAligned ? (m_anchorScreenRight - width) : m_anchorScreenLeft;
            finalPos.y = m_anchorScreenTop;
            if (finalPos.x + width > work.GetRight() - FromDIP(6))
            {
                finalPos.x = work.GetRight() - width - FromDIP(6);
            }
            if (finalPos.x < work.GetLeft() + FromDIP(6))
            {
                finalPos.x = work.GetLeft() + FromDIP(6);
            }
            if (finalPos.y + height > work.GetBottom() - FromDIP(6))
            {
                finalPos.y = work.GetBottom() - height - FromDIP(6);
            }
            if (finalPos.y < work.GetTop() + FromDIP(6))
            {
                finalPos.y = work.GetTop() + FromDIP(6);
            }
        }

        m_maxScrollY = std::max(0, m_contentHeight - height);
        m_scrollY    = std::clamp(m_scrollY, 0, m_maxScrollY);
        SetSize(finalPos.x, finalPos.y, width, height);
    }

    struct SliderGeom
    {
        wxRect resetRect;
        wxRect leftLblRect;
        wxRect rightLblRect;
        wxRect trackRect;
        wxRect trackHitRect;
        int    topRowY = 0;
        int    trackCenterY = 0;
        int    ticksY = 0;
        int    thumbX = 0;
        int    defaultX = 0;
    };

    SliderGeom computeSliderGeom(int aRowIdx, int aCardW) const
    {
        SliderGeom g;
        if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_rows.size()))
        {
            return g;
        }
        const auto& r  = m_rows[static_cast<size_t>(aRowIdx)];
        const int   ry = r.yTop - m_scrollY;
        const int   padX = FromDIP(12);

        wxInfoDC dc(const_cast<LixteenPopupMenuCard*>(this));
        const wxFont smallBold = makePopupFont(wxFONTWEIGHT_BOLD, -1.5);
        const wxFont resetFont = makePopupFont(wxFONTWEIGHT_BOLD, -2.0);

        // Top sub-row: label + value badge on left, clickable "恢复默认" pill on right
        g.topRowY = ry + FromDIP(scalePopupDip(6));
        const wxString rstLbl = r.entry.sliderResetLabel.IsEmpty()
                                    ? wxString::FromUTF8("恢复默认")
                                    : r.entry.sliderResetLabel;
        dc.SetFont(resetFont);
        int rw = 0, rh = 0;
        dc.GetTextExtent(rstLbl, &rw, &rh);
        const int rstPillW = rw + FromDIP(12);
        const int rstPillH = std::max(rh + FromDIP(5), FromDIP(scalePopupDip(19)));
        g.resetRect = wxRect(aCardW - padX - rstPillW, g.topRowY - FromDIP(1), rstPillW, rstPillH);

        // Middle interactive track row: [小] ----(●)---- [大]
        g.trackCenterY = ry + FromDIP(scalePopupDip(39));
        const wxString leftLbl = r.entry.sliderLeftLabel.IsEmpty()
                                     ? wxString::FromUTF8("小")
                                     : r.entry.sliderLeftLabel;
        const wxString rightLbl = r.entry.sliderRightLabel.IsEmpty()
                                      ? wxString::FromUTF8("大")
                                      : r.entry.sliderRightLabel;
        dc.SetFont(smallBold);
        int lw = 0, lh = 0, rlw = 0, rlh = 0;
        dc.GetTextExtent(leftLbl, &lw, &lh);
        dc.GetTextExtent(rightLbl, &rlw, &rlh);

        g.leftLblRect  = wxRect(padX, g.trackCenterY - FromDIP(11), lw + FromDIP(4), FromDIP(22));
        g.rightLblRect = wxRect(aCardW - padX - rlw - FromDIP(4), g.trackCenterY - FromDIP(11),
                                rlw + FromDIP(4), FromDIP(22));

        const int trackH = std::max(4, FromDIP(6));
        const int tx1    = g.leftLblRect.GetRight() + FromDIP(9);
        const int tx2    = g.rightLblRect.GetLeft() - FromDIP(9);
        const int tw     = std::max(FromDIP(60), tx2 - tx1);
        g.trackRect      = wxRect(tx1, g.trackCenterY - trackH / 2, tw, trackH);
        g.trackHitRect   = wxRect(tx1 - FromDIP(8), g.trackCenterY - FromDIP(13),
                                  tw + FromDIP(16), FromDIP(26));

        const double span = std::max(0.1, r.entry.sliderMax - r.entry.sliderMin);
        const double frac = (m_draggingSliderRow == aRowIdx && m_dragVisualFrac >= 0.0)
                                ? std::clamp(m_dragVisualFrac, 0.0, 1.0)
                                : std::clamp((r.entry.sliderValue - r.entry.sliderMin) / span, 0.0, 1.0);
        const double dFrac = std::clamp((r.entry.sliderDefault - r.entry.sliderMin) / span, 0.0, 1.0);
        g.thumbX   = tx1 + static_cast<int>(std::lround(frac * static_cast<double>(tw)));
        g.defaultX = tx1 + static_cast<int>(std::lround(dFrac * static_cast<double>(tw)));
        g.ticksY   = ry + FromDIP(scalePopupDip(53));
        return g;
    }

    int hitTestSliderRow(const wxPoint& aPos) const
    {
        if (!GetClientRect().Contains(aPos))
        {
            return -1;
        }
        const int cy = aPos.y + m_scrollY;
        for (int i = 0; i < static_cast<int>(m_rows.size()); ++i)
        {
            const auto& r = m_rows[static_cast<size_t>(i)];
            if (r.entry.kind == LixteenMenuEntry::Kind::Slider && r.entry.enabled &&
                cy >= r.yTop && cy < r.yTop + r.height)
            {
                return i;
            }
        }
        return -1;
    }

    struct SegmentedGeom
    {
        wxRect              pillTrackRect;
        std::vector<wxRect> segRects;
        int                 topRowY   = 0;
        int                 subtitleY = 0;
    };

    SegmentedGeom computeSegmentedGeom(int aRowIdx, int aCardW) const
    {
        SegmentedGeom g;
        if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_rows.size()))
        {
            return g;
        }
        const auto& r    = m_rows[static_cast<size_t>(aRowIdx)];
        const int   ry   = r.yTop - m_scrollY;
        const int   padX = FromDIP(12);
        g.topRowY        = ry + FromDIP(scalePopupDip(6));

        const int trackY = ry + FromDIP(scalePopupDip(28));
        const int trackH = FromDIP(scalePopupDip(26));
        const int trackW = std::max(FromDIP(120), aCardW - padX * 2);
        g.pillTrackRect  = wxRect(padX, trackY, trackW, trackH);
        g.subtitleY      = ry + FromDIP(scalePopupDip(57));

        const size_t n = r.entry.segmentLabels.size();
        if (n > 0)
        {
            const int inset  = FromDIP(2);
            const int innerX = trackW > inset * 2 ? (padX + inset) : padX;
            const int innerW = std::max(1, trackW - inset * 2);
            const int innerY = trackY + inset;
            const int innerH = std::max(1, trackH - inset * 2);
            g.segRects.reserve(n);
            for (size_t i = 0; i < n; ++i)
            {
                const int x1 = innerX + static_cast<int>((static_cast<long long>(innerW) * i) / n);
                const int x2 = innerX + static_cast<int>((static_cast<long long>(innerW) * (i + 1)) / n);
                g.segRects.emplace_back(x1, innerY, std::max(1, x2 - x1), innerH);
            }
        }
        return g;
    }

    int hitTestSegmentedRow(const wxPoint& aPos, int* aOutSegIdx = nullptr) const
    {
        if (aOutSegIdx)
        {
            *aOutSegIdx = -1;
        }
        if (!GetClientRect().Contains(aPos))
        {
            return -1;
        }
        const int cy = aPos.y + m_scrollY;
        for (int i = 0; i < static_cast<int>(m_rows.size()); ++i)
        {
            const auto& r = m_rows[static_cast<size_t>(i)];
            if (r.entry.kind == LixteenMenuEntry::Kind::Segmented && r.entry.enabled &&
                cy >= r.yTop && cy < r.yTop + r.height)
            {
                if (aOutSegIdx)
                {
                    const SegmentedGeom g = computeSegmentedGeom(i, GetClientSize().x);
                    for (int s = 0; s < static_cast<int>(g.segRects.size()); ++s)
                    {
                        if (g.segRects[static_cast<size_t>(s)].Contains(aPos))
                        {
                            *aOutSegIdx = s;
                            break;
                        }
                    }
                }
                return i;
            }
        }
        return -1;
    }

    double sliderFracFromX(int aRowIdx, int aX) const
    {
        if (m_draggingSliderRow == aRowIdx && m_dragTrackWidth > 0)
        {
            const int screenX = ClientToScreen(wxPoint(aX, 0)).x;
            return std::clamp(
                static_cast<double>(screenX - m_dragTrackScreenX) / static_cast<double>(m_dragTrackWidth),
                0.0, 1.0);
        }
        const SliderGeom g = computeSliderGeom(aRowIdx, GetClientSize().x);
        return std::clamp(
            static_cast<double>(aX - g.trackRect.x) / static_cast<double>(std::max(1, g.trackRect.width)),
            0.0, 1.0);
    }

    double sliderValueFromFrac(int aRowIdx, double aFrac) const
    {
        const auto&  r    = m_rows[static_cast<size_t>(aRowIdx)];
        const double frac = std::clamp(aFrac, 0.0, 1.0);
        const double raw  = r.entry.sliderMin + frac * (r.entry.sliderMax - r.entry.sliderMin);
        return std::clamp(std::round(raw * 10.0) / 10.0, r.entry.sliderMin, r.entry.sliderMax);
    }

    double sliderValueFromX(int aRowIdx, int aX) const
    {
        return sliderValueFromFrac(aRowIdx, sliderFracFromX(aRowIdx, aX));
    }

    void updateSliderRowValue(int aRowIdx, double aNewVal, bool aImmediateCommit, double aVisualFrac = -1.0)
    {
        if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_rows.size()))
        {
            return;
        }
        auto&        r       = m_rows[static_cast<size_t>(aRowIdx)];
        const double clamped = std::clamp(std::round(aNewVal * 10.0) / 10.0,
                                          r.entry.sliderMin, r.entry.sliderMax);
        const bool   valChanged  = (std::abs(clamped - r.entry.sliderValue) >= 0.05);
        const bool   fracChanged = (aVisualFrac >= 0.0) &&
                                   (std::abs(aVisualFrac - m_dragVisualFrac) >= 0.001);
        r.entry.sliderValue = clamped;
        const bool isFontSlider = r.entry.sliderUnit.IsEmpty() || r.entry.sliderUnit.IsSameAs(wxS("pt"), false);

        if (aImmediateCommit)
        {
            // Commit path (mouse release, click on 小/大/恢复默认, mouse wheel, or autotest):
            // Crisp one-shot popup relayout + single full-workbench update.
            m_dragVisualFrac = -1.0;
            m_sliderApplyTimer.Stop();
            m_pendingSliderCommit = false;
            m_pendingSliderRow    = -1;
            if (isFontSlider)
            {
                relayoutForFontPt(clamped, false);
            }
            Refresh(false);
            if (r.entry.onSliderChanged)
            {
                r.entry.onSliderChanged(clamped, true);
            }
            return;
        }

        // Silky 60-144Hz active drag path:
        //  - Keep popup window geometry & track rock-solid (zero SetSize jitter under cursor)
        //  - Never invoke heavy full-workbench SetUiFontPt() mid-drag (defer cleanly to mouse-up)
        //  - Use continuous floating-point m_dragVisualFrac for 1:1 cursor-locked thumb motion
        //  - Smoothly live-scale popup label preview fonts inside stationary rows
        //  - Use coalesced Refresh(false) ONLY (never blocking synchronous Update() inside WM_MOUSEMOVE)
        if (aVisualFrac >= 0.0)
        {
            m_dragVisualFrac = std::clamp(aVisualFrac, 0.0, 1.0);
        }
        if (isFontSlider)
        {
            const double rawPt = (m_dragVisualFrac >= 0.0)
                                     ? (r.entry.sliderMin + m_dragVisualFrac * (r.entry.sliderMax - r.entry.sliderMin))
                                     : clamped;
            m_previewBasePt = std::clamp(rawPt, kLixteenUiFontMinPt, kLixteenUiFontMaxPt);
        }
        m_pendingSliderCommit = true;
        m_pendingSliderRow    = aRowIdx;
        if (valChanged || fracChanged)
        {
            Refresh(false);
        }
    }

    void onSliderApplyTimer(wxTimerEvent&)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        // Reserved; heavy workbench relayout is intentionally deferred to drag release for 60-144fps smoothness.
    }

    void onLeftDown(wxMouseEvent& aEvt)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        m_mousePressedInside = true;
        const wxPoint pos = aEvt.GetPosition();
        const int sIdx = hitTestSliderRow(pos);
        if (sIdx >= 0)
        {
            const auto&      r = m_rows[static_cast<size_t>(sIdx)];
            const SliderGeom g = computeSliderGeom(sIdx, GetClientSize().x);
            if (g.resetRect.Contains(pos))
            {
                updateSliderRowValue(sIdx, r.entry.sliderDefault, true);
                return;
            }
            if (g.leftLblRect.Contains(pos))
            {
                updateSliderRowValue(sIdx, r.entry.sliderValue - 0.5, true);
                return;
            }
            if (g.rightLblRect.Contains(pos))
            {
                updateSliderRowValue(sIdx, r.entry.sliderValue + 0.5, true);
                return;
            }
            if (g.trackHitRect.Contains(pos))
            {
                const wxPoint trackScr = ClientToScreen(wxPoint(g.trackRect.x, 0));
                m_dragTrackScreenX     = trackScr.x;
                m_dragTrackWidth       = std::max(1, g.trackRect.width);
                m_draggingSliderRow    = sIdx;
                if (!HasCapture())
                {
                    CaptureMouse();
                }
                const double frac = sliderFracFromX(sIdx, pos.x);
                const double val  = sliderValueFromFrac(sIdx, frac);
                updateSliderRowValue(sIdx, val, false, frac);
                return;
            }
            return;
        }
        int segIdx = -1;
        const int segRow = hitTestSegmentedRow(pos, &segIdx);
        if (segRow >= 0)
        {
            if (segIdx >= 0)
            {
                auto& r = m_rows[static_cast<size_t>(segRow)];
                if (segIdx < static_cast<int>(r.entry.segmentLabels.size()))
                {
                    r.entry.segmentIndex = segIdx;
                    if (r.entry.onSegmentChanged)
                    {
                        const wxString newSub = r.entry.onSegmentChanged(segIdx);
                        if (!newSub.IsEmpty())
                        {
                            r.entry.segmentSubtitle = newSub;
                        }
                    }
                    Refresh(false);
                }
            }
            return;
        }
        aEvt.Skip();
    }

    void onCaptureLost(wxMouseCaptureLostEvent&)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        if (m_draggingSliderRow >= 0 && m_draggingSliderRow < static_cast<int>(m_rows.size()))
        {
            const double val = m_rows[static_cast<size_t>(m_draggingSliderRow)].entry.sliderValue;
            const int    row = m_draggingSliderRow;
            m_draggingSliderRow = -1;
            m_dragTrackWidth    = 0;
            m_dragVisualFrac    = -1.0;
            updateSliderRowValue(row, val, true);
        }
    }
    wxRect trailingCloseRectForRow(int aRowIdx, int aCardW) const
    {
        if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_rows.size()))
        {
            return {};
        }
        const auto& r = m_rows[static_cast<size_t>(aRowIdx)];
        if (!r.entry.trailingCloseAction || !r.entry.enabled)
        {
            return {};
        }
        const int ry    = r.yTop - m_scrollY;
        const int btnSz = FromDIP(scalePopupDip(18));
        const int bx    = aCardW - m_rightPad - m_subGap - btnSz;
        const int by    = ry + (r.height - btnSz) / 2;
        return wxRect(bx, by, btnSz, btnSz);
    }

    int hitTestRow(const wxPoint& aPos) const
    {
        if (!GetClientRect().Contains(aPos))
        {
            return -1;
        }
        const int cy = aPos.y + m_scrollY;
        for (int i = 0; i < static_cast<int>(m_rows.size()); ++i)
        {
            const auto& r = m_rows[static_cast<size_t>(i)];
            if (cy >= r.yTop && cy < r.yTop + r.height)
            {
                if ((r.entry.kind == LixteenMenuEntry::Kind::Action ||
                     r.entry.kind == LixteenMenuEntry::Kind::Submenu) &&
                    r.entry.enabled)
                {
                    return i;
                }
                return -1;
            }
        }
        return -1;
    }

    void openSubmenuForRow(int aRowIdx)
    {
        if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_rows.size()))
        {
            return;
        }
        const auto& r = m_rows[static_cast<size_t>(aRowIdx)];
        if (r.entry.kind != LixteenMenuEntry::Kind::Submenu || r.entry.children.empty() || !m_session)
        {
            return;
        }
        if (m_openSubmenuRow == aRowIdx)
        {
            return;
        }

        m_session->DismissFromDepth(m_depth + 1);
        m_openSubmenuRow = aRowIdx;
        Refresh(false);

        const wxPoint origin = GetScreenPosition();
        const wxSize  sz     = GetSize();
        const int     itemY  = origin.y + r.yTop - m_scrollY - FromDIP(4);
        wxPoint       subPos(origin.x + sz.x - FromDIP(2), itemY);

        wxDisplay disp(wxDisplay::GetFromWindow(this) != wxNOT_FOUND
                               ? wxDisplay::GetFromWindow(this)
                               : 0);
        const wxRect work = disp.GetClientArea();
        if (subPos.x + FromDIP(220) > work.GetRight())
        {
            subPos.x = origin.x - FromDIP(220);
        }

        new LixteenPopupMenuCard(this, m_session, r.entry.children, m_depth + 1, subPos);
    }

    void onMotion(wxMouseEvent& aEvt)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        const wxPoint pos = aEvt.GetPosition();
        if (m_draggingSliderRow >= 0)
        {
            const double frac = sliderFracFromX(m_draggingSliderRow, pos.x);
            const double val  = sliderValueFromFrac(m_draggingSliderRow, frac);
            updateSliderRowValue(m_draggingSliderRow, val, false, frac);
            return;
        }

        const int sIdx = hitTestSliderRow(pos);
        int nextTrackHover = -1;
        int nextResetHover = -1;
        if (sIdx >= 0)
        {
            const SliderGeom g = computeSliderGeom(sIdx, GetClientSize().x);
            if (g.resetRect.Contains(pos))
            {
                nextResetHover = sIdx;
            }
            else if (g.trackHitRect.Contains(pos) || g.leftLblRect.Contains(pos) ||
                     g.rightLblRect.Contains(pos))
            {
                nextTrackHover = sIdx;
            }
        }
        const bool sliderHoverChanged =
            (nextTrackHover != m_hoverSliderTrackRow) || (nextResetHover != m_hoverSliderResetRow);
        m_hoverSliderTrackRow = nextTrackHover;
        m_hoverSliderResetRow = nextResetHover;

        int nextSegIdx = -1;
        const int nextSegRow = hitTestSegmentedRow(pos, &nextSegIdx);
        const bool segHoverChanged =
            (nextSegRow != m_hoverSegmentRow) || (nextSegIdx != m_hoverSegmentIdx);
        m_hoverSegmentRow = nextSegRow;
        m_hoverSegmentIdx = nextSegIdx;

        const int idx = hitTestRow(pos);
        int nextTrailingHover = -1;
        if (idx >= 0)
        {
            const wxRect closeRc = trailingCloseRectForRow(idx, GetClientSize().x);
            if (!closeRc.IsEmpty() && closeRc.Contains(pos))
            {
                nextTrailingHover = idx;
            }
        }
        const bool trailingHoverChanged = (nextTrailingHover != m_hoverTrailingRow);
        m_hoverTrailingRow = nextTrailingHover;
        if (trailingHoverChanged)
        {
            if (nextTrailingHover >= 0 && nextTrailingHover < static_cast<int>(m_rows.size()))
            {
                const wxString tip = m_rows[static_cast<size_t>(nextTrailingHover)].entry.trailingCloseTooltip;
                SetToolTip(tip.IsEmpty() ? wxString::FromUTF8("关闭") : tip);
            }
            else
            {
                UnsetToolTip();
            }
        }

        const bool isGroupHdrHover =
            (idx >= 0 && idx < static_cast<int>(m_rows.size()) &&
             m_rows[static_cast<size_t>(idx)].entry.isGroupHeader);
        const bool wantHand = (nextTrackHover >= 0 || nextResetHover >= 0 || nextSegIdx >= 0 ||
                               nextTrailingHover >= 0 || isGroupHdrHover);
        if (wantHand != m_cursorIsHand)
        {
            m_cursorIsHand = wantHand;
            SetCursor(wantHand ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
        }

        if (idx != m_hoverIndex || sliderHoverChanged || segHoverChanged || trailingHoverChanged)
        {
            m_hoverIndex = idx;
            m_hoverTimer.Stop();
            if (idx >= 0)
            {
                const auto& r = m_rows[static_cast<size_t>(idx)];
                if (r.entry.kind == LixteenMenuEntry::Kind::Submenu)
                {
                    m_hoverTimer.StartOnce(70);
                }
                else if (m_session && m_openSubmenuRow >= 0)
                {
                    m_openSubmenuRow = -1;
                    m_session->DismissFromDepth(m_depth + 1);
                }
            }
            Refresh(false);
        }
    }

    void onLeave(wxMouseEvent&)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        if (m_draggingSliderRow >= 0)
        {
            return;
        }
        bool needRefresh = (m_hoverSliderTrackRow != -1 || m_hoverSliderResetRow != -1 ||
                            m_hoverSegmentRow != -1 || m_hoverSegmentIdx != -1 ||
                            m_hoverTrailingRow != -1);
        m_hoverSliderTrackRow = -1;
        m_hoverSliderResetRow = -1;
        m_hoverSegmentRow     = -1;
        m_hoverSegmentIdx     = -1;
        if (m_hoverTrailingRow != -1)
        {
            m_hoverTrailingRow = -1;
            UnsetToolTip();
        }
        SetCursor(wxNullCursor);

        if (m_session && m_openSubmenuRow >= 0)
        {
            // Keep ONLY the open submenu's parent row highlighted (eliminates dual-row ghosting!)
            if (m_hoverIndex != m_openSubmenuRow)
            {
                m_hoverIndex = m_openSubmenuRow;
                needRefresh  = true;
            }
            if (needRefresh)
            {
                Refresh(false);
            }
            return;
        }
        if (m_hoverIndex != -1)
        {
            m_hoverIndex = -1;
            needRefresh  = true;
        }
        if (needRefresh)
        {
            Refresh(false);
        }
    }

    void onHoverTimer(wxTimerEvent&)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        if (m_hoverIndex >= 0)
        {
            openSubmenuForRow(m_hoverIndex);
        }
    }

    void onMouseWheel(wxMouseEvent& aEvt)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        const int sIdx = hitTestSliderRow(aEvt.GetPosition());
        if (sIdx >= 0)
        {
            const auto&  r    = m_rows[static_cast<size_t>(sIdx)];
            const double step = (aEvt.GetWheelRotation() > 0) ? 0.5 : -0.5;
            updateSliderRowValue(sIdx, r.entry.sliderValue + step, true);
            return;
        }
        if (m_maxScrollY <= 0)
        {
            return;
        }
        const int delta = (aEvt.GetWheelRotation() > 0) ? -FromDIP(36) : FromDIP(36);
        const int next  = std::clamp(m_scrollY + delta, 0, m_maxScrollY);
        if (next != m_scrollY)
        {
            m_scrollY = next;
            Refresh(false);
        }
    }

    void onLeftUp(wxMouseEvent& aEvt)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        if (m_draggingSliderRow >= 0)
        {
            const int    row  = m_draggingSliderRow;
            const double frac = sliderFracFromX(row, aEvt.GetPosition().x);
            const double val  = sliderValueFromFrac(row, frac);
            m_draggingSliderRow = -1;
            m_dragTrackWidth    = 0;
            m_dragVisualFrac    = -1.0;
            if (HasCapture())
            {
                ReleaseMouse();
            }
            updateSliderRowValue(row, val, true);
            return;
        }
        if (hitTestSliderRow(aEvt.GetPosition()) >= 0 ||
            hitTestSegmentedRow(aEvt.GetPosition()) >= 0)
        {
            m_mousePressedInside = false;
            return;
        }
        if (!m_mousePressedInside)
        {
            // Ignore stray mouse-up left over from clicking the opening trigger button!
            return;
        }
        m_mousePressedInside = false;
        const int idx = hitTestRow(aEvt.GetPosition());
        if (idx < 0 || idx >= static_cast<int>(m_rows.size()))
        {
            return;
        }
        const LixteenMenuEntry entry = m_rows[static_cast<size_t>(idx)].entry;
        if (!entry.enabled)
        {
            return;
        }
        if (entry.kind == LixteenMenuEntry::Kind::Submenu)
        {
            openSubmenuForRow(idx);
            return;
        }

        const wxRect closeRc = trailingCloseRectForRow(idx, GetClientSize().x);
        if (!closeRc.IsEmpty() && closeRc.Contains(aEvt.GetPosition()) && entry.trailingCloseAction)
        {
            auto closeFn   = entry.trailingCloseAction;
            auto rebuildFn = entry.rebuildMenuAfterTrailingClose;
            if (!rebuildFn && m_session)
            {
                m_session->DismissAll();
            }
            wxWeakRef<LixteenPopupMenuCard> selfWeak(this);
            auto runClose = [selfWeak, closeFn = std::move(closeFn),
                             rebuildFn = std::move(rebuildFn)]()
            {
                if (closeFn)
                {
                    closeFn();
                }
                if (rebuildFn)
                {
                    if (auto* self = selfWeak.get(); self && !self->m_closing && !self->IsBeingDeleted())
                    {
                        auto nextEntries = rebuildFn();
                        if (!nextEntries.empty())
                        {
                            self->ReplaceEntriesInPlace(nextEntries);
                        }
                        else if (self->m_session)
                        {
                            self->m_session->DismissAll();
                        }
                    }
                }
            };
            if (wxTheApp)
            {
                wxTheApp->CallAfter(std::move(runClose));
            }
            else
            {
                runClose();
            }
            return;
        }

        if (entry.rebuildMenuAfterAction)
        {
            auto actFn     = entry.action;
            auto rebuildFn = entry.rebuildMenuAfterAction;
            wxWeakRef<LixteenPopupMenuCard> selfWeak(this);
            auto runToggle = [selfWeak, actFn = std::move(actFn),
                              rebuildFn = std::move(rebuildFn)]()
            {
                if (actFn)
                {
                    actFn();
                }
                if (auto* self = selfWeak.get(); self && !self->m_closing && !self->IsBeingDeleted())
                {
                    auto nextEntries = rebuildFn();
                    if (!nextEntries.empty())
                    {
                        self->ReplaceEntriesInPlace(nextEntries);
                    }
                    else if (self->m_session)
                    {
                        self->m_session->DismissAll();
                    }
                }
            };
            if (wxTheApp)
            {
                wxTheApp->CallAfter(std::move(runToggle));
            }
            else
            {
                runToggle();
            }
            return;
        }

        auto fn = entry.action;
        if (m_session)
        {
            m_session->DismissAll();
        }
        if (fn)
        {
            if (wxTheApp)
            {
                wxTheApp->CallAfter(std::move(fn));
            }
            else
            {
                fn();
            }
        }
    }

    void onPaint(wxPaintEvent&)
    {
        if (m_closing || IsBeingDeleted())
        {
            return;
        }
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }

        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.cardBg));
        dc.Clear();

        std::vector<CrispTextRun> textRuns;
        {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // During active slider drag, live-scale popup labels gently inside the stationary card
        // so the user gets silky instant visual font feedback without shifting the slider track.
        const double liveLabelPt = (m_draggingSliderRow >= 0)
                                       ? std::clamp(m_previewBasePt,
                                                    std::max(kLixteenUiFontMinPt, m_popupBasePt - 2.2),
                                                    std::min(kLixteenUiFontMaxPt, m_popupBasePt + 2.2))
                                       : m_popupBasePt;
        const wxFont mainFont    = makePopupFontForPt(liveLabelPt, wxFONTWEIGHT_NORMAL, -0.5);
        const wxFont checkedFont = makePopupFontForPt(liveLabelPt, wxFONTWEIGHT_BOLD, -0.5);
        const wxFont secFont     = makePopupFontForPt(liveLabelPt, wxFONTWEIGHT_BOLD, -1.5);
        const wxFont hintFont    = makePopupFontForPt(liveLabelPt, wxFONTWEIGHT_NORMAL, -1.0);
        const wxFont tickFont    = makePopupFont(wxFONTWEIGHT_NORMAL, -2.0);
        const wxFont resetFont   = makePopupFont(wxFONTWEIGHT_BOLD, -2.0);

        for (int i = 0; i < static_cast<int>(m_rows.size()); ++i)
        {
            const auto& r  = m_rows[static_cast<size_t>(i)];
            const int   ry = r.yTop - m_scrollY;
            if (ry + r.height < 0 || ry > sz.y)
            {
                continue;
            }

            if (r.entry.kind == LixteenMenuEntry::Kind::Separator)
            {
                const double ly = static_cast<double>(ry) + static_cast<double>(r.height) * 0.5;
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                gc->StrokeLine(FromDIP(12), ly, static_cast<double>(sz.x - FromDIP(12)), ly);
                continue;
            }

            if (r.entry.kind == LixteenMenuEntry::Kind::SectionHeader)
            {
                int twI = 0;
                int thI = 0;
                dc.SetFont(secFont);
                dc.GetTextExtent(r.entry.label, &twI, &thI);
                textRuns.push_back({r.entry.label, secFont, pal.textSecondary,
                                    FromDIP(12),
                                    static_cast<int>(std::lround(ry + (static_cast<double>(r.height) - thI) * 0.5))});
                continue;
            }

            if (r.entry.kind == LixteenMenuEntry::Kind::Slider)
            {
                const SliderGeom g    = computeSliderGeom(i, sz.x);
                const int        padX = FromDIP(12);
                const bool       isDefault = std::abs(r.entry.sliderValue - r.entry.sliderDefault) < 0.05;
                const bool       hovTrack  = (m_hoverSliderTrackRow == i || m_draggingSliderRow == i);
                const bool       hovReset  = (m_hoverSliderResetRow == i);

                // Row 1: Title + live pt badge pill on left, "恢复默认" button on right
                const wxFont sliderHdrFont = makePopupFont(wxFONTWEIGHT_BOLD, -1.5);
                int lblW = 0, lblH = 0;
                dc.SetFont(sliderHdrFont);
                dc.GetTextExtent(r.entry.label, &lblW, &lblH);
                textRuns.push_back({r.entry.label, sliderHdrFont, pal.textPrimary, padX, g.topRowY});

                const wxString unitStr = r.entry.sliderUnit.IsEmpty() ? wxString(wxS("pt")) : r.entry.sliderUnit;
                const wxString valStr  = wxString::Format(wxS("%.1f %s"), r.entry.sliderValue, unitStr);
                int vw = 0, vh = 0;
                dc.SetFont(resetFont);
                dc.GetTextExtent(valStr, &vw, &vh);
                const int badgeX    = padX + lblW + FromDIP(7);
                const int maxBadgeW = std::max(FromDIP(42), g.resetRect.x - badgeX - FromDIP(6));
                const int badgeW    = std::min(vw + FromDIP(10), maxBadgeW);
                const int badgeH    = std::max(vh + FromDIP(4), FromDIP(scalePopupDip(18)));
                const int badgeY    = g.topRowY + (lblH - badgeH) / 2;
                const bool draggingThis = (m_draggingSliderRow == i);
                const wxColour badgeBg  = draggingThis
                                              ? (pal.dark ? wxColour(30, 74, 134) : wxColour(200, 226, 255))
                                              : pal.accentSoftBg;
                const wxColour badgeFg  = draggingThis
                                              ? (pal.dark ? wxColour(238, 246, 255) : wxColour(0, 58, 150))
                                              : pal.accentSoftFg;
                if (draggingThis)
                {
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                        pal.dark ? wxColour(82, 160, 248) : wxColour(82, 156, 245), 1.0)));
                }
                else
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                }
                gc->SetBrush(gc->CreateBrush(wxBrush(badgeBg)));
                gc->DrawRoundedRectangle(badgeX, badgeY, badgeW, badgeH, badgeH * 0.5);
                textRuns.push_back({valStr, resetFont, badgeFg,
                                    badgeX + (badgeW - vw) / 2, badgeY + (badgeH - vh) / 2});

                const wxString rstLbl = r.entry.sliderResetLabel.IsEmpty()
                                            ? wxString::FromUTF8("恢复默认")
                                            : r.entry.sliderResetLabel;
                int rw = 0, rh = 0;
                dc.SetFont(resetFont);
                dc.GetTextExtent(rstLbl, &rw, &rh);
                const wxColour rstBg = hovReset
                                           ? pal.accent
                                           : (isDefault ? pal.pillSlotBg : pal.accentSoftBg);
                const wxColour rstFg = hovReset
                                           ? *wxWHITE
                                           : (isDefault ? pal.textSecondary : pal.accentSoftFg);
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(rstBg)));
                gc->DrawRoundedRectangle(g.resetRect.x, g.resetRect.y,
                                         g.resetRect.width, g.resetRect.height,
                                         g.resetRect.height * 0.5);
                textRuns.push_back({rstLbl, resetFont, rstFg,
                                    g.resetRect.x + (g.resetRect.width - rw) / 2,
                                    g.resetRect.y + (g.resetRect.height - rh) / 2});

                // Row 2: [小] =====(●)===== [大]
                const wxString leftLbl = r.entry.sliderLeftLabel.IsEmpty()
                                             ? wxString::FromUTF8("小")
                                             : r.entry.sliderLeftLabel;
                const wxString rightLbl = r.entry.sliderRightLabel.IsEmpty()
                                              ? wxString::FromUTF8("大")
                                              : r.entry.sliderRightLabel;
                int ltw = 0, lth = 0, rtw = 0, rth = 0;
                dc.SetFont(sliderHdrFont);
                dc.GetTextExtent(leftLbl, &ltw, &lth);
                dc.GetTextExtent(rightLbl, &rtw, &rth);
                textRuns.push_back({leftLbl, sliderHdrFont, pal.textPrimary,
                                    g.leftLblRect.x + (g.leftLblRect.width - ltw) / 2,
                                    g.trackCenterY - lth / 2});
                textRuns.push_back({rightLbl, sliderHdrFont, pal.textPrimary,
                                    g.rightLblRect.x + (g.rightLblRect.width - rtw) / 2,
                                    g.trackCenterY - rth / 2});

                // Inactive recessed track
                const double trackRad = static_cast<double>(g.trackRect.height) * 0.5;
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.pillSlotBg)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                gc->DrawRoundedRectangle(g.trackRect.x, g.trackRect.y,
                                         g.trackRect.width, g.trackRect.height, trackRad);

                // Active accent fill (left -> thumb)
                const int fillW = std::clamp(g.thumbX - g.trackRect.x, 0, g.trackRect.width);
                if (fillW > 2)
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(pal.accent)));
                    gc->DrawRoundedRectangle(g.trackRect.x, g.trackRect.y,
                                             fillW, g.trackRect.height, trackRad);
                }

                // Default notch tick at 11.5pt midpoint
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.textSecondary, 1.5)));
                gc->StrokeLine(static_cast<double>(g.defaultX),
                               static_cast<double>(g.trackRect.GetBottom() + FromDIP(2)),
                               static_cast<double>(g.defaultX),
                               static_cast<double>(g.trackRect.GetBottom() + FromDIP(6)));

                // Elevated Apple-style circular thumb
                const double thumbR = static_cast<double>(FromDIP(hovTrack ? 8 : 7));
                if (hovTrack)
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(
                        wxColour(pal.accent.Red(), pal.accent.Green(), pal.accent.Blue(), 44))));
                    gc->DrawEllipse(g.thumbX - thumbR - FromDIP(3),
                                    g.trackCenterY - thumbR - FromDIP(3),
                                    (thumbR + FromDIP(3)) * 2.0,
                                    (thumbR + FromDIP(3)) * 2.0);
                }
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.dark ? wxColour(244, 246, 250) : *wxWHITE)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.accent, 2.0)));
                gc->DrawEllipse(g.thumbX - thumbR, g.trackCenterY - thumbR, thumbR * 2.0, thumbR * 2.0);

                // Row 3: Scale captions (9pt / 4K|2K|1080p 默认 xxpt / 14pt)
                const wxString minTxt = wxString::Format(wxS("%.0f%s"), r.entry.sliderMin, unitStr);
                const wxString defTxt = r.entry.sliderDefaultLabel.IsEmpty()
                                            ? wxString::Format(wxString::FromUTF8("默认 %.1f%s"),
                                                               r.entry.sliderDefault, unitStr)
                                            : r.entry.sliderDefaultLabel;
                const wxString maxTxt = wxString::Format(wxS("%.0f%s"), r.entry.sliderMax, unitStr);
                int mnW = 0, mnH = 0, dfW = 0, dfH = 0, mxW = 0, mxH = 0;
                dc.SetFont(tickFont);
                dc.GetTextExtent(minTxt, &mnW, &mnH);
                dc.GetTextExtent(defTxt, &dfW, &dfH);
                dc.GetTextExtent(maxTxt, &mxW, &mxH);
                const int minX = g.trackRect.x;
                const int maxX = g.trackRect.GetRight() - mxW;
                const int defMinX = minX + mnW + FromDIP(6);
                const int defMaxX = std::max(defMinX, maxX - dfW - FromDIP(6));
                const int defX = std::clamp(g.defaultX - dfW / 2, defMinX, defMaxX);
                textRuns.push_back({minTxt, tickFont, pal.textSecondary, minX, g.ticksY});
                textRuns.push_back({defTxt, tickFont, isDefault ? pal.accentSoftFg : pal.textSecondary,
                                    defX, g.ticksY});
                textRuns.push_back({maxTxt, tickFont, pal.textSecondary, maxX, g.ticksY});
                continue;
            }

            if (r.entry.kind == LixteenMenuEntry::Kind::Segmented)
            {
                const SegmentedGeom g    = computeSegmentedGeom(i, sz.x);
                const int           padX = FromDIP(12);

                // Row 1: Title on left + detected GPU hardware badge pill on right
                int lblW = 0, lblH = 0;
                dc.SetFont(secFont);
                dc.GetTextExtent(r.entry.label, &lblW, &lblH);
                textRuns.push_back({r.entry.label, secFont, pal.textPrimary, padX, g.topRowY});

                if (!r.entry.segmentBadge.IsEmpty())
                {
                    int bw = 0, bh = 0;
                    dc.SetFont(resetFont);
                    dc.GetTextExtent(r.entry.segmentBadge, &bw, &bh);
                    const int pillW = bw + FromDIP(12);
                    const int pillH = std::max(bh + FromDIP(4), FromDIP(scalePopupDip(18)));
                    const int pillX = sz.x - padX - pillW;
                    const int pillY = g.topRowY + (lblH - pillH) / 2;
                    wxColour badgeBg = pal.accentSoftBg;
                    wxColour badgeFg = pal.accentSoftFg;
                    if (r.entry.tint != MacSemanticTint::None)
                    {
                        wxColour dummyMain;
                        ResolveSemanticTintColours(pal, r.entry.tint, dummyMain, badgeBg, badgeFg);
                    }
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(badgeBg)));
                    gc->DrawRoundedRectangle(pillX, pillY, pillW, pillH, pillH * 0.5);
                    textRuns.push_back({r.entry.segmentBadge, resetFont, badgeFg,
                                        pillX + (pillW - bw) / 2, pillY + (pillH - bh) / 2});
                }

                // Row 2: Recessed Sequoia segmented pill track + segments
                const double trackRad = static_cast<double>(FromDIP(7));
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.pillSlotBg)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                gc->DrawRoundedRectangle(g.pillTrackRect.x, g.pillTrackRect.y,
                                         g.pillTrackRect.width, g.pillTrackRect.height, trackRad);

                const int segCount = static_cast<int>(g.segRects.size());
                const bool isEyeCareSeg = (pal.mode == LIXTEEN_THEME_MODE::EYECARE);
                const wxColour segActiveBg = pal.dark
                                                 ? wxColour(26, 60, 108)
                                                 : (isEyeCareSeg ? wxColour(200, 224, 246)
                                                                 : wxColour(216, 235, 255));
                const wxColour segActiveBorder = pal.dark
                                                     ? wxColour(82, 160, 248)
                                                     : (isEyeCareSeg ? wxColour(78, 146, 214)
                                                                     : wxColour(82, 156, 245));
                const wxColour segActiveFg = pal.dark
                                                 ? wxColour(238, 246, 255)
                                                 : (isEyeCareSeg ? wxColour(8, 56, 136)
                                                                 : wxColour(0, 58, 150));
                for (int s = 0; s < segCount; ++s)
                {
                    const wxRect& sr     = g.segRects[static_cast<size_t>(s)];
                    const bool    active = (s == r.entry.segmentIndex);
                    const bool    hov    = (!active && m_hoverSegmentRow == i && m_hoverSegmentIdx == s);

                    if (active)
                    {
                        gc->SetBrush(gc->CreateBrush(wxBrush(segActiveBg)));
                        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(segActiveBorder, 1.0)));
                        gc->DrawRoundedRectangle(sr.x + 0.5, sr.y + 0.5,
                                                 std::max(1.0, sr.width - 1.0),
                                                 std::max(1.0, sr.height - 1.0),
                                                 std::max(3.0, trackRad - 2.0));
                    }
                    else if (hov)
                    {
                        gc->SetBrush(gc->CreateBrush(wxBrush(pal.btnHoverBg)));
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->DrawRoundedRectangle(sr.x, sr.y, sr.width, sr.height,
                                                 std::max(3.0, trackRad - 2.0));
                    }

                    const wxString& segText = r.entry.segmentLabels[static_cast<size_t>(s)];
                    const wxFont&   sf      = active ? secFont : resetFont;
                    int             stw = 0, sth = 0;
                    dc.SetFont(sf);
                    dc.GetTextExtent(segText, &stw, &sth);
                    const wxColour segFg = active ? segActiveFg : pal.textPrimary;
                    textRuns.push_back({segText, sf, segFg,
                                        sr.x + (sr.width - stw) / 2,
                                        sr.y + (sr.height - sth) / 2});
                }

                // Row 3: Live effective rendering summary caption
                if (!r.entry.segmentSubtitle.IsEmpty())
                {
                    textRuns.push_back({r.entry.segmentSubtitle, tickFont, pal.textSecondary,
                                        padX, g.subtitleY});
                }
                continue;
            }

            // Never highlight two rows simultaneously in solid blue!
            // While mouse moves over another row before submenu switches, keep only the hovered row solid blue
            // and demote the previously opened submenu parent to a subtle soft highlight.
            const bool hovered = (m_hoverIndex >= 0)
                                     ? (i == m_hoverIndex)
                                     : (i == m_openSubmenuRow && m_openSubmenuRow >= 0);
            const bool mutedOpenParent = (!hovered && i == m_openSubmenuRow && m_openSubmenuRow >= 0);
            // Only explicitly marked destructive actions use danger-red text/hover;
            // ordinary Red/Amber semantic tints color only the muted Morandi icon so
            // dropdown menus (e.g. Power Port / Directive / Dimension) stay calm & refined.
            const bool     isDestructive = r.entry.destructive;
            const wxColour hoverCobalt   = pal.dark ? wxColour(42, 128, 240) : wxColour(18, 108, 226);

            if (hovered && r.entry.enabled)
            {
                const wxColour pillBg = isDestructive ? pal.accentRed : hoverCobalt;
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(pillBg)));
                gc->DrawRoundedRectangle(FromDIP(5), ry + FromDIP(1),
                                         static_cast<double>(sz.x - FromDIP(10)),
                                         static_cast<double>(r.height - FromDIP(2)),
                                         FromDIP(6));
            }
            else if (mutedOpenParent && r.entry.enabled)
            {
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentSoftBg)));
                gc->DrawRoundedRectangle(FromDIP(5), ry + FromDIP(1),
                                         static_cast<double>(sz.x - FromDIP(10)),
                                         static_cast<double>(r.height - FromDIP(2)),
                                         FromDIP(6));
            }
            else if (r.entry.isGroupHeader && r.entry.enabled)
            {
                const wxColour hdrBg =
                    (r.entry.tint == MacSemanticTint::Blue)
                        ? pal.accentSoftBg
                        : pal.pillSlotBg;
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(hdrBg)));
                gc->DrawRoundedRectangle(FromDIP(5), ry + FromDIP(1),
                                         static_cast<double>(sz.x - FromDIP(10)),
                                         static_cast<double>(r.height - FromDIP(2)),
                                         FromDIP(6));
            }

            const wxColour fgCol = !r.entry.enabled
                                           ? pal.textSecondary
                                           : (hovered ? *wxWHITE
                                                      : (isDestructive
                                                             ? pal.accentRed
                                                             : ((r.entry.isGroupHeader &&
                                                                 r.entry.tint == MacSemanticTint::Blue)
                                                                    ? pal.accentSoftFg
                                                                    : pal.textPrimary)));
            const wxColour iconCol = !r.entry.enabled
                                             ? pal.textSecondary
                                             : (hovered ? *wxWHITE
                                                        : (isDestructive
                                                               ? pal.accentRed
                                                               : ResolveMorandiTintColour(pal, r.entry.tint)));
            const wxColour checkCol = hovered ? *wxWHITE : hoverCobalt;

            double cx = m_leftPad;
            // Dedicated check column so checkmarks never replace or hide the item's vector icon
            if (m_checkW > 0)
            {
                if (r.entry.checkable && r.entry.checked)
                {
                    if (r.entry.radio)
                    {
                        const double d = FromDIP(5.5);
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->SetBrush(gc->CreateBrush(wxBrush(checkCol)));
                        gc->DrawEllipse(cx + FromDIP(2.5), ry + (static_cast<double>(r.height) - d) * 0.5, d, d);
                    }
                    else
                    {
                        const double cy = ry + static_cast<double>(r.height) * 0.5;
                        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(checkCol, 1.75).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
                        StrokePts(*gc, {{cx + FromDIP(1.5), cy},
                                        {cx + FromDIP(4.5), cy + FromDIP(3.0)},
                                        {cx + FromDIP(9.8), cy - FromDIP(3.2)}});
                    }
                }
                cx += m_checkW;
            }
            if (m_iconW > 0)
            {
                if (r.entry.swatchColor.IsOk())
                {
                    const double sw = FromDIP(scalePopupDip(10));
                    const double sx = cx + (m_iconW - FromDIP(4) - sw) * 0.5;
                    const double sy = ry + (static_cast<double>(r.height) - sw) * 0.5;
                    gc->SetBrush(gc->CreateBrush(wxBrush(r.entry.swatchColor)));
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                        hovered ? wxColour(255, 255, 255, 190)
                                : (pal.dark ? wxColour(255, 255, 255, 80) : wxColour(0, 0, 0, 70)),
                        1.0)));
                    gc->DrawRoundedRectangle(sx, sy, sw, sw, FromDIP(2.5));
                }
                else if (r.entry.icon != MacIconId::None)
                {
                    const double isz = FromDIP(scalePopupDip(14));
                    DrawMacVectorIcon(*gc, r.entry.icon, cx,
                                      ry + (static_cast<double>(r.height) - isz) * 0.5,
                                      isz, iconCol, 1.5);
                }
                cx += m_iconW;
            }

            const wxFont& rowFont =
                ((r.entry.checkable && r.entry.checked) || r.entry.isGroupHeader) ? checkedFont : mainFont;
            int lwI = 0;
            int lhI = 0;
            dc.SetFont(rowFont);
            dc.GetTextExtent(r.entry.label, &lwI, &lhI);
            textRuns.push_back({r.entry.label, rowFont, fgCol,
                                static_cast<int>(std::lround(cx)),
                                static_cast<int>(std::lround(ry + (static_cast<double>(r.height) - lhI) * 0.5))});

            const int rowTrailingW = r.entry.trailingCloseAction ? m_trailingCloseW : 0;
            const int rowDotW      = r.entry.statusDotColor.IsOk() ? m_statusDotW : 0;
            if (!r.entry.shortcutHint.IsEmpty())
            {
                int hwI = 0;
                int hhI = 0;
                const wxColour hintCol = hovered ? wxColour(235, 244, 255) : pal.textSecondary;
                dc.SetFont(hintFont);
                dc.GetTextExtent(r.entry.shortcutHint, &hwI, &hhI);
                const int hx = sz.x - m_rightPad - m_subGap - rowTrailingW - rowDotW - hwI;
                textRuns.push_back({r.entry.shortcutHint, hintFont, hintCol,
                                    hx,
                                    static_cast<int>(std::lround(ry + (static_cast<double>(r.height) - hhI) * 0.5))});
            }

            if (r.entry.statusDotColor.IsOk())
            {
                const double dotD = static_cast<double>(FromDIP(7));
                const double dotX = static_cast<double>(sz.x - m_rightPad - m_subGap - rowTrailingW - FromDIP(4)) - dotD;
                const double dotY = static_cast<double>(ry) + (static_cast<double>(r.height) - dotD) * 0.5;
                const wxColour dotCol = hovered ? wxColour(134, 239, 172) : r.entry.statusDotColor;
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->SetBrush(gc->CreateBrush(wxBrush(dotCol)));
                gc->DrawEllipse(dotX, dotY, dotD, dotD);
            }

            if (r.entry.trailingCloseAction && r.entry.enabled)
            {
                const wxRect closeRc  = trailingCloseRectForRow(i, sz.x);
                const bool   hovClose = (m_hoverTrailingRow == i);
                if (!closeRc.IsEmpty())
                {
                    const wxColour closeBg =
                        hovClose
                            ? pal.accentRed
                            : (hovered ? wxColour(255, 255, 255, 44)
                                       : (pal.dark ? wxColour(255, 255, 255, 18) : wxColour(0, 0, 0, 14)));
                    const wxColour closeFg = (hovClose || hovered) ? *wxWHITE : pal.textSecondary;
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(closeBg)));
                    gc->DrawRoundedRectangle(closeRc.x, closeRc.y,
                                             closeRc.width, closeRc.height,
                                             static_cast<double>(closeRc.height) * 0.5);
                    const double mx  = closeRc.x + closeRc.width * 0.5;
                    const double my  = closeRc.y + closeRc.height * 0.5;
                    const double arm = FromDIP(3.2);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(closeFg, 1.5).Cap(wxCAP_ROUND)));
                    gc->StrokeLine(mx - arm, my - arm, mx + arm, my + arm);
                    gc->StrokeLine(mx + arm, my - arm, mx - arm, my + arm);
                }
            }

            if (r.entry.kind == LixteenMenuEntry::Kind::Submenu)
            {
                const double ax = static_cast<double>(sz.x - m_rightPad - FromDIP(6));
                const double ay = ry + static_cast<double>(r.height) * 0.5;
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(hovered ? *wxWHITE : pal.textSecondary, 1.5)
                                             .Cap(wxCAP_ROUND)
                                             .Join(wxJOIN_ROUND)));
                StrokePts(*gc, {{ax, ay - FromDIP(3.5)}, {ax + FromDIP(3.5), ay}, {ax, ay + FromDIP(3.5)}});
            }
        }

        // Subtle Sequoia inner rim in Dark mode + crisp outer hairline
        if (pal.dark)
        {
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(255, 255, 255, 18), 1.0)));
            gc->DrawRoundedRectangle(1.0, 1.0,
                                     static_cast<double>(sz.x) - 2.0,
                                     static_cast<double>(sz.y) - 2.0,
                                     FromDIP(7));
        }
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        gc->DrawRoundedRectangle(0.5, 0.5,
                                 static_cast<double>(sz.x) - 1.0,
                                 static_cast<double>(sz.y) - 1.0,
                                 FromDIP(8));
        }
        DrawCrispTextRuns(dc, textRuns);
    }

    std::shared_ptr<LixteenPopupMenuSession> m_session;
    std::vector<LixteenPopupLayoutRow>       m_rows;
    size_t                                   m_depth = 0;
    int                                      m_hoverIndex = -1;
    int                                      m_hoverTrailingRow = -1;
    int                                      m_openSubmenuRow = -1;
    int                                      m_scrollY = 0;
    int                                      m_maxScrollY = 0;
    int                                      m_contentHeight = 0;
    int                                      m_leftPad = 10;
    int                                      m_checkW = 0;
    int                                      m_iconW = 0;
    int                                      m_glyphW = 0;
    int                                      m_hintGap = 0;
    int                                      m_hintWidth = 0;
    int                                      m_statusDotW = 0;
    int                                      m_trailingCloseW = 0;
    int                                      m_subGap = 0;
    int                                      m_rightPad = 12;
    double                                   m_popupBasePt = 11.5;
    double                                   m_previewBasePt = 11.5;
    double                                   m_popupScale = 1.13;
    int                                      m_anchorScreenLeft = 0;
    int                                      m_anchorScreenRight = 0;
    int                                      m_anchorScreenTop = 0;
    bool                                     m_anchorRightAligned = false;
    int                                      m_dragTrackScreenX = 0;
    int                                      m_dragTrackWidth = 0;
    double                                   m_dragVisualFrac = -1.0;
    int                                      m_draggingSliderRow = -1;
    int                                      m_hoverSliderTrackRow = -1;
    int                                      m_hoverSliderResetRow = -1;
    int                                      m_hoverSegmentRow = -1;
    int                                      m_hoverSegmentIdx = -1;
    bool                                     m_pendingSliderCommit = false;
    int                                      m_pendingSliderRow = -1;
    bool                                     m_mousePressedInside = false;
    bool                                     m_cursorIsHand = false;
    bool                                     m_closing = false;
    wxTimer                                  m_hoverTimer;
    wxTimer                                  m_sliderApplyTimer;
};

void LixteenPopupMenuSession::RegisterCard(LixteenPopupMenuCard* aCard)
{
    m_cards.push_back(aCard);
}

void LixteenPopupMenuSession::UnregisterCard(LixteenPopupMenuCard* aCard)
{
    m_cards.erase(std::remove(m_cards.begin(), m_cards.end(), aCard), m_cards.end());
}

void LixteenPopupMenuSession::DismissFromDepth(size_t aDepth)
{
    while (m_cards.size() > aDepth)
    {
        LixteenPopupMenuCard* card = m_cards.back();
        m_cards.pop_back();
        if (card)
        {
            card->CloseCard();
        }
    }
}

void LixteenPopupMenuSession::DismissAll()
{
    if (m_dismissed)
    {
        return;
    }
    m_dismissed = true;
    UninstallFilter();
    DismissFromDepth(0);
    if (ActivePopupSession().get() == this)
    {
        ActivePopupSession().reset();
    }
}

int LixteenPopupMenuSession::FilterEvent(wxEvent& aEvent)
{
    if (m_dismissed || m_cards.empty())
    {
        return Event_Skip;
    }
    const wxEventType t = aEvent.GetEventType();
    if (t == wxEVT_KEY_DOWN)
    {
        if (auto* keyEvt = dynamic_cast<wxKeyEvent*>(&aEvent))
        {
            if (keyEvt->GetKeyCode() == WXK_ESCAPE)
            {
                DismissAll();
                return Event_Processed;
            }
        }
    }
    else if (t == wxEVT_LEFT_DOWN || t == wxEVT_RIGHT_DOWN || t == wxEVT_MIDDLE_DOWN)
    {
        wxPoint screenPt = ::wxGetMousePosition();
        auto*   mouseEvt = dynamic_cast<wxMouseEvent*>(&aEvent);
        auto*   evtWin   = dynamic_cast<wxWindow*>(aEvent.GetEventObject());
        if (mouseEvt && evtWin && !evtWin->IsBeingDeleted())
        {
            screenPt = evtWin->ClientToScreen(mouseEvt->GetPosition());
        }

        bool inside             = false;
        bool targetWasPopupCard = false;
        for (wxWindow* w = evtWin; w != nullptr && !targetWasPopupCard; w = w->GetParent())
        {
            for (LixteenPopupMenuCard* card : m_cards)
            {
                if (w == card)
                {
                    targetWasPopupCard = true;
                    break;
                }
            }
        }

        for (LixteenPopupMenuCard* card : m_cards)
        {
            if (card && !card->IsClosing() && card->IsShown() &&
                card->GetScreenRect().Contains(screenPt))
            {
                inside = true;
                break;
            }
        }
        if (!inside)
        {
            auto& guard    = LastPopupDismissGuard();
            guard.tick     = std::chrono::steady_clock::now();
            guard.screenPt = screenPt;
            guard.anchor   = m_anchor;
            DismissAll();
            if (targetWasPopupCard)
            {
                return Event_Processed;
            }
        }
    }
    else if (t == wxEVT_ACTIVATE_APP)
    {
        if (auto* actEvt = dynamic_cast<wxActivateEvent*>(&aEvent))
        {
            if (!actEvt->GetActive())
            {
                DismissAll();
            }
        }
    }
    return Event_Skip;
}

}  // namespace

void ShowLixteenPopupMenu(wxWindow* aAnchor,
                          const std::vector<LixteenMenuEntry>& aEntries,
                          const wxPoint& aLocalPos)
{
    if (!aAnchor || aEntries.empty())
    {
        return;
    }

    // If the user just clicked the same trigger button to close an already-open popup
    // (FilterEvent dismissed it milliseconds earlier on the same LEFT_DOWN), treat this click
    // as a clean toggle-close instead of reopening the popup in a loop!
    {
        const auto& guard = LastPopupDismissGuard();
        const auto  now   = std::chrono::steady_clock::now();
        const auto  ms    = std::chrono::duration_cast<std::chrono::milliseconds>(now - guard.tick).count();
        const wxPoint curPt = ::wxGetMousePosition();
        if (guard.anchor == aAnchor && ms >= 0 && ms < 220 &&
            std::abs(curPt.x - guard.screenPt.x) <= 10 &&
            std::abs(curPt.y - guard.screenPt.y) <= 10)
        {
            LastPopupDismissGuard().anchor = nullptr;
            return;
        }
    }

    if (auto& prev = ActivePopupSession())
    {
        prev->DismissAll();
        prev.reset();
    }

    wxPoint screenPos;
    if (aLocalPos == wxDefaultPosition)
    {
        screenPos = aAnchor->ClientToScreen(wxPoint(0, aAnchor->GetSize().y + aAnchor->FromDIP(4)));
    }
    else
    {
        screenPos = aAnchor->ClientToScreen(aLocalPos);
    }

    auto session         = std::make_shared<LixteenPopupMenuSession>();
    session->m_anchor    = aAnchor;
    ActivePopupSession() = session;
    wxWindow* cardParent = wxGetTopLevelParent(aAnchor);
    if (!cardParent)
    {
        cardParent = aAnchor;
    }
    new LixteenPopupMenuCard(cardParent, session, aEntries, 0, screenPos);
}

wxWindow* GetActiveLixteenPopupWindow()
{
    if (auto& cur = ActivePopupSession(); cur && !cur->m_dismissed && !cur->m_cards.empty())
    {
        if (auto* card = cur->m_cards.front(); card && !card->IsClosing())
        {
            return card;
        }
    }
    return nullptr;
}

bool SetActiveLixteenPopupSliderValue(double aValue)
{
    if (auto& cur = ActivePopupSession(); cur && !cur->m_dismissed && !cur->m_cards.empty())
    {
        if (auto* card = cur->m_cards.front(); card && !card->IsClosing())
        {
            return card->SetSliderValue(aValue);
        }
    }
    return false;
}

void DismissLixteenPopupMenus()
{
    if (auto& cur = ActivePopupSession())
    {
        cur->DismissAll();
        cur.reset();
    }
}

void SetMacRuntimeDarkTheme(bool aDark)
{
    g_macRuntimeDark.store(aDark, std::memory_order_relaxed);
    LixteenSetActiveThemeMode(ResolveModeFromBool(aDark));
}

bool IsMacRuntimeDarkTheme()
{
    return g_macRuntimeDark.load(std::memory_order_relaxed);
}

}  // namespace lixteen::wb
