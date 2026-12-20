#pragma once

#include "kicad_wb/lixteen_prop_lib_dock_host.h"

#include <json_common.h>

#include <wx/panel.h>

#include <functional>
#include <string>

class KIWAY_PLAYER;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

// Polymorphic interfaces for the 9 dockable right-sidebar inspector panels.
// Each concrete panel lives in its own isolated .cpp under src/lixteen/kicad_wb/inspectors/,
// so modifying widgets, layout, or behavior of one inspector never recompiles or risks
// regressions in any other inspector or the dock host itself.

class LIXTEEN_COMPONENT_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void SetSubTabToGeneralIfNative()                      = 0;
    virtual void SetPreview3D(bool aEnable3D)                      = 0;
    virtual bool FocusValueInput()                                 = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_PARTS_SIDEBAR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void SetFilter(const std::string& aCategory, const std::string& aQuery) = 0;
    virtual void RefreshLibrary()                                                   = 0;
    virtual void SetView3D(bool aEnable3D)                                          = 0;
    virtual void ApplyTheme(bool aDark)                                             = 0;
};

class LIXTEEN_DIMENSION_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void SetSubTabToGeneralIfNative()                      = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_PCB_TEXT_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void SetSubTabToGeneralIfNative()                      = 0;
    virtual bool FocusTextInput()                                  = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_MEASURE_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_ROUTING_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_MEANDER_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_DRAW_PRESET_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_ZONE_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void SetSubTabToGeneralIfNative()                      = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_MULTI_ALIGN_BAR : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void SetSelectionCount(int aCount) = 0;
    virtual void UpdateFromStateJson(const nlohmann::json& /*aState*/) {}
    virtual void SetOnToggleNativeRaw(std::function<void(bool)> /*aCb*/) {}
    virtual void SetNativeRawExpanded(bool /*aExpanded*/) {}
    virtual void ApplyTheme(bool aDark)        = 0;
};

class LIXTEEN_FIELD_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual bool FocusValueInput()                                 = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_SCH_PAGE_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

class LIXTEEN_SCH_TEXT_INSPECTOR_PANEL : public wxPanel
{
public:
    using wxPanel::wxPanel;
    virtual void UpdateFromStateJson(const nlohmann::json& aState) = 0;
    virtual void SetSubTabToGeneralIfNative()                      = 0;
    virtual bool FocusTextInput()                                  = 0;
    virtual void ApplyTheme(bool aDark)                            = 0;
};

LIXTEEN_COMPONENT_INSPECTOR_PANEL* CreateComponentInspectorPanel(
    wxWindow*                 aParent,
    LIXTEEN_WORKBENCH_HOST*   aHost,
    KIWAY_PLAYER*             aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode);

LIXTEEN_PARTS_SIDEBAR_PANEL* CreatePartsSidebarPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost);

LIXTEEN_DIMENSION_INSPECTOR_PANEL* CreateDimensionInspectorPanel(
    wxWindow*                 aParent,
    LIXTEEN_WORKBENCH_HOST*   aHost,
    KIWAY_PLAYER*             aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode);

LIXTEEN_PCB_TEXT_INSPECTOR_PANEL* CreatePcbTextInspectorPanel(
    wxWindow*                 aParent,
    LIXTEEN_WORKBENCH_HOST*   aHost,
    KIWAY_PLAYER*             aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode);

LIXTEEN_MEASURE_INSPECTOR_PANEL* CreateMeasureInspectorPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer);

LIXTEEN_ROUTING_INSPECTOR_PANEL* CreateRoutingInspectorPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer);

LIXTEEN_MEANDER_INSPECTOR_PANEL* CreateMeanderInspectorPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer);

LIXTEEN_DRAW_PRESET_INSPECTOR_PANEL* CreateDrawPresetInspectorPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer);

LIXTEEN_ZONE_INSPECTOR_PANEL* CreateZoneInspectorPanel(
    wxWindow*                 aParent,
    LIXTEEN_WORKBENCH_HOST*   aHost,
    KIWAY_PLAYER*             aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode);

LIXTEEN_MULTI_ALIGN_BAR* CreateMultiAlignBar(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer);

LIXTEEN_FIELD_INSPECTOR_PANEL* CreateFieldInspectorPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer);

LIXTEEN_SCH_PAGE_INSPECTOR_PANEL* CreateSchPageInspectorPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer);

LIXTEEN_SCH_TEXT_INSPECTOR_PANEL* CreateSchTextInspectorPanel(
    wxWindow*                 aParent,
    LIXTEEN_WORKBENCH_HOST*   aHost,
    KIWAY_PLAYER*             aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode);

}  // namespace lixteen::wb
