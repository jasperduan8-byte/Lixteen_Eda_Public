#pragma once

#include <lixteen_theme_bridge.h>

#include <wx/panel.h>
#include <wx/timer.h>

#include <functional>
#include <string>

class KIWAY_PLAYER;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

class LIXTEEN_COMPONENT_INSPECTOR_PANEL;
class LIXTEEN_FIELD_INSPECTOR_PANEL;
class LIXTEEN_SCH_TEXT_INSPECTOR_PANEL;
class LIXTEEN_SCH_PAGE_INSPECTOR_PANEL;
class LIXTEEN_DIMENSION_INSPECTOR_PANEL;
class LIXTEEN_MEASURE_INSPECTOR_PANEL;
class LIXTEEN_ROUTING_INSPECTOR_PANEL;
class LIXTEEN_MEANDER_INSPECTOR_PANEL;
class LIXTEEN_DRAW_PRESET_INSPECTOR_PANEL;
class LIXTEEN_ZONE_INSPECTOR_PANEL;
class LIXTEEN_PCB_TEXT_INSPECTOR_PANEL;
class LIXTEEN_MULTI_ALIGN_BAR;
class LIXTEEN_PARTS_SIDEBAR_PANEL;

enum class PropLibDockTab
{
    Properties = 0,
    Library    = 1,
};

/**
 * Unified Dockable Side Panel Host pairing:
 *  - Tab 0 ("属性"): Structured Altium/Apple-styled Component Inspector (for single
 *    selected Schematic Symbol or PCB Footprint, with embedded live 2D/3D footprint
 *    preview, editable Location / Properties / Parameters / Pins, plus 1-click switch
 *    to KiCad's full native PROPERTIES_PANEL) AND automatic fallback to KiCad's
 *    theme-modernized native PROPERTIES_PANEL for Tracks/Vias/Pads/Zones/Wires/Labels/
 *    Routing mode/Multi-selection.
 *  - Tab 1 ("元件库"): Clean searchable Component Library sidebar with collapsible
 *    full-width Symbol + 2D/3D Footprint preview and 1-click "放置到原理图".
 */
class LIXTEEN_PROP_LIB_DOCK_HOST : public wxPanel
{
public:
    LIXTEEN_PROP_LIB_DOCK_HOST(wxWindow*               aParent,
                               LIXTEEN_WORKBENCH_HOST* aHost,
                               KIWAY_PLAYER*           aOwnerPlayer,
                               wxWindow*               aPropertiesPanel);
    ~LIXTEEN_PROP_LIB_DOCK_HOST() override;

    void           SetActiveTab(PropLibDockTab aTab, bool aNotify = true);
    PropLibDockTab ActiveTab() const { return m_activeTab; }
    void           SetLibraryDetached(bool aDetached);
    bool           IsLibraryDetached() const { return m_libraryDetached; }

    void SetLibraryFilter(const std::string& aCategory, const std::string& aQuery);
    void RefreshLibrary();
    void SetLibraryView3D(bool aEnable3D);

    /// Immediately refreshes the selected component inspector & embedded 2D/3D footprint preview.
    void ForceRefreshSelectedFootprintPreview();
    void SetPropFootprintPreview3D(bool aEnable3D);

    /// Switches to Properties tab, syncs active selection immediately, and when aFocusValueInput
    /// is true focuses & selects-all the Value input box (AD Tab / double-click Value workflow).
    bool RevealAndFocusInspectorValue(bool aFocusValueInput);

    void SetOnTabChanged(std::function<void(PropLibDockTab)> aCallback)
    {
        m_onTabChanged = std::move(aCallback);
    }

    wxWindow*                    GetPropertiesPanel() const { return m_propertiesPanel; }
    LIXTEEN_PARTS_SIDEBAR_PANEL* GetLibraryPanel() const;

    void ApplyTheme(bool aDark);

private:
    class BottomTabStrip;

    void onPollSelectionTimer(wxTimerEvent&);
    void ensureInspector(int aMode);
    void syncPropertiesViewMode(bool aForce = false);

    LIXTEEN_WORKBENCH_HOST*             m_host            = nullptr;
    KIWAY_PLAYER*                       m_ownerPlayer     = nullptr;
    bool                                m_dark            = true;
    wxPanel*                            m_contentHost     = nullptr;
    wxPanel*                            m_propContainer   = nullptr;
    LIXTEEN_ROUTING_INSPECTOR_PANEL*    m_routingPanel    = nullptr;
    LIXTEEN_MEANDER_INSPECTOR_PANEL*    m_meanderPanel    = nullptr;
    LIXTEEN_DRAW_PRESET_INSPECTOR_PANEL* m_drawPresetPanel = nullptr;
    LIXTEEN_ZONE_INSPECTOR_PANEL*       m_zoneInspector   = nullptr;
    LIXTEEN_PCB_TEXT_INSPECTOR_PANEL*   m_textInspector   = nullptr;
    LIXTEEN_MEASURE_INSPECTOR_PANEL*    m_measurePanel    = nullptr;
    LIXTEEN_DIMENSION_INSPECTOR_PANEL*  m_dimInspector    = nullptr;
    LIXTEEN_COMPONENT_INSPECTOR_PANEL*  m_compInspector   = nullptr;
    LIXTEEN_FIELD_INSPECTOR_PANEL*      m_fieldInspector  = nullptr;
    LIXTEEN_SCH_TEXT_INSPECTOR_PANEL*   m_schTextInspector = nullptr;
    LIXTEEN_SCH_PAGE_INSPECTOR_PANEL*   m_schPageInspector = nullptr;
    LIXTEEN_MULTI_ALIGN_BAR*            m_multiAlignBar   = nullptr;
    wxWindow*                           m_propertiesPanel = nullptr;
    int                                 m_activePropMode  = 0; // 0=native, 1=component, 2=dimension, 3=measure, 4=routing, 5=field, 6=sch_page, 7=pcb_text, 8=draw_preset, 9=zone, 10=sch_text
    int                                 m_lastNativeSelCount = -1;
    bool                                m_forceNativeView = false;
    bool                                m_lastAutoToolOn  = false;
    bool                                m_lastMeasureOn   = false;
    wxTimer                             m_selPollTimer;
    std::string                         m_lastSelStateKey;
    mutable LIXTEEN_PARTS_SIDEBAR_PANEL* m_libraryPanel   = nullptr;
    BottomTabStrip*                     m_tabStrip        = nullptr;
    PropLibDockTab                      m_activeTab       = PropLibDockTab::Properties;
    bool                                m_libraryDetached = false;
    std::function<void(PropLibDockTab)> m_onTabChanged;
};

}  // namespace lixteen::wb
