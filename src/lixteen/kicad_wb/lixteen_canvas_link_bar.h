#pragma once

#include "lixteen_theme_bridge.h"

#include <wx/bitmap.h>
#include <wx/panel.h>
#include <wx/timer.h>

#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

struct CanvasNetSheetEntry
{
    std::string sheet_path;
    std::string sheet_title;
    int         page_num   = 1;
    int         hit_count  = 0;
    int         focus_x_iu = 0;
    int         focus_y_iu = 0;
    std::string item_uuid;

    bool operator==(const CanvasNetSheetEntry&) const = default;
};

struct CanvasLinkContext
{
    std::string                      editor;               // "schematic" or "pcb"
    std::string                      project_display_name;
    std::string                      project_full_path;
    int                              project_index         = 0;
    int                              project_count         = 0;
    int                              project_color_slot    = 0;
    std::string                      doc_short_label;
    std::string                      ref;
    std::string                      pin_or_pad;
    std::string                      value;
    std::string                      net_name;
    std::string                      layer_name;
    std::string                      current_sheet_path;
    std::string                      current_sheet_title;
    int                              current_page_num      = 1;
    std::vector<CanvasNetSheetEntry> net_sheets;
    bool                             cross_probing_enabled = true;
    bool                             show_quick_parts_bar  = true;
    bool                             split_active          = false;
    std::string                      page_label            = "A4";
    bool                             page_protect          = true;
    bool                             page_warn             = false;
    bool                             show_frame            = true;
    std::string                      find_query;
    int                              find_hit_index        = -1;
    int                              find_hit_count        = 0;

    bool operator==(const CanvasLinkContext&) const = default;
};

class LixteenToolbarTooltipPopup;

class LIXTEEN_CANVAS_LINK_BAR : public wxPanel
{
public:
    LIXTEEN_CANVAS_LINK_BAR(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);
    ~LIXTEEN_CANVAS_LINK_BAR() override;
    void DetachHost();

    void ApplyTheme(bool aDark);
    void HandleDpiChanged();
    int  PreferredHeightDip() const { return LixteenScaleUiDip(38); }
    void SetContext(const CanvasLinkContext& aContext);
    const CanvasLinkContext& GetContext() const { return m_ctx; }

    int  ToolButtonCount() const;
    bool HasQuickPartsShown() const;
    std::string GetActiveQuickPassivePackage() const;
    void        SetActiveQuickPassivePackage(const std::string& aPackageCode);

private:
    enum class ActionId
    {
        None = 0,
        ProjectMenu,
        ProjectDocMenu,
        QuickFind,
        FindPrev,
        FindNext,
        NetFocus,
        SheetPrev,
        SheetMenu,
        SheetNext,
        ClearHighlight,
        ShuttleCounterpart,
        // Quick part category dropdowns & quick passive package size selector (Schematic)
        QuickBasic,
        QuickMos,
        QuickIc,
        QuickPower,
        QuickConnector,
        QuickCollapsed,
        QuickPlaceR,
        QuickPlaceC,
        QuickPassivePkg,
        QuickPassivePkgMenu,
        // Core Schematic authoring & analysis tools (AD Active Bar style)
        SchFilter,
        SchMove,
        SchMoveMenu,
        SchSelectMode,
        SchSelectModeMenu,
        SchAlignMenu,
        SchPlaceSymbol,
        SchPlaceSymbolMenu,
        SchDrawWire,
        SchDrawWireMenu,
        SchNetLabel,
        SchNetLabelMenu,
        SchPlaceDiffPair,
        SchPowerPort,
        SchPowerPortMenu,
        SchBus,
        SchBusMenu,
        SchSheet,
        SchSheetMenu,
        SchPort,
        SchPortMenu,
        SchDirective,
        SchDirectiveMenu,
        SchNoConnect,
        SchPlaceText,
        SchPlaceTextMenu,
        SchGraphic,
        SchGraphicMenu,
        SchHighlightNet,
        SchAnnotate,
        SchAnnotateMenu,
        SchUpdateSym,
        SchUpdateSymMenu,
        SchFind,
        SchFindMenu,
        SchCrosshair,
        SchCrosshairMenu,
        SchZoomFit,
        SchPageSize,
        SchCalculator,
        SchSimulate,
        // Core PCB layout & SI analysis tools (replacing left vertical dock)
        PcbPlaceFootprint,
        PcbRouteTrack,
        PcbRouteMenu,
        PcbTuneMeander,
        PcbTuneMeanderMenu,
        PcbVia,
        PcbViaMenu,
        PcbZoneFill,
        PcbZoneMenu,
        PcbEdgeMenu,
        PcbPlaceText,
        PcbPlaceTextMenu,
        PcbPlaceDimension,
        PcbPlaceDimensionMenu,
        PcbAlignMenu,
        PcbModularMenu,
        PcbMeasureRuler,
        PcbHighlightNet,
        PcbHighContrast,
        PcbCrosshair,
        PcbCrosshairMenu,
        PcbZoomFit,
        PcbPageSize,
        PcbRatsnest,
        PcbFlipBoard,
        PcbView3D,
        PcbView3DMenu,
        PcbCalculator,
        PcbSimulate,
        ActiveToolCancel,
        ToolsOverflow,
    };

    struct ToolbarLiveState
    {
        std::string current_tool;
        bool        routing_active   = false;
        bool        diff_pair_route  = false;
        bool        tuning_active    = false;
        bool        measure_active   = false;
        bool        text_active      = false;
        bool        high_contrast    = false;
        bool        full_crosshair   = false;
        bool        ratsnest_visible = false;
        bool        board_flipped    = false;
        bool        viewer_3d_open   = false;
        bool        net_highlighted  = false;
        bool        page_protect     = true;

        bool operator==(const ToolbarLiveState&) const = default;
    };

    struct OverflowToolItem
    {
        ActionId id   = ActionId::None;
        wxString label;
        int      icon = 0;
        int      tint = 0;
    };

    struct HitZone
    {
        ActionId id = ActionId::None;
        wxRect   rect;
        wxRect   anchorRect;
        wxString tooltip;
        wxString title;
        wxString shortcut;
        bool     isActive = false;
        bool     isToggle = false;
        bool     isTool   = false;
    };

    void onPaint(wxPaintEvent& aEvent);
    void onMouseMove(wxMouseEvent& aEvent);
    void onMouseLeave(wxMouseEvent& aEvent);
    void onLeftDown(wxMouseEvent& aEvent);
    void onLeftUp(wxMouseEvent& aEvent);
    void onRightUp(wxMouseEvent& aEvent);
    void onSize(wxSizeEvent& aEvent);
    void onHoldTimer(wxTimerEvent& aEvent);
    void onSyncTimer(wxTimerEvent& aEvent);
    void onTipTimer(wxTimerEvent& aEvent);
    void onTipWatchTimer(wxTimerEvent& aEvent);
    void onOwnerActivate(wxActivateEvent& aEvent);
    void onOwnerIconize(wxIconizeEvent& aEvent);
    void unbindOwnerEvents();
    void onShow(wxShowEvent& aEvent);
    bool isPointerEligibleForTooltip() const;
    void syncLiveToolState(bool aForceRepaint = false);
    bool isActionLit(ActionId aId) const;
    bool isActionToggle(ActionId aId) const;
    bool isActionExclusiveTool(ActionId aId) const;
    wxString activeToolStatusLabel() const;
    void hideTooltipPopup();
    void showTooltipForZone(const HitZone& aZone);
    bool openMenuForAction(ActionId aAction, const wxRect& aAnchorRect);

    ActionId hitTest(const wxPoint& aPos,
                     wxRect*        aOutRect = nullptr,
                     wxString*      aOutTip  = nullptr,
                     const HitZone** aOutZone = nullptr) const;
    void invokeAction(ActionId aAction, const wxRect& aRect);
    void showQuickCategoryPopup(const std::string& aCategoryId, const wxRect& aRect);
    void showCollapsedQuickPartsPopup(const wxRect& aRect);
    void showQuickPassivePkgPopup(const wxRect& aRect);
    void placeQuickPassiveByKind(const std::string& aKind);
    void showSchMovePopup(const wxRect& aRect);
    void showSchSelectPopup(const wxRect& aRect);
    void showSchAlignPopup(const wxRect& aRect);
    void showSchSymbolPopup(const wxRect& aRect);
    void showSchWirePopup(const wxRect& aRect);
    void showSchLabelPopup(const wxRect& aRect);
    void showSchPowerPopup(const wxRect& aRect);
    void showSchBusPopup(const wxRect& aRect);
    void showSchSheetPopup(const wxRect& aRect);
    void showSchPortPopup(const wxRect& aRect);
    void showSchDirectivePopup(const wxRect& aRect);
    void showSchTextPopup(const wxRect& aRect);
    void showSchGraphicPopup(const wxRect& aRect);
    void showSchAnnotatePopup(const wxRect& aRect);
    void showSchUpdateSymPopup(const wxRect& aRect);
    void showSchFindPopup(const wxRect& aRect);
    void showSchPageSizePopup(const wxRect& aRect);
    void showPcbPageSizePopup(const wxRect& aRect);
    void showPcbRoutePopup(const wxRect& aRect);
    void showPcbTuneMeanderPopup(const wxRect& aRect);
    void showPcbViaPopup(const wxRect& aRect);
    void showPcbZonePopup(const wxRect& aRect);
    void showPcbEdgePopup(const wxRect& aRect);
    void showPcbTextPopup(const wxRect& aRect);
    void showPcbDimensionPopup(const wxRect& aRect);
    void showPcbAlignPopup(const wxRect& aRect);
    void showPcbModularPopup(const wxRect& aRect);
    void showCrosshairPopup(bool aIsSch, const wxRect& aRect);
    void showPcb3DPopup(const wxRect& aRect);
    void showOverflowToolsPopup(const wxRect& aRect);

    LIXTEEN_WORKBENCH_HOST*      m_host            = nullptr;
    bool                         m_dark            = true;
    CanvasLinkContext            m_ctx;
    bool                         m_hasContext      = false;
    ActionId                     m_hovered         = ActionId::None;
    ActionId                     m_pressed         = ActionId::None;
    mutable std::vector<HitZone> m_hitZones;
    mutable std::vector<OverflowToolItem> m_overflowTools;
    wxBitmap                     m_paintCacheBmp;
    wxSize                       m_paintCacheSize;
    int                          m_paintCacheTheme = -1;
    int                          m_paintCacheDpi100 = 0;
    ActionId                     m_paintCacheHover        = ActionId::None;
    ActionId                     m_paintCachePress        = ActionId::None;
    bool                         m_paintCacheFilterActive = false;
    int                          m_paintCachePassivePkgIdx = -1;
    std::string                  m_paintCacheShuttleSc;
    std::string                  m_paintCacheDragSc;
    ToolbarLiveState             m_liveState;
    ToolbarLiveState             m_paintCacheLiveState;
    bool                         m_paintCacheValid        = false;
    std::vector<HitZone>         m_paintCacheZones;
    std::vector<OverflowToolItem> m_paintCacheOverflow;

    // Sticky active-tool memory for AD Active Bar schematic tiles
    int                          m_quickPassivePkgIdx = 1;  // 0="0402", 1="0603", 2="0805"
    int                          m_schMoveMode      = 0;  // 0=Drag, 1=Move
    int                          m_schSelectMode    = 0;  // 0=Rect, 1=Lasso
    int                          m_schWireMode      = 0;  // 0=Wire, 1=Bus, 2=BusEntry, 3=NetLabel
    int                          m_schPowerMode     = 1;  // 0=GND,1=VCC,2=3V3,3=5V,4=12V,5=-5V,6=Arrow,7=Wave,8=Bar,9=Circle,10=SGND,11=Earth,12=PWR_FLAG
    int                          m_schPortMode      = 0;  // 0=HierPort, 1=GlobalOffSheet, 2=Junction
    int                          m_schDirectiveMode = 1;  // 0=Param, 1=NoErc, 2=DiffPair, 3=RuleArea
    int                          m_schTextMode      = 0;  // 0=Text, 1=TextBox, 2=Table
    int                          m_schGraphicMode   = 0;  // 0=Arc, 1=Circle, 2=Line, 3=Rect, 4=Bezier, 5=Image
    wxTimer                      m_holdTimer;
    wxTimer                      m_syncTimer;
    wxTimer                      m_tipTimer;
    wxTimer                      m_tipWatchTimer;
    ActionId                     m_holdAction       = ActionId::None;
    wxRect                       m_holdAnchorRect;
    ActionId                     m_tipPendingAction = ActionId::None;
    bool                         m_tipPopupVisible  = false;
    LixteenToolbarTooltipPopup*  m_tipPopup         = nullptr;
    wxWindow*                    m_ownerTlw         = nullptr;
};

}  // namespace lixteen::wb
