#pragma once

#include <wx/aui/aui.h>
#include <wx/eventfilter.h>
#include <wx/window.h>

#include <chrono>
#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

/**
 * Unified high-FPS sidebar sash resize & visual dock-move controller covering
 * the outer workbench frame (KICAD_MANAGER_FRAME) and embedded editor frames
 * (SCH_EDIT_FRAME / PCB_EDIT_FRAME).
 *
 * Key UX behaviors:
 *  - Slim neutral monochrome sash hover (6 DIP hit zone, 1px -> 2px neutral gray, zero blue).
 *  - Silky 60fps direct sash resizing with live width readout pill, gentle snap to default
 *    width, true docked width persistence, and double-click sash to auto-fit content width.
 *  - Caption bar hover grip, ⇄ quick dock button, ↑/↓ stacked reorder buttons, exact
 *    caption right-click, and double-click caption to toggle floating <-> docked.
 *  - Zero-stutter 1:1 60fps caption drag with 3-way Central Dock Compass (Left Single Tab /
 *    Float / Right Stack — NO bottom dock), translucent drop preview rect, and Esc cancel.
 */
class LixteenDockUxController final : public wxEventFilter
{
public:
    LixteenDockUxController(LIXTEEN_WORKBENCH_HOST* aHost, wxWindow* aWorkbenchFrame);
    ~LixteenDockUxController() override;

    void RegisterManagedAui(wxWindow* aWindow, wxAuiManager* aAui, const std::string& aKeyPrefix);
    void UnregisterManagedAui(wxWindow* aWindow);
    void SyncAllStackedOrders();
    bool IsActivelyResizingOrDragging() const
    {
        return m_sashDragging || m_paneDragging || m_panePressPending;
    }
    void CancelActiveInteractions();

    // Reliable docked column resize helper (patches wxAuiDockInfo::size via perspective)
    static bool SetDockedColumnWidthPx(wxAuiManager& aAui,
                                       int aDockDir,
                                       int aDockLayer,
                                       int aDockRow,
                                       int aWidthPx);

    // Test / diagnostic helper: inspect whether overlays can be constructed cleanly
    void ShowDropOverlayPreviewForTest(const wxRect& aStageScreenRect,
                                       const wxString& aPaneTitle,
                                       int aCompassZone /* 0=left, 1=float, 2=right */);
    bool CaptureFrameWithActiveOverlaysToPng(wxWindow* aFrame,
                                             const wxString& aOutPngPath) const;
    void HideDropOverlayPreviewForTest();

protected:
    int FilterEvent(wxEvent& aEvent) override;

private:
    struct ManagedTarget
    {
        wxWindow*    window = nullptr;
        wxAuiManager* aui   = nullptr;
        std::string  prefix;
    };

    struct SashHit
    {
        bool         valid       = false;
        bool         vertical    = true;
        int          dockDir     = 0;  // wxAUI_DOCK_LEFT / wxAUI_DOCK_RIGHT
        wxRect       rect;
        wxString     paneName;
        std::string  storageKey;
        wxString     secondPaneName;  // for horizontal stacked split on Right
    };

    struct CaptionHit
    {
        bool        valid      = false;
        wxRect      capRect;
        wxString    paneName;
        std::string storageKey;
        int         extraBtn   = 0;  // LixteenAuiDockArt::CaptionExtraBtn
        bool        inCloseBtn = false;
    };

    struct DropTarget
    {
        enum class Zone
        {
            LeftSingleTab = 0,
            RightTop,
            RightBottom,
            RightFull,
            Float,
        };
        Zone     zone = Zone::Float;
        wxRect   screenRect;
        wxString label;
        int      compassHot = -1;  // 0=left, 1=float, 2=right
    };

    void           invalidateSashCache() { m_sashCacheDirty = true; }
    void           rebuildSashCacheIfNeeded();
    ManagedTarget* findTargetForWindow(wxWindow* aWin);
    bool           findSashForDescendant(wxWindow* aWin, const wxPoint& aScreenPt,
                                         ManagedTarget*& aOutTarget, SashHit& aOutHit);
    SashHit        hitTestSash(const ManagedTarget& aTarget, const wxPoint& aClientPt) const;
    CaptionHit     hitTestCaption(const ManagedTarget& aTarget, const wxPoint& aClientPt) const;

    void updateHotSash(ManagedTarget* aTarget, const wxRect& aRect);
    void updateCaptionHover(ManagedTarget* aTarget, const wxString& aPaneName, int aExtraBtn);
    void clearAllHoverStates();

    // Vertical & horizontal sash dragging
    bool beginSashDrag(ManagedTarget& aTarget, const SashHit& aHit, const wxPoint& aScreenPt);
    void updateSashDrag(const wxPoint& aScreenPt);
    void finishSashDrag();

    // Caption drag-to-move with 3-way Central Compass
    bool beginCaptionPress(ManagedTarget& aTarget, const CaptionHit& aHit, const wxPoint& aScreenPt);
    void updatePaneDrag(const wxPoint& aScreenPt);
    void finishPaneDrag(bool aCommit, const wxPoint& aScreenPt);
    DropTarget computeDropTarget(const wxPoint& aScreenPt) const;

    void ensureOverlaysCreated();
    void destroyOverlays();
    void showWidthPill(const wxPoint& aScreenPt, int aPx, bool aSnappedDefault);
    void showHeightPill(const wxPoint& aScreenPt, int aTopH, int aBotH);
    void hideWidthPill();
    void showDragOverlays(const wxPoint& aScreenPt, const DropTarget& aDrop);
    void hideDragOverlays();

    LIXTEEN_WORKBENCH_HOST*    m_host = nullptr;
    wxWindow*                  m_workbenchFrame = nullptr;
    std::vector<ManagedTarget> m_targets;

    // Fast O(1) screen-space sash bounding cache to avoid enumerating AUI panes on every
    // WM_SETCURSOR / WM_MOUSEMOVE across the entire application.
    struct CachedSashStrip
    {
        wxWindow* ownerWin = nullptr;
        wxRect    hitScreenRect;
    };
    bool                         m_sashCacheDirty = true;
    wxRect                       m_cachedSashUnionScreen;
    std::vector<CachedSashStrip> m_cachedSashStrips;
    std::chrono::steady_clock::time_point m_sashCacheBuiltAt{};

    // Hover tracking
    wxWindow* m_hotSashWin = nullptr;
    wxRect    m_hotSashRect;
    wxWindow* m_hotCapWin = nullptr;
    wxString  m_hotCapPane;
    int       m_hotCapBtn = 0;

    // Active sash drag state
    bool                                  m_sashDragging = false;
    ManagedTarget*                        m_sashTarget = nullptr;
    SashHit                               m_activeSash;
    wxPoint                               m_sashStartScreen;
    int                                   m_sashStartSize = 0;
    int                                   m_sashDefaultSize = 0;
    int                                   m_sashMinSize = 185;
    int                                   m_sashMaxSize = 480;
    int                                   m_sashLastApplied = -1;
    int                                   m_stackStartTopProp = 50000;
    int                                   m_stackStartBotProp = 50000;
    int                                   m_stackStartTopH    = 240;
    int                                   m_stackStartBotH    = 200;
    int                                   m_stackTotalH       = 440;
    std::chrono::steady_clock::time_point m_lastSashFrameTime;

    // Active caption drag-to-move state
    bool           m_panePressPending = false;
    bool           m_paneDragging = false;
    ManagedTarget* m_dragTarget = nullptr;
    std::string    m_dragStorageKey;
    wxString       m_dragPaneName;
    wxString       m_dragTitle;
    wxString       m_dragShortLabel;
    wxPoint        m_dragStartScreen;
    DropTarget     m_lastDropTarget;

    // Lightweight hardware-composited Win32 overlays (zero full-frame DIB stall)
    class WidthBadgePopup;
    class DropPreviewPopup;
    class CompassPopup;
    class DragGhostPopup;

    WidthBadgePopup*  m_widthPill = nullptr;
    DropPreviewPopup* m_dropPreview = nullptr;
    CompassPopup*     m_compassPopup = nullptr;
    DragGhostPopup*   m_dragGhost = nullptr;
};

}  // namespace lixteen::wb
