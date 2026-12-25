#pragma once

#include <frame_type.h>
#include <lixteen_load_status_bridge.h>
#include <lixteen_theme_bridge.h>
#include <wx/dc.h>
#include <wx/panel.h>
#include <wx/timer.h>

#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

#if wxCHECK_VERSION(3, 3, 0)
using BottomStripMeasureDC = wxReadOnlyDC;
#else
using BottomStripMeasureDC = wxDC;
#endif

int  MeasureSequoiaBottomLoadPillWidth(wxWindow*                            aWin,
                                       BottomStripMeasureDC&                aDc,
                                       const LIXTEEN_BOTTOM_LOAD_SNAPSHOT&  aSnap);
void DrawSequoiaBottomLoadPill(wxWindow*                            aWin,
                               wxDC&                                aDc,
                               const wxRect&                        aRect,
                               const LIXTEEN_BOTTOM_LOAD_SNAPSHOT&  aSnap);

/**
 * Compact macOS Sequoia bottom context strip mounted inside LIXTEEN_EDITOR_TAB_PANEL:
 *  - Schematic mode (FRAME_SCH): horizontal scrollable sheet tabs for the active project.
 *  - PCB mode (FRAME_PCB_EDITOR): Altium-style colored PCB layer tabs with 1-click active
 *    layer switching, swatch visibility toggling, single-layer mode, and sidebar dock toggle.
 */
class LIXTEEN_EDITOR_BOTTOM_STRIP : public wxPanel
{
public:
    LIXTEEN_EDITOR_BOTTOM_STRIP(wxWindow* aParent,
                                FRAME_T aFrameType,
                                LIXTEEN_WORKBENCH_HOST* aHost);
    ~LIXTEEN_EDITOR_BOTTOM_STRIP() override;

    int PreferredHeightDip() const { return LixteenScaleUiDip(38); }

    void ApplyTheme(bool aDark);
    void RefreshContent(bool aForce = false);
    void OnLoadStatusSnapshot(const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap);
    void HandleDpiChanged();
    void DetachHost() { m_pollTimer.Stop(); m_host = nullptr; }

private:
    enum class PcbLayerFilterMode
    {
        AllEnabled = 0,
        Common,
        CopperOnly,
        TechOnly
    };

    struct SheetTabItem
    {
        std::filesystem::path path;
        wxString              label;
        wxString              tooltip;
        int                   index1 = 1;
        bool                  active = false;
        wxRect                rect;
        wxRect                closeRect;
    };

    struct PcbLayerTabItem
    {
        int      layerId    = 0;
        int      copperIdx  = 0;
        wxString label;
        wxString rawName;
        wxString category;
        wxColour color;
        bool     visible    = true;
        bool     active     = false;
        wxRect   rect;
        wxRect   swatchRect;
    };

    enum class HitKind
    {
        None = 0,
        LeftChip,
        ScrollLeft,
        ScrollRight,
        TabBody,
        TabClose,
        TabSwatch,
        RightAction1,
        RightAction2,
        SnapChip,
        GridChip
    };

    struct HitResult
    {
        HitKind kind  = HitKind::None;
        int     index = -1;
    };

    void rebuildSchematicModel(bool aForce);
    void rebuildPcbModel(bool aForce, const nlohmann::json* aReply = nullptr);
    void refreshStatusReadout(bool aForce = false);
    void recomputeLayout();
    void ensureActiveTabVisible();
    HitResult hitTest(const wxPoint& aPos) const;
    void showFilterOrProjectMenu();
    void showSheetContextMenu(int aIndex, const wxPoint& aPos);
    void showLayerContextMenu(int aIndex, const wxPoint& aPos);
    void scrollTabsBy(int aDeltaPx);

    void onPaint(wxPaintEvent& aEvt);
    void onSize(wxSizeEvent& aEvt);
    void onMouseMove(wxMouseEvent& aEvt);
    void onMouseLeave(wxMouseEvent& aEvt);
    void onLeftDown(wxMouseEvent& aEvt);
    void onLeftDClick(wxMouseEvent& aEvt);
    void onMiddleUp(wxMouseEvent& aEvt);
    void onRightUp(wxMouseEvent& aEvt);
    void onMouseWheel(wxMouseEvent& aEvt);
    void onPollTimer(wxTimerEvent& aEvt);

    FRAME_T                 m_frameType;
    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
    wxTimer                 m_pollTimer;

    // Schematic state
    wxString                  m_projectLabel;
    int                       m_projectColorSlot = 0;
    size_t                    m_totalSheetCount  = 0;
    std::vector<SheetTabItem> m_sheetTabs;
    std::string               m_lastSchFingerprint;

    // PCB state
    std::vector<PcbLayerTabItem> m_allPcbLayers;
    std::vector<PcbLayerTabItem> m_visiblePcbTabs;
    PcbLayerFilterMode           m_pcbFilterMode  = PcbLayerFilterMode::AllEnabled;
    bool                         m_pcbHighContrast = false;
    int                          m_pcbActiveLayer  = 0;
    std::string                  m_lastPcbFingerprint;

    // Layout & interaction
    LIXTEEN_BOTTOM_LOAD_SNAPSHOT m_loadSnap;
    wxRect    m_loadStatusRect;
    int       m_scrollOffsetPx = 0;
    int       m_contentWidthPx = 0;
    bool      m_showScrollBtns = false;
    wxRect    m_leftChipRect;
    wxRect    m_scrollLeftRect;
    wxRect    m_scrollRightRect;
    wxRect    m_viewportRect;
    wxRect    m_rightAction1Rect;
    wxRect    m_rightAction2Rect;
    wxRect    m_coordTextRect;
    wxRect    m_snapChipRect;
    wxRect    m_gridChipRect;
    wxString  m_coordDisplay;
    wxString  m_snapDisplay;
    wxString  m_gridDisplay;
    wxString  m_lastStatusKey;
    bool      m_snapMasterOn    = true;
    uint64_t  m_lastSnapVersion = 0;
    int       m_pollTickCount = 0;
    HitResult m_hoverHit;
    wxString  m_lastTooltip;
    bool      m_darkTheme = true;
};

}  // namespace lixteen::wb
