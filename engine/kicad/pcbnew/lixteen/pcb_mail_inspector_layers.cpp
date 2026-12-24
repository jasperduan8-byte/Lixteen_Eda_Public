#include "pcb_mail_shared.h"
#include <lixteen_snap_runtime.h>
#include <wx/tokenzr.h>
#include <board.h>
#include <board_commit.h>
#include <board_design_settings.h>
#include <connectivity/connectivity_data.h>
#include <ratsnest/ratsnest_data.h>
#include <fmt.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <pcb_group.h>
#include <zone.h>
#include <collectors.h>
#include <eda_dde.h>
#include <kiface_base.h>
#include <kiway_mail.h>
#include <string_utils.h>
#include <netlist_reader/pcb_netlist.h>
#include <netlist_reader/board_netlist_updater.h>
#include <gal/graphics_abstraction_layer.h>
#include <gal/painter.h>
#include <font/font.h>
#include <pcb_edit_frame.h>
#include <router/router_tool.h>
#include <router/pns_router.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_line_placer.h>
#include <router/pns_line.h>
#include <router/pns_segment.h>
#include <pcb_painter.h>
#include <pcbnew_settings.h>
#include <render_settings.h>
#include <richio.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/drawing_tool.h>
#include <tools/generator_tool.h>
#include <generators/pcb_tuning_pattern.h>
#include <tools/pcb_grid_helper.h>
#include <tools/pcb_selection_tool.h>
#include <router/pns_drag_algo.h>
#include <trace_helpers.h>
#include <netlist_reader/netlist_reader.h>
#include <widgets/pcb_design_block_pane.h>
#include <widgets/appearance_controls.h>
#include <widgets/panel_selection_filter.h>
#include <widgets/kistatusbar.h>
#include <project_pcb.h>
#include <footprint_library_adapter.h>
#include <pcb_io/pcb_io_mgr.h>
#include <pgm_base.h>
#include <settings/color_settings.h>
#include <settings/settings_manager.h>
#include <libraries/library_manager.h>
#include <libraries/library_table.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <base_units.h>
#include <class_draw_panel_gal.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_marker.h>
#include <pcb_board_outline.h>
#include <pcb_dimension.h>
#include <pcb_shape.h>
#include <pcb_text.h>
#include <gr_text.h>
#include <view/view.h>
#include <preview_items/ruler_item.h>
#include "../lixteen_pcb_text_runtime.h"
#include "../lixteen_pcb_draw_preset_runtime.h"
#include "pcb_canvas_pro_tools.h"

extern bool LixteenStartSequentialPlaceSelected( PCB_EDIT_FRAME* aFrame );
#include <progress_reporter.h>
#include <lixteen/agent/agent_core.h>
#include <drc/drc_engine.h>
#include <drc/drc_item.h>
#include <tools/board_editor_control.h>
#include <tools/drc_tool.h>
#include <tools/zone_filler_tool.h>
#include <zone_filler.h>
#include <zones.h>
#include <kiplatform/ui.h>
#include <lixteen_theme_bridge.h>
#include <tool/action_menu.h>
#include <tool/tool_menu.h>
#include <netclass.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <project/project_local_settings.h>
#include <reporter.h>
#include <geometry/corner_strategy.h>
#include <wx/bitmap.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <view/view_controls.h>
#include <pcbplot.h>
#include <pcb_plotter.h>
#include <3d_viewer/eda_3d_viewer_frame.h>
#include <plotters/plotter_gerber.h>
#include <plotters/plotters_pslike.h>
#include <exporters/gendrill_excellon_writer.h>
#include <exporters/gerber_jobfile_writer.h>
#include <exporters/step/exporter_step.h>
#include <convert_basic_shapes_to_polygon.h>
#include <wildcards_and_files_ext.h>
#include <json_common.h>
#include <chrono>
#include <filesystem>
#include <lixteen/agent/pcb_synthesis.h>
#include <lixteen/contracts/cross_probe_contract.h>
#include <lixteen/pcb/component_dnp_policy.h>
#include <lixteen/agent/sch_synthesis.h>
#include <lixteen/cad/efficiency_ops.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <lixteen/sim/sim_types.h>
#include <view/view_overlay.h>
#include <unordered_map>
#include <board_stackup_manager/panel_board_stackup.h>
#include <board_stackup_manager/stackup_predefined_prms.h>
#include <import_gfx/dxf_import_plugin.h>
#include <import_gfx/graphics_import_mgr.h>
#include <import_gfx/graphics_importer_pcbnew.h>
#include <locale_io.h>
#include <lixteen/ai/design_evidence.h>
#include <lixteen/kicad_wb_gal_beacon.h>
#include <lixteen/workbench/messages_model.h>
#include <dialog_board_setup.h>
#include <dialogs/panel_setup_rules.h>
#include <dialogs/panel_setup_severities.h>
#include <dialogs/panel_setup_netclasses.h>
#include <lixteen_impedance_bridge.h>
#include <lixteen_pcb_impedance_sync.h>
#include <lixteen/pcb/rigid_flex_model.h>
#include <lixteen/sch/sch_titleblock_engine.h>
#include <drawing_sheet/ds_data_model.h>
#include <base_screen.h>
#include <widgets/wx_treebook.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace lixteen::pcb_mail;

namespace
{
struct LixteenBoardSummaryCache
{
    const BOARD*                          boardPtr     = nullptr;
    std::string                           boardPath;
    int                                   activeLayer  = -1;
    int                                   copperLayers = 0;
    int                                   thicknessIU  = 0;
    size_t                                fpCount      = 0;
    size_t                                trkCount     = 0;
    size_t                                zoneCount    = 0;
    int                                   netCount     = 0;
    bool                                  modified     = false;
    uint64_t                              revision     = 0;
    std::chrono::steady_clock::time_point builtAt{};
    nlohmann::json                        summary;
    bool                                  hasBoardBox  = false;
    double                                bMinX        = 0.0;
    double                                bMinY        = 0.0;
    double                                bMaxX        = 0.0;
    double                                bMaxY        = 0.0;
    bool                                  valid        = false;
};

static uint64_t g_lixteenBoardSummaryRevision = 1;
} // namespace

void PCB_EDIT_FRAME::lixteenHandlePcbInspectorLayersMail( std::string& payload, bool& aHandled )
{
    BOARD* board = GetBoard();
    (void)board;
    auto toUtf8 = []( const wxString& s ) -> std::string
    {
        const wxScopedCharBuffer u = s.ToUTF8();
        return u ? std::string( u.data(), u.length() ) : std::string();
    };
    do
    {
        if( payload == "LIXTEEN_GET_LAYER_STRIP"
            || payload.rfind( "LIXTEEN_SET_ACTIVE_LAYER:", 0 ) == 0
            || payload.rfind( "LIXTEEN_TOGGLE_LAYER_VISIBLE:", 0 ) == 0
            || payload.rfind( "LIXTEEN_LAYER_PRESET:", 0 ) == 0 )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            BOARD*               brd   = GetBoard();
            APPEARANCE_CONTROLS* ap    = GetAppearancePanel();
            COLOR_SETTINGS*      theme = GetColorSettings();

            auto setLayerVis = [&]( PCB_LAYER_ID aLid, bool aVis )
            {
                if( ap )
                {
                    ap->SetLayerVisible( aLid, aVis );
                }
                else if( brd )
                {
                    LSET visSet = brd->GetVisibleLayers();
                    visSet.set( aLid, aVis );
                    brd->SetVisibleLayers( visSet );
                }
            };

            if( brd )
            {
                if( payload.rfind( "LIXTEEN_SET_ACTIVE_LAYER:", 0 ) == 0 )
                {
                    int rawId = -1;
                    try
                    {
                        rawId = std::stoi( payload.substr( 25 ) );
                    }
                    catch( ... )
                    {
                        rawId = -1;
                    }
                    if( rawId >= 0 && rawId < PCB_LAYER_ID_COUNT )
                    {
                        const PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( rawId );
                        if( brd->GetEnabledLayers().test( lid ) )
                        {
                            setLayerVis( lid, true );
                            ROUTER_TOOL* rt = ( IsCopperLayer( lid ) && m_toolManager )
                                                  ? m_toolManager->GetTool<ROUTER_TOOL>()
                                                  : nullptr;
                            if( !rt || !rt->IsToolActive() || !rt->RequestLiveLayerSwitch( lid ) )
                                SetActiveLayer( lid, false );  // coalesce repaint, preserve each layer action
                        }
                    }
                }
                else if( payload.rfind( "LIXTEEN_TOGGLE_LAYER_VISIBLE:", 0 ) == 0 )
                {
                    int rawId = -1;
                    try
                    {
                        rawId = std::stoi( payload.substr( 29 ) );
                    }
                    catch( ... )
                    {
                        rawId = -1;
                    }
                    if( rawId >= 0 && rawId < PCB_LAYER_ID_COUNT )
                    {
                        const PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( rawId );
                        if( brd->GetEnabledLayers().test( lid ) )
                        {
                            const bool curVis = brd->IsLayerVisible( lid );
                            setLayerVis( lid, !curVis );
                            if( GetCanvas() )
                                GetCanvas()->Refresh();
                        }
                    }
                }
                else if( payload.rfind( "LIXTEEN_LAYER_PRESET:", 0 ) == 0 )
                {
                    const std::string preset = payload.substr( 21 );
                    if( preset == "toggle_high_contrast" || preset == "solo_active" )
                    {
                        if( m_toolManager )
                            m_toolManager->RunAction( ACTIONS::highContrastMode, true );
                    }
                    else if( preset == "show_all_common" )
                    {
                        const LSET enabled = brd->GetEnabledLayers();
                        const std::vector<PCB_LAYER_ID> extras = {
                            F_SilkS, B_SilkS, Edge_Cuts, F_Mask, B_Mask, F_Paste, B_Paste, F_Fab, B_Fab
                        };
                        for( PCB_LAYER_ID lid : enabled.CuStack() )
                            setLayerVis( lid, true );
                        for( PCB_LAYER_ID lid : extras )
                        {
                            if( enabled.test( lid ) )
                                setLayerVis( lid, true );
                        }
                        if( GetCanvas() )
                            GetCanvas()->Refresh();
                    }
                    else if( preset == "show_copper_only" )
                    {
                        const LSET enabled = brd->GetEnabledLayers();
                        for( PCB_LAYER_ID lid : enabled.Seq() )
                        {
                            const bool keep = IsCopperLayer( lid ) || lid == Edge_Cuts;
                            setLayerVis( lid, keep );
                        }
                        if( GetCanvas() )
                            GetCanvas()->Refresh();
                    }
                }
            }

            nlohmann::json layersArr = nlohmann::json::array();
            int            activeId  = static_cast<int>( GetActiveLayer() );
            int            copperCnt = 0;

            if( brd )
            {
                const LSET enabled = brd->GetEnabledLayers();
                auto pushLayer = [&]( PCB_LAYER_ID aLid, const char* aCat, int aCuIdx )
                {
                    if( !enabled.test( aLid ) )
                        return;

                    COLOR4D c = theme ? theme->GetColor( aLid ) : COLOR4D( 0.5, 0.5, 0.5, 1.0 );
                    const int r = std::clamp( static_cast<int>( std::lround( c.r * 255.0 ) ), 0, 255 );
                    const int g = std::clamp( static_cast<int>( std::lround( c.g * 255.0 ) ), 0, 255 );
                    const int b = std::clamp( static_cast<int>( std::lround( c.b * 255.0 ) ), 0, 255 );

                    std::string dispName = toUtf8( brd->GetLayerName( aLid ) );
                    if( dispName.empty() )
                        dispName = toUtf8( LSET::Name( aLid ) );

                    layersArr.push_back( {
                        { "id", static_cast<int>( aLid ) },
                        { "name", std::move( dispName ) },
                        { "cat", aCat },
                        { "copper_idx", aCuIdx },
                        { "visible", brd->IsLayerVisible( aLid ) },
                        { "active", static_cast<int>( aLid ) == activeId },
                        { "r", r },
                        { "g", g },
                        { "b", b },
                    } );
                };

                int cuIdx = 0;
                for( PCB_LAYER_ID lid : enabled.CuStack() )
                {
                    ++cuIdx;
                    pushLayer( lid, "copper", cuIdx );
                }
                copperCnt = cuIdx;

                static const PCB_LAYER_ID kSilkEdge[] = {
                    F_SilkS, B_SilkS, Edge_Cuts, Margin
                };
                for( PCB_LAYER_ID lid : kSilkEdge )
                    pushLayer( lid, "silk_edge", 0 );

                static const PCB_LAYER_ID kMaskPaste[] = {
                    F_Paste, B_Paste, F_Mask, B_Mask
                };
                for( PCB_LAYER_ID lid : kMaskPaste )
                    pushLayer( lid, "mask_paste", 0 );

                static const PCB_LAYER_ID kFabMech[] = {
                    F_Fab, B_Fab, F_CrtYd, B_CrtYd,
                    Dwgs_User, Cmts_User, Eco1_User, Eco2_User,
                    User_1, User_2, User_3, User_4, User_5, User_6, User_7, User_8, User_9
                };
                for( PCB_LAYER_ID lid : kFabMech )
                    pushLayer( lid, "fab_mech", 0 );
            }

            const bool hiContrast =
                ( GetDisplayOptions().m_ContrastModeDisplay != HIGH_CONTRAST_MODE::NORMAL );

            payload = nlohmann::json{
                { "ok", brd != nullptr },
                { "active_layer_id", activeId },
                { "high_contrast", hiContrast },
                { "copper_count", copperCnt },
                { "layers", std::move( layersArr ) },
            }.dump();
            break;
        }

        if( payload == "LIXTEEN_GET_TOOLBAR_STATE" )
        {
            aHandled = true;
            bool routingActive = false;
            bool diffPairRoute = false;
            if( ROUTER_TOOL* routerTool = m_toolManager ? m_toolManager->GetTool<ROUTER_TOOL>() : nullptr )
            {
                routingActive = m_toolManager->IsToolActive( routerTool->GetId() );
                if( routingActive && routerTool->Router() )
                    diffPairRoute = ( routerTool->Router()->Mode() == PNS::PNS_MODE_ROUTE_DIFF_PAIR );
            }
            bool        tuningActive = false;
            std::string tuningModeStr = "single";
            if( DRAWING_TOOL* drawTool = m_toolManager ? m_toolManager->GetTool<DRAWING_TOOL>() : nullptr )
            {
                tuningActive = drawTool->IsTuningModeActive();
                if( tuningActive )
                {
                    const int tm = drawTool->GetActiveTuningMode();
                    tuningModeStr = ( tm == 1 ) ? "diff" : ( tm == 2 ? "skew" : "single" );
                }
            }

            const LIXTEEN_MEASURE_RUNTIME& mrt = LixteenGetMeasureRuntime();
            const bool measureToolOpen = mrt.active && ( mrt.editor == "pcb" );
            const LIXTEEN_PCB_TEXT_SESSION& ts = LixteenGetPcbTextSession();
            const bool textActive = ts.active && ( ts.draft != nullptr ) && ( ts.frame == this ) && GetBoard();
            const LIXTEEN_PCB_DRAW_PRESET_SESSION& dps = LixteenGetPcbDrawPresetSession();
            const bool drawPresetActive = dps.active && ( dps.frame == this ) && GetBoard();
            const bool hiContrast = ( GetDisplayOptions().m_ContrastModeDisplay != HIGH_CONTRAST_MODE::NORMAL );
            const bool fullCross  = ( GetGalDisplayOptions().m_crossHairMode != KIGFX::CROSS_HAIR_MODE::SMALL_CROSS );
            const bool ratsOn     = GetBoard() && GetBoard()->IsElementVisible( LAYER_RATSNEST );
            const bool flipped    = GetCanvas() && GetCanvas()->GetView() && GetCanvas()->GetView()->IsMirroredX();
            const bool v3dOpen    = Get3DViewerFrame() && !Get3DViewerFrame()->IsSuspended()
                                    && Get3DViewerFrame()->IsShown();
            const bool netHl      = GetBoard() && GetBoard()->IsHighLightNetON()
                                    && !GetBoard()->GetHighLightNetCodes().empty();

            nlohmann::json reply = {
                { "ok", true },
                { "editor", "pcb" },
                { "current_tool", CurrentToolName() },
                { "routing_active", routingActive },
                { "diff_pair_route", diffPairRoute },
                { "tuning_active", tuningActive },
                { "tuning_mode", tuningModeStr },
                { "measure_active", measureToolOpen },
                { "text_active", textActive },
                { "draw_preset_active", drawPresetActive },
                { "high_contrast", hiContrast },
                { "full_crosshair", fullCross },
                { "ratsnest_visible", ratsOn },
                { "board_flipped", flipped },
                { "viewer_3d_open", v3dOpen },
                { "net_highlighted", netHl },
            };
            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_GET_INSPECTOR_STATE" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            bool routingActive = false;
            ROUTER_TOOL* routerTool = m_toolManager ? m_toolManager->GetTool<ROUTER_TOOL>() : nullptr;
            if( routerTool )
                routingActive = m_toolManager->IsToolActive( routerTool->GetId() );

            DRAWING_TOOL* drawTool = m_toolManager ? m_toolManager->GetTool<DRAWING_TOOL>() : nullptr;
            const bool    tuningToolActive = drawTool && drawTool->IsTuningModeActive();
            PCB_TUNING_PATTERN* singleTuningPat = nullptr;
            if( !tuningToolActive && m_toolManager )
            {
                if( PCB_SELECTION_TOOL* st = m_toolManager->GetTool<PCB_SELECTION_TOOL>() )
                {
                    if( st->GetSelection().GetSize() == 1 )
                    {
                        EDA_ITEM* firstSel = st->GetSelection().Front();
                        if( firstSel && firstSel->Type() == PCB_GENERATOR_T )
                            singleTuningPat = dynamic_cast<PCB_TUNING_PATTERN*>( firstSel );
                    }
                }
            }
            const bool tuningActive = tuningToolActive || ( singleTuningPat != nullptr );

            LixteenSyncPcbMeasureAnchors( this );
            const LIXTEEN_MEASURE_RUNTIME& mrt = LixteenGetMeasureRuntime();
            const bool measureToolOpen = mrt.active && ( mrt.editor == "pcb" );
            const bool measureSelected = !measureToolOpen && ( mrt.editor == "pcb" )
                                         && ( mrt.selectedId != 0 ) && !mrt.history.empty();
            const bool measureActive   = measureToolOpen || measureSelected;
            const LIXTEEN_PCB_TEXT_SESSION& ts = LixteenGetPcbTextSession();
            const bool textActive = ts.active && ( ts.draft != nullptr ) && ( ts.frame == this ) && GetBoard();
            const LIXTEEN_PCB_DRAW_PRESET_SESSION& dps = LixteenGetPcbDrawPresetSession();
            const bool drawPresetActive = dps.active && ( dps.frame == this ) && GetBoard();

            nlohmann::json reply = {
                { "ok", true },
                { "editor", "pcb" },
                { "is_single_component", false },
                { "is_single_dimension", false },
                { "is_single_text", false },
                { "is_single_zone", false },
                { "text_active", textActive },
                { "draw_preset_active", drawPresetActive },
                { "measure_active", measureActive },
                { "selection_count", 0 },
                { "routing_active", routingActive },
                { "tuning_active", tuningActive },
                { "is_single_tuning", singleTuningPat != nullptr },
                { "unit_system", EDA_UNIT_UTILS::IsImperialUnit( GetUserUnits() ) ? "mil" : "mm" },
            };

            if( tuningActive && GetBoard() )
            {
                const BOARD_DESIGN_SETTINGS& bds = GetBoard()->GetDesignSettings();
                int modeIdx = 0;
                if( singleTuningPat )
                    modeIdx = static_cast<int>( singleTuningPat->GetTuningMode() );
                else if( drawTool )
                    modeIdx = drawTool->GetActiveTuningMode();

                const PNS::MEANDER_SETTINGS& ms = singleTuningPat
                                                      ? singleTuningPat->GetSettings()
                                                      : ( modeIdx == 1 ? bds.m_DiffPairMeanderSettings
                                                        : ( modeIdx == 2 ? bds.m_SkewMeanderSettings
                                                                         : bds.m_SingleTrackMeanderSettings ) );

                double targetMm = 0.0;
                double tolMm    = 0.10;
                bool   unconstrained = true;
                if( modeIdx == 2 )
                {
                    if( !ms.m_targetSkew.IsNull() && ms.m_targetSkew.Opt() != PNS::MEANDER_SETTINGS::SKEW_UNCONSTRAINED )
                    {
                        unconstrained = false;
                        targetMm = pcbIUScale.IUTomm( ms.m_targetSkew.Opt() );
                        tolMm    = std::max( 0.01, pcbIUScale.IUTomm( ms.m_targetSkew.Max() - ms.m_targetSkew.Min() ) * 0.5 );
                    }
                }
                else
                {
                    if( !ms.m_targetLength.IsNull() && ms.m_targetLength.Opt() != PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED )
                    {
                        unconstrained = false;
                        targetMm = pcbIUScale.IUTomm( ms.m_targetLength.Opt() );
                        tolMm    = std::max( 0.01, pcbIUScale.IUTomm( ms.m_targetLength.Max() - ms.m_targetLength.Min() ) * 0.5 );
                    }
                }

                std::string cornerStyle = "round";
                if( ms.m_cornerStyle == PNS::MEANDER_STYLE_CHAMFER ) cornerStyle = "chamfer";
                else if( ms.m_cornerStyle == PNS::MEANDER_STYLE_SAWTOOTH ) cornerStyle = "sawtooth";

                std::string netName;
                if( singleTuningPat )
                    netName = toUtf8( singleTuningPat->GetLastNetName() );
                else if( drawTool && drawTool->GetActiveTuningPattern() )
                    netName = toUtf8( drawTool->GetActiveTuningPattern()->GetLastNetName() );

                reply["meander"] = {
                    { "mode", modeIdx == 1 ? "diff" : ( modeIdx == 2 ? "skew" : "single" ) },
                    { "is_selected_item", singleTuningPat != nullptr },
                    { "net_name", netName },
                    { "unconstrained", unconstrained },
                    { "target_length_mm", targetMm },
                    { "tolerance_mm", tolMm },
                    { "min_amp_mm", pcbIUScale.IUTomm( ms.m_minAmplitude ) },
                    { "max_amp_mm", pcbIUScale.IUTomm( ms.m_maxAmplitude ) },
                    { "spacing_mm", pcbIUScale.IUTomm( ms.m_spacing ) },
                    { "step_mm", pcbIUScale.IUTomm( ms.m_step ) },
                    { "radius_pct", ms.m_cornerRadiusPercentage },
                    { "corner_style", cornerStyle },
                    { "single_sided", ms.m_singleSided },
                    { "override_rules", ms.m_overrideCustomRules },
                };
            }

            if( drawPresetActive && GetBoard() )
            {
                COLOR_SETTINGS* cuTheme = GetColorSettings();
                nlohmann::json  cuLayers = nlohmann::json::array();
                for( PCB_LAYER_ID lid : GetBoard()->GetEnabledLayers().CuStack() )
                {
                    std::string disp = toUtf8( GetBoard()->GetLayerName( lid ) );
                    if( disp.empty() ) disp = toUtf8( GetBoard()->GetStandardLayerName( lid ) );
                    if( disp == "F.Cu" ) disp = "Top";
                    else if( disp == "B.Cu" ) disp = "Bottom";
                    else if( disp.size() > 5 && disp.compare( 0, 2, "In" ) == 0
                             && disp.compare( disp.size() - 3, 3, ".Cu" ) == 0 )
                        disp = disp.substr( 0, disp.size() - 3 );

                    COLOR4D lc = cuTheme ? cuTheme->GetColor( lid ) : COLOR4D( 0.85, 0.25, 0.22, 1.0 );
                    cuLayers.push_back( {
                        { "id", static_cast<int>( lid ) },
                        { "name", std::move( disp ) },
                        { "r", std::clamp( static_cast<int>( std::lround( lc.r * 255.0 ) ), 0, 255 ) },
                        { "g", std::clamp( static_cast<int>( std::lround( lc.g * 255.0 ) ), 0, 255 ) },
                        { "b", std::clamp( static_cast<int>( std::lround( lc.b * 255.0 ) ), 0, 255 ) },
                    } );
                }

                // Build prioritized board nets list (GND & power rails first, then alphabetically up to 80)
                // Cached by (BOARD*, netCount) so 2,600+ nets aren't copied & sorted 3x/sec while idle.
                struct PrioritizedNetsCache
                {
                    const BOARD*   brd      = nullptr;
                    unsigned       netCount = 0;
                    nlohmann::json arr      = nlohmann::json::array();
                };
                static PrioritizedNetsCache s_prioNetsCache;
                const unsigned curPrioNetCount = GetBoard()->GetNetInfo().GetNetCount();
                if( s_prioNetsCache.brd != GetBoard() || s_prioNetsCache.netCount != curPrioNetCount )
                {
                    std::vector<std::pair<int, std::string>> powerNets, otherNets;
                    for( const auto& kv : GetBoard()->GetNetInfo().NetsByNetcode() )
                    {
                        NETINFO_ITEM* ni = kv.second;
                        if( !ni || ni->GetNetCode() <= 0 ) continue;
                        std::string nn = toUtf8( ni->GetShortNetname() );
                        if( nn.empty() ) continue;
                        std::string up = nn;
                        std::transform( up.begin(), up.end(), up.begin(), []( unsigned char c ) { return static_cast<char>( std::toupper( c ) ); } );
                        if( up == "GND" || up.find( "GND" ) != std::string::npos || up.find( "VCC" ) != std::string::npos
                            || up.find( "VDD" ) != std::string::npos || up.find( "3V3" ) != std::string::npos
                            || up.find( "5V" ) != std::string::npos || up.find( "12V" ) != std::string::npos
                            || up.find( "VBUS" ) != std::string::npos || up.find( "VBAT" ) != std::string::npos )
                        {
                            powerNets.emplace_back( ni->GetNetCode(), std::move( nn ) );
                        }
                        else
                        {
                            otherNets.emplace_back( ni->GetNetCode(), std::move( nn ) );
                        }
                    }
                    auto netCmp = []( const auto& a, const auto& b )
                    {
                        if( a.second == "GND" ) return true;
                        if( b.second == "GND" ) return false;
                        return a.second < b.second;
                    };
                    std::sort( powerNets.begin(), powerNets.end(), netCmp );
                    std::sort( otherNets.begin(), otherNets.end(), netCmp );
                    nlohmann::json builtArr = nlohmann::json::array();
                    for( const auto& p : powerNets )
                    {
                        builtArr.push_back( { { "code", p.first }, { "name", p.second } } );
                        if( builtArr.size() >= 80 ) break;
                    }
                    for( const auto& p : otherNets )
                    {
                        if( builtArr.size() >= 80 ) break;
                        builtArr.push_back( { { "code", p.first }, { "name", p.second } } );
                    }
                    s_prioNetsCache.brd      = GetBoard();
                    s_prioNetsCache.netCount = curPrioNetCount;
                    s_prioNetsCache.arr      = std::move( builtArr );
                }
                nlohmann::json netsArr = s_prioNetsCache.arr;

                nlohmann::json viaPresetsArr = nlohmann::json::array();
                {
                    struct ViaPresetRow
                    {
                        double      dMm;
                        double      hMm;
                        std::string label;
                        bool        fromRule;
                        bool        builtinJlc;
                    };
                    std::vector<ViaPresetRow> rows = {
                        { 0.5080, 0.3048, "12-20", false, true },
                        { 0.4064, 0.2540, "10-16", false, true },
                        { 0.3048, 0.2032, "8-12",  false, true },
                    };
                    const BOARD_DESIGN_SETTINGS& bds = GetBoard()->GetDesignSettings();
                    for( size_t vi = 1; vi < bds.m_ViasDimensionsList.size(); ++vi )
                    {
                        const auto& vd = bds.m_ViasDimensionsList[vi];
                        if( vd.m_Diameter <= 0 || vd.m_Drill <= 0 )
                            continue;
                        const double dMm = pcbIUScale.IUTomm( vd.m_Diameter );
                        const double hMm = pcbIUScale.IUTomm( vd.m_Drill );
                        bool matched = false;
                        for( auto& row : rows )
                        {
                            if( std::abs( row.dMm - dMm ) <= 0.008 && std::abs( row.hMm - hMm ) <= 0.008 )
                            {
                                row.fromRule = true;
                                matched      = true;
                                break;
                            }
                        }
                        if( !matched )
                        {
                            const double hMil = hMm / 0.0254;
                            const double dMil = dMm / 0.0254;
                            char lblBuf[48]{};
                            if( std::abs( hMil - std::round( hMil ) ) < 0.15
                                && std::abs( dMil - std::round( dMil ) ) < 0.15 )
                            {
                                std::snprintf( lblBuf, sizeof( lblBuf ), "%.0f-%.0f",
                                               std::round( hMil ), std::round( dMil ) );
                            }
                            else
                            {
                                std::snprintf( lblBuf, sizeof( lblBuf ), "%.2f/%.2f", hMm, dMm );
                            }
                            rows.push_back( { dMm, hMm, lblBuf, true, false } );
                        }
                    }
                    for( const auto& row : rows )
                    {
                        viaPresetsArr.push_back( {
                            { "diameter_mm", row.dMm },
                            { "drill_mm", row.hMm },
                            { "label", row.label },
                            { "source", row.fromRule ? "rule" : "builtin" },
                            { "builtin_jlc", row.builtinJlc },
                        } );
                    }
                }

                reply["draw_preset"] = {
                    { "mode", dps.mode },
                    { "version", dps.version },
                    { "skip_modal", dps.skipModal },
                    { "draw_shape", dps.drawShape },
                    { "net_code", dps.netCode },
                    { "net_name", dps.netName },
                    { "priority", dps.priority },
                    { "pad_connection", dps.padConnection },
                    { "clearance_mm", dps.clearanceMm },
                    { "auto_fill", dps.autoFillOnClose },
                    { "static_soldermask", dps.staticSolderMask },
                    { "keepout_preset", dps.keepoutPreset },
                    { "ko_all_cu", dps.koAllCuLayers },
                    { "ko_no_zones", dps.koNoZones },
                    { "ko_no_tracks", dps.koNoTracks },
                    { "ko_no_vias", dps.koNoVias },
                    { "ko_no_pads", dps.koNoPads },
                    { "ko_no_footprints", dps.koNoFootprints },
                    { "via_lock_net", dps.viaLockNet },
                    { "via_net_code", dps.viaNetCode },
                    { "via_net_name", dps.viaNetName },
                    { "via_diameter_mm", dps.viaDiamMm },
                    { "via_drill_mm", dps.viaDrillMm },
                    { "via_type", dps.viaType },
                    { "preset_vias", std::move( viaPresetsArr ) },
                    { "active_layer_id", static_cast<int>( GetActiveLayer() ) },
                    { "copper_layers", std::move( cuLayers ) },
                    { "board_nets", std::move( netsArr ) },
                };
            }

            if( routingActive && routerTool && routerTool->Router() && GetBoard() )
            {
                PNS::ROUTER*           pr   = routerTool->Router();
                PNS::ROUTING_SETTINGS& rset = pr->Settings();
                const PNS::SIZES_SETTINGS& rsz = pr->Sizes();
                BOARD_DESIGN_SETTINGS& bds  = GetBoard()->GetDesignSettings();
                PCBNEW_SETTINGS*       pcfg = GetPcbNewSettings();

                const bool inProg   = pr->RoutingInProgress();
                const bool isDiff   = ( pr->Mode() == PNS::PNS_MODE_ROUTE_DIFF_PAIR );
                std::string netName;
                std::string netClass;
                std::string diffPairName;
                double      lengthMm = 0.0;

                if( !pr->GetCurrentNets().empty() )
                {
                    if( NETINFO_ITEM* ni = static_cast<NETINFO_ITEM*>( pr->GetCurrentNets()[0] ) )
                    {
                        netName  = toUtf8( ni->GetShortNetname() );
                        netClass = ni->GetNetClass() ? toUtf8( ni->GetNetClass()->GetName() ) : std::string();
                        const int    ncode      = ni->GetNetCode();
                        const size_t trackCount = GetBoard()->Tracks().size();
                        struct RouteNetLenCache
                        {
                            const BOARD* brd        = nullptr;
                            int          netCode    = -1;
                            size_t       trackCount = 0;
                            double       baseLenMm  = 0.0;
                        };
                        static RouteNetLenCache s_routeLenCache;
                        if( s_routeLenCache.brd != GetBoard()
                            || s_routeLenCache.netCode != ncode
                            || s_routeLenCache.trackCount != trackCount )
                        {
                            double baseMm = 0.0;
                            for( const PCB_TRACK* tr : GetBoard()->Tracks() )
                            {
                                if( tr && tr->Type() != PCB_VIA_T && tr->GetNetCode() == ncode )
                                    baseMm += pcbIUScale.IUTomm( tr->GetLength() );
                            }
                            s_routeLenCache.brd        = GetBoard();
                            s_routeLenCache.netCode    = ncode;
                            s_routeLenCache.trackCount = trackCount;
                            s_routeLenCache.baseLenMm  = baseMm;
                        }
                        lengthMm = s_routeLenCache.baseLenMm;
                        if( pr->Placer() )
                        {
                            PNS::ITEM_SET liveTraces = pr->Placer()->Traces();
                            for( const PNS::ITEM* it : liveTraces )
                            {
                                if( !it || it->Net() != pr->GetCurrentNets()[0] ) continue;
                                if( it->Kind() == PNS::ITEM::LINE_T )
                                    lengthMm += pcbIUScale.IUTomm( static_cast<const PNS::LINE*>( it )->CLine().Length() );
                                else if( it->Kind() == PNS::ITEM::SEGMENT_T )
                                    lengthMm += pcbIUScale.IUTomm( static_cast<const PNS::SEGMENT*>( it )->Seg().Length() );
                            }
                        }
                    }
                    if( isDiff && pr->GetCurrentNets().size() >= 2 )
                    {
                        if( NETINFO_ITEM* n2 = static_cast<NETINFO_ITEM*>( pr->GetCurrentNets()[1] ) )
                            diffPairName = netName + " / " + toUtf8( n2->GetShortNetname() );
                    }
                }

                // Approximate delay ps using outer ~5.8 ps/mm, inner ~6.8 ps/mm
                PCB_LAYER_ID activeLyr = GetActiveLayer();
                if( inProg && routerTool->GetInterface() )
                {
                    PCB_LAYER_ID pnsBoardLyr = routerTool->GetInterface()->GetBoardLayerFromPNSLayer( pr->GetCurrentLayer() );
                    if( pr->IsPlacingVia() )
                    {
                        if( std::optional<int> pairedPns = pr->Sizes().PairedLayer( pr->GetCurrentLayer() ) )
                        {
                            const PCB_LAYER_ID pendingLyr = routerTool->GetInterface()->GetBoardLayerFromPNSLayer( *pairedPns );
                            if( IsCopperLayer( pendingLyr ) )
                                pnsBoardLyr = pendingLyr;
                        }
                    }
                    if( IsCopperLayer( pnsBoardLyr ) )
                        activeLyr = pnsBoardLyr;
                }
                const double psPerMm = ( activeLyr == F_Cu || activeLyr == B_Cu ) ? 5.85 : 6.75;
                const double delayPs = lengthMm * psPerMm;

                COLOR_SETTINGS* cuTheme = GetColorSettings();
                nlohmann::json cuLayers = nlohmann::json::array();
                for( PCB_LAYER_ID lid : GetBoard()->GetEnabledLayers().CuStack() )
                {
                    std::string rawName = toUtf8( GetBoard()->GetLayerName( lid ) );
                    std::string canon   = toUtf8( GetBoard()->GetStandardLayerName( lid ) );
                    std::string disp    = rawName.empty() ? canon : rawName;
                    if( disp == "F.Cu" )
                        disp = "Top";
                    else if( disp == "B.Cu" )
                        disp = "Bottom";
                    else if( disp.size() > 5 && disp.compare( 0, 2, "In" ) == 0
                             && disp.compare( disp.size() - 3, 3, ".Cu" ) == 0 )
                    {
                        disp = disp.substr( 0, disp.size() - 3 );
                    }

                    COLOR4D lc = cuTheme ? cuTheme->GetColor( lid ) : COLOR4D( 0.85, 0.25, 0.22, 1.0 );
                    const int r = std::clamp( static_cast<int>( std::lround( lc.r * 255.0 ) ), 0, 255 );
                    const int g = std::clamp( static_cast<int>( std::lround( lc.g * 255.0 ) ), 0, 255 );
                    const int b = std::clamp( static_cast<int>( std::lround( lc.b * 255.0 ) ), 0, 255 );

                    cuLayers.push_back( {
                        { "id", static_cast<int>( lid ) },
                        { "name", std::move( disp ) },
                        { "canonical", std::move( canon ) },
                        { "r", r },
                        { "g", g },
                        { "b", b },
                    } );
                }

                nlohmann::json widthPresets = nlohmann::json::array();
                for( int wIU : bds.m_TrackWidthList )
                {
                    if( wIU > 0 )
                        widthPresets.push_back( pcbIUScale.IUTomm( wIU ) );
                }

                std::string modeStr = "shove";
                if( rset.Mode() == PNS::RM_Walkaround )         modeStr = "walkaround";
                else if( rset.Mode() == PNS::RM_MarkObstacles ) modeStr = "highlight";

                std::string cornerStr = "45";
                if( rset.GetFreeAngleMode() )
                    cornerStr = "free";
                else if( rset.GetCornerMode() == DIRECTION_45::CORNER_MODE::ROUNDED_90 )
                    cornerStr = "arc90";
                else if( rset.GetCornerMode() == DIRECTION_45::CORNER_MODE::ROUNDED_45 )
                    cornerStr = "arc";
                else if( rset.GetCornerMode() == DIRECTION_45::CORNER_MODE::MITERED_90 )
                    cornerStr = "90";

                std::string glossStr = "medium";
                if( rset.OptimizerEffort() == PNS::OE_LOW )       glossStr = "low";
                else if( rset.OptimizerEffort() == PNS::OE_FULL ) glossStr = "full";

                std::string viaTypeStr = "through";
                if( rsz.ViaType() == VIATYPE::BLIND || rsz.ViaType() == VIATYPE::BURIED )
                    viaTypeStr = "blind";
                else if( rsz.ViaType() == VIATYPE::MICROVIA )
                    viaTypeStr = "micro";

                const int curTrackW   = inProg ? rsz.TrackWidth() : bds.GetCurrentTrackWidth();
                const int curViaD     = inProg ? rsz.ViaDiameter() : bds.GetCurrentViaSize();
                const int curViaH     = inProg ? rsz.ViaDrill() : bds.GetCurrentViaDrill();
                const int curDiffW    = inProg ? rsz.DiffPairWidth() : bds.GetCurrentDiffPairWidth();
                const int curDiffGap  = inProg ? rsz.DiffPairGap() : bds.GetCurrentDiffPairGap();
                const int curDiffVGap = inProg ? rsz.EffectiveDiffPairViaGap() : bds.GetCurrentDiffPairViaGap();

                nlohmann::json viaPresets = nlohmann::json::array();
                {
                    struct ViaPresetRow
                    {
                        double      dMm;
                        double      hMm;
                        std::string label;
                        bool        fromRule;
                        bool        builtinJlc;
                    };
                    std::vector<ViaPresetRow> rows = {
                        { 0.5080, 0.3048, "12-20", false, true },
                        { 0.4064, 0.2540, "10-16", false, true },
                        { 0.3048, 0.2032, "8-12",  false, true },
                    };
                    for( size_t vi = 1; vi < bds.m_ViasDimensionsList.size(); ++vi )
                    {
                        const auto& vd = bds.m_ViasDimensionsList[vi];
                        if( vd.m_Diameter <= 0 || vd.m_Drill <= 0 )
                            continue;
                        const double dMm = pcbIUScale.IUTomm( vd.m_Diameter );
                        const double hMm = pcbIUScale.IUTomm( vd.m_Drill );
                        bool matched = false;
                        for( auto& row : rows )
                        {
                            if( std::abs( row.dMm - dMm ) <= 0.008 && std::abs( row.hMm - hMm ) <= 0.008 )
                            {
                                row.fromRule = true;
                                matched      = true;
                                break;
                            }
                        }
                        if( !matched )
                        {
                            const double hMil = hMm / 0.0254;
                            const double dMil = dMm / 0.0254;
                            char lblBuf[48]{};
                            if( std::abs( hMil - std::round( hMil ) ) < 0.15
                                && std::abs( dMil - std::round( dMil ) ) < 0.15 )
                            {
                                std::snprintf( lblBuf, sizeof( lblBuf ), "%.0f-%.0f",
                                               std::round( hMil ), std::round( dMil ) );
                            }
                            else
                            {
                                std::snprintf( lblBuf, sizeof( lblBuf ), "%.2f/%.2f", hMm, dMm );
                            }
                            rows.push_back( { dMm, hMm, lblBuf, true, false } );
                        }
                    }
                    for( const auto& row : rows )
                    {
                        viaPresets.push_back( {
                            { "diameter_mm", row.dMm },
                            { "drill_mm", row.hMm },
                            { "label", row.label },
                            { "source", row.fromRule ? "rule" : "builtin" },
                            { "builtin_jlc", row.builtinJlc },
                        } );
                    }
                }

                nlohmann::json diffPresets = nlohmann::json::array();
                for( size_t di = 1; di < bds.m_DiffPairDimensionsList.size(); ++di )
                {
                    const auto& dpd = bds.m_DiffPairDimensionsList[di];
                    if( dpd.m_Width > 0 )
                    {
                        diffPresets.push_back( {
                            { "width_mm", pcbIUScale.IUTomm( dpd.m_Width ) },
                            { "gap_mm", pcbIUScale.IUTomm( dpd.m_Gap > 0 ? dpd.m_Gap : curDiffGap ) },
                            { "via_gap_mm", pcbIUScale.IUTomm( dpd.m_ViaGap > 0 ? dpd.m_ViaGap : dpd.m_Gap ) },
                        } );
                    }
                }

                // Real-time stackup impedance estimation (cached across unchanged layer/width/stackup)
                double zOhm = 0.0;
                {
                    struct RouteImpedanceCache
                    {
                        const BOARD* brd      = nullptr;
                        int          cuCount  = 0;
                        int          thickIU  = 0;
                        int          layerId  = -1;
                        bool         isDiff   = false;
                        int          widthIU  = 0;
                        int          gapIU    = 0;
                        double       zOhm     = 0.0;
                    };
                    static RouteImpedanceCache s_impCache;
                    const int effWidthIU = isDiff ? curDiffW : curTrackW;
                    const int cuCnt      = GetBoard()->GetCopperLayerCount();
                    const int thickIU    = bds.GetBoardThickness();
                    if( s_impCache.brd != GetBoard()
                        || s_impCache.cuCount != cuCnt
                        || s_impCache.thickIU != thickIU
                        || s_impCache.layerId != static_cast<int>( activeLyr )
                        || s_impCache.isDiff != isDiff
                        || s_impCache.widthIU != effWidthIU
                        || s_impCache.gapIU != curDiffGap )
                    {
                        const lixteen::pcb::StackupSnapshot snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( GetBoard() );
                        const std::string lyrKey = toUtf8( GetBoard()->GetLayerName( activeLyr ) );
                        lixteen::pcb::ImpedanceGeometryParams gp;
                        gp.copper_layer_index = lixteen::pcb::ResolveCopperLayerIndexByName( snap, lyrKey );
                        gp.is_differential    = isDiff;
                        gp.width_mm           = std::max( 0.025, pcbIUScale.IUTomm( effWidthIU ) );
                        gp.diff_gap_mm        = std::max( 0.025, pcbIUScale.IUTomm( curDiffGap ) );
                        const auto impRes     = lixteen::pcb::AnalyzeTraceImpedance( snap, gp );
                        s_impCache.brd        = GetBoard();
                        s_impCache.cuCount    = cuCnt;
                        s_impCache.thickIU    = thickIU;
                        s_impCache.layerId    = static_cast<int>( activeLyr );
                        s_impCache.isDiff     = isDiff;
                        s_impCache.widthIU    = effWidthIU;
                        s_impCache.gapIU      = curDiffGap;
                        s_impCache.zOhm       = impRes.valid ? ( isDiff ? impRes.zdiff_ohms : impRes.z0_ohms ) : 0.0;
                    }
                    zOhm = s_impCache.zOhm;
                }

                reply["routing"] = {
                    { "in_progress", inProg },
                    { "is_diff_pair", isDiff },
                    { "net_name", netName },
                    { "net_class", netClass },
                    { "diff_pair", diffPairName },
                    { "length_mm", lengthMm },
                    { "delay_ps", delayPs },
                    { "z_ohm", zOhm },
                    { "active_layer_id", static_cast<int>( activeLyr ) },
                    { "active_layer_name", toUtf8( GetBoard()->GetLayerName( activeLyr ) ) },
                    { "copper_layers", std::move( cuLayers ) },
                    { "track_width_mm", pcbIUScale.IUTomm( isDiff ? curDiffW : curTrackW ) },
                    { "diff_width_mm", pcbIUScale.IUTomm( curDiffW ) },
                    { "diff_gap_mm", pcbIUScale.IUTomm( curDiffGap ) },
                    { "diff_via_gap_mm", pcbIUScale.IUTomm( curDiffVGap ) },
                    { "via_diameter_mm", pcbIUScale.IUTomm( curViaD ) },
                    { "via_drill_mm", pcbIUScale.IUTomm( curViaH ) },
                    { "via_type", viaTypeStr },
                    { "preset_widths_mm", std::move( widthPresets ) },
                    { "preset_vias", std::move( viaPresets ) },
                    { "diff_presets", std::move( diffPresets ) },
                    { "mode", modeStr },
                    { "corner_mode", cornerStr },
                    { "gloss", glossStr },
                    { "shove_vias", rset.ShoveVias() },
                    { "remove_loops", rset.RemoveLoops() },
                    { "smooth_dragged", rset.SmoothDraggedSegments() },
                    { "show_clearance", pcfg ? ( pcfg->m_Display.m_TrackClearance != DO_NOT_SHOW_CLEARANCE ) : false },
                    { "auto_return_gnd_vias", LixteenGetAutoReturnGndVias() },
                    { "use_custom_track_width", bds.UseCustomTrackWidth() },
                    { "use_custom_via_size", bds.UseCustomViaSize() },
                    { "use_netclass_track", bds.UseNetClassTrack() },
                    { "use_netclass_via", bds.UseNetClassVia() },
                    { "blind_vias_allowed", ( GetBoard()->GetCopperLayerCount() > 2 ) },
                    { "micro_vias_allowed", ( bds.m_MicroViasMinDrill > 0 ) },
                };
            }

            if( measureActive )
            {
                nlohmann::json histArr = nlohmann::json::array();
                for( auto it = mrt.history.rbegin(); it != mrt.history.rend(); ++it )
                {
                    histArr.push_back( {
                        { "id", it->id },
                        { "display_mode", LixteenMeasureModeToString( it->displayMode ) },
                        { "dist_mm", it->distMm },
                        { "dx_mm", it->dxMm },
                        { "dy_mm", it->dyMm },
                        { "angle_deg", it->angleDeg },
                        { "start_snap", it->startSnapLabel },
                        { "end_snap", it->endSnapLabel },
                        { "end_target", it->endAnchor.targetDisplayName },
                    } );
                }
                LIXTEEN_MEASURE_DISPLAY_MODE activeMode = mrt.defaultDisplayMode;
                if( mrt.selectedId != 0 )
                {
                    for( const auto& r : mrt.history )
                    {
                        if( r.id == mrt.selectedId )
                        {
                            activeMode = r.displayMode;
                            break;
                        }
                    }
                }
                reply["measure"] = {
                    { "version", mrt.version },
                    { "tool_active", measureToolOpen },
                    { "measuring", mrt.measuring },
                    { "has_value", mrt.hasValue },
                    { "selected_id", mrt.selectedId },
                    { "display_mode", LixteenMeasureModeToString( activeMode ) },
                    { "dist_mm", mrt.current.distMm },
                    { "dx_mm", mrt.current.dxMm },
                    { "dy_mm", mrt.current.dyMm },
                    { "angle_deg", mrt.current.angleDeg },
                    { "x1_mm", mrt.current.x1Mm },
                    { "y1_mm", mrt.current.y1Mm },
                    { "x2_mm", mrt.current.x2Mm },
                    { "y2_mm", mrt.current.y2Mm },
                    { "start_snap", mrt.current.startSnapLabel },
                    { "end_snap", mrt.current.endSnapLabel },
                    { "end_target", mrt.current.endAnchor.targetDisplayName },
                    { "hover_snapped", mrt.hoverSnapped },
                    { "hover_label", mrt.hoverSnapLabel },
                    { "hover_kind", mrt.hoverSnapKind },
                    { "snap", {
                        { "pad_center", mrt.snap.padCenter },
                        { "via_center", mrt.snap.viaCenter },
                        { "fp_center", mrt.snap.fpCenter },
                        { "vertex", mrt.snap.vertex },
                        { "midpoint", mrt.snap.midpoint },
                        { "arc_center", mrt.snap.arcCenter },
                        { "grid", mrt.snap.grid },
                        { "keep_history", mrt.snap.keepHistory },
                    } },
                    { "history", std::move( histArr ) },
                };
            }

            if( BOARD* brd = GetBoard() )
            {
                // Cache board_summary across 320 ms inspector polling ticks: on dense 14-layer
                // boards (100k+ tracks, 2k+ footprints, 2.6k+ nets), re-scanning every item and
                // re-reading RigidFlex JSON from disk 3x/sec caused severe UI/zoom stutters.
                static LixteenBoardSummaryCache s_summaryCache;
                const std::string curBoardPath = toUtf8( brd->GetFileName() );
                const PCB_LAYER_ID actLyr      = GetActiveLayer();
                const int curCopperLayers      = brd->GetCopperLayerCount();
                const int curThicknessIU       = brd->GetDesignSettings().GetBoardThickness();
                const size_t curFpCount        = brd->Footprints().size();
                const size_t curTrkCount       = brd->Tracks().size();
                const size_t curZoneCount      = brd->Zones().size();
                const int curNetCount          = static_cast<int>( brd->GetNetCount() );
                const bool curModified         = IsContentModified();
                const auto nowTp               = std::chrono::steady_clock::now();
                const auto ttlMs               = curModified
                                                         ? std::chrono::milliseconds( 1500 )
                                                         : std::chrono::milliseconds( 5000 );

                const bool cacheHit = s_summaryCache.valid
                                      && s_summaryCache.boardPtr == brd
                                      && s_summaryCache.boardPath == curBoardPath
                                      && s_summaryCache.activeLayer == static_cast<int>( actLyr )
                                      && s_summaryCache.copperLayers == curCopperLayers
                                      && s_summaryCache.thicknessIU == curThicknessIU
                                      && s_summaryCache.fpCount == curFpCount
                                      && s_summaryCache.trkCount == curTrkCount
                                      && s_summaryCache.zoneCount == curZoneCount
                                      && s_summaryCache.netCount == curNetCount
                                      && s_summaryCache.modified == curModified
                                      && s_summaryCache.revision == g_lixteenBoardSummaryRevision
                                      && ( nowTp - s_summaryCache.builtAt ) < ttlMs;

                if( cacheHit )
                {
                    reply["board_summary"] = s_summaryCache.summary;
                }
                else
                {
                const BOX2I      edgeBox = brd->GetBoardEdgesBoundingBox();
                const wxFileName bfn( brd->GetFileName() );
                const double bwMm = edgeBox.GetWidth() > 0 ? pcbIUScale.IUTomm( edgeBox.GetWidth() ) : 0.0;
                const double bhMm = edgeBox.GetHeight() > 0 ? pcbIUScale.IUTomm( edgeBox.GetHeight() ) : 0.0;
                const double areaCm2 = ( bwMm > 0.05 && bhMm > 0.05 ) ? ( bwMm * bhMm / 100.0 ) : 0.0;

                COLOR_SETTINGS* theme = GetColorSettings();
                auto colorToHex = []( const COLOR4D& c ) -> std::string
                {
                    const int r = std::clamp( static_cast<int>( std::lround( c.r * 255.0 ) ), 0, 255 );
                    const int g = std::clamp( static_cast<int>( std::lround( c.g * 255.0 ) ), 0, 255 );
                    const int b = std::clamp( static_cast<int>( std::lround( c.b * 255.0 ) ), 0, 255 );
                    char hx[16]{};
                    std::snprintf( hx, sizeof( hx ), "#%02X%02X%02X", r, g, b );
                    return std::string( hx );
                };
                const std::string activeColorHex = colorToHex(
                        theme ? theme->GetColor( actLyr ) : COLOR4D( 0.78, 0.20, 0.20, 1.0 ) );

                int fpTop = 0, fpBot = 0, fpSmd = 0, fpTht = 0;
                for( const FOOTPRINT* fp : brd->Footprints() )
                {
                    if( !fp ) continue;
                    if( fp->GetLayer() == B_Cu ) ++fpBot;
                    else ++fpTop;
                    const int attrs = fp->GetAttributes();
                    if( attrs & FP_SMD ) ++fpSmd;
                    else if( attrs & FP_THROUGH_HOLE ) ++fpTht;
                }

                int viaCount = 0, trackCount = 0;
                for( const PCB_TRACK* trk : brd->Tracks() )
                {
                    if( !trk ) continue;
                    if( trk->Type() == PCB_VIA_T ) ++viaCount;
                    else ++trackCount;
                }
                const int zoneCount = static_cast<int>( brd->Zones().size() );

                // Net 0 is the implicit unconnected/no-net code; exclude it from user net counts
                const int netCount = std::max( 0, static_cast<int>( brd->GetNetCount() ) - 1 );
                int unroutedAirwires = 0;
                int unroutedNets     = 0;
                if( std::shared_ptr<CONNECTIVITY_DATA> conn = brd->GetConnectivity() )
                {
                    unroutedAirwires = static_cast<int>( conn->GetUnconnectedCount( false ) );
                    const int maxNc  = conn->GetNetCount();
                    for( int nc = 1; nc < maxNc; ++nc )
                    {
                        if( RN_NET* rn = conn->GetRatsnestForNet( nc ); rn && !rn->GetEdges().empty() )
                            ++unroutedNets;
                    }
                }

                const BOARD_STACKUP& stackup = brd->GetDesignSettings().GetStackupDescriptor();
                std::string maskColorStr;
                nlohmann::json stackupArr = nlohmann::json::array();

                auto layerRoleLabel = [&]( PCB_LAYER_ID lid ) -> std::string
                {
                    switch( brd->GetLayerType( lid ) )
                    {
                    case LT_POWER:  return "电源/地层";
                    case LT_MIXED:  return "混合层";
                    case LT_JUMPER: return "跳线层";
                    case LT_SIGNAL:
                    default:        return "信号层";
                    }
                };

                for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
                {
                    if( !item || !item->IsEnabled() )
                        continue;
                    if( item->GetType() == BS_ITEM_TYPE_SOLDERMASK && maskColorStr.empty() )
                    {
                        maskColorStr = toUtf8( item->GetColor() );
                    }
                    else if( item->GetType() == BS_ITEM_TYPE_COPPER )
                    {
                        const PCB_LAYER_ID lid = item->GetBrdLayerId();
                        if( lid == UNDEFINED_LAYER || !brd->IsLayerEnabled( lid ) )
                            continue;
                        double cuMm = pcbIUScale.IUTomm( item->GetThickness() );
                        if( cuMm <= 0.001 ) cuMm = 0.035;
                        const COLOR4D col = theme ? theme->GetColor( lid ) : COLOR4D( 0.78, 0.25, 0.22, 1.0 );
                        stackupArr.push_back( {
                            { "name", toUtf8( brd->GetLayerName( lid ) ) },
                            { "role", layerRoleLabel( lid ) },
                            { "thickness_mm", cuMm },
                            { "color", colorToHex( col ) },
                            { "is_active", lid == actLyr },
                        } );
                    }
                }

                if( stackupArr.empty() )
                {
                    const LSET cuSet = brd->GetEnabledLayers() & LSET::AllCuMask();
                    for( PCB_LAYER_ID lid : cuSet.CuStack() )
                    {
                        const COLOR4D col = theme ? theme->GetColor( lid ) : COLOR4D( 0.78, 0.25, 0.22, 1.0 );
                        stackupArr.push_back( {
                            { "name", toUtf8( brd->GetLayerName( lid ) ) },
                            { "role", layerRoleLabel( lid ) },
                            { "thickness_mm", 0.035 },
                            { "color", colorToHex( col ) },
                            { "is_active", lid == actLyr },
                        } );
                    }
                }

                auto friendlyMaskName = []( const std::string& raw ) -> std::string
                {
                    if( raw.empty() ) return {};
                    std::string low = raw;
                    std::transform( low.begin(), low.end(), low.begin(),
                                    []( unsigned char ch ) { return static_cast<char>( std::tolower( ch ) ); } );
                    if( low == "green" )  return "绿油";
                    if( low == "black" )  return "黑油";
                    if( low == "red" )    return "红油";
                    if( low == "blue" )   return "蓝油";
                    if( low == "white" )  return "白油";
                    if( low == "yellow" ) return "黄油";
                    if( low == "purple" ) return "紫油";
                    return raw;
                };
                const std::string finishStr = toUtf8( stackup.m_FinishType );
                const std::string maskZh    = friendlyMaskName( maskColorStr );
                std::string maskFinish;
                if( !maskZh.empty() && !finishStr.empty() && finishStr != "Not specified" )
                    maskFinish = maskZh + " · " + finishStr;
                else if( !maskZh.empty() )
                    maskFinish = maskZh;
                else if( !finishStr.empty() && finishStr != "Not specified" )
                    maskFinish = finishStr;
                else
                    maskFinish = "FR-4 标准工艺";

                const double minXmm = edgeBox.GetWidth() > 0 ? pcbIUScale.IUTomm( edgeBox.GetLeft() ) : 0.0;
                const double minYmm = edgeBox.GetHeight() > 0 ? pcbIUScale.IUTomm( edgeBox.GetTop() ) : 0.0;
                const double maxXmm = edgeBox.GetWidth() > 0 ? pcbIUScale.IUTomm( edgeBox.GetRight() ) : 60.0;
                const double maxYmm = edgeBox.GetHeight() > 0 ? pcbIUScale.IUTomm( edgeBox.GetBottom() ) : 30.0;

                lixteen::pcb::RigidFlexConfig rfCfg;
                const std::filesystem::path   rfBoardPath( brd->GetFileName().ToStdWstring() );
                const bool                    rfLoaded = !rfBoardPath.empty() && lixteen::pcb::LoadRigidFlexConfig( rfBoardPath, rfCfg );
                nlohmann::json                rfJson   = nlohmann::json::parse( lixteen::pcb::SerializeRigidFlexConfigJson( rfCfg ), nullptr, false );
                nlohmann::json                rfDrcArr = nlohmann::json::array();
                if( rfLoaded && rfCfg.enabled )
                {
                    std::vector<lixteen::pcb::FlexBoardObstacleMm> obs;
                    for( const FOOTPRINT* fp : brd->Footprints() )
                    {
                        if( !fp ) continue;
                        const BOX2I fb = fp->GetBoundingBox();
                        obs.push_back( { toUtf8( fp->GetReference() ),
                                         pcbIUScale.IUTomm( fb.GetLeft() ), pcbIUScale.IUTomm( fb.GetTop() ),
                                         pcbIUScale.IUTomm( fb.GetRight() ), pcbIUScale.IUTomm( fb.GetBottom() ) } );
                    }
                    for( const PCB_TRACK* trk : brd->Tracks() )
                    {
                        if( !trk || trk->Type() != PCB_VIA_T ) continue;
                        const BOX2I vb = trk->GetBoundingBox();
                        obs.push_back( { "Via(" + toUtf8( trk->GetNetname() ) + ")",
                                         pcbIUScale.IUTomm( vb.GetLeft() ), pcbIUScale.IUTomm( vb.GetTop() ),
                                         pcbIUScale.IUTomm( vb.GetRight() ), pcbIUScale.IUTomm( vb.GetBottom() ) } );
                    }
                    for( const auto& is : lixteen::pcb::EvaluateRigidFlexDrc( rfCfg, rfCfg.preview_fold_ratio,
                                                                              minXmm, minYmm, maxXmm, maxYmm, obs ) )
                    {
                        rfDrcArr.push_back( { { "severity", static_cast<int>( is.severity ) },
                                              { "code", is.code },
                                              { "message_zh", is.message_zh } } );
                    }
                }

                reply["board_summary"] = {
                    { "name", toUtf8( bfn.GetFullName().IsEmpty() ? wxString::FromUTF8( "未命名 PCB" ) : bfn.GetFullName() ) },
                    { "board_path", toUtf8( brd->GetFileName() ) },
                    { "copper_layers", brd->GetCopperLayerCount() },
                    { "thickness_mm", pcbIUScale.IUTomm( brd->GetDesignSettings().GetBoardThickness() ) },
                    { "width_mm", bwMm },
                    { "height_mm", bhMm },
                    { "bbox_min_x_mm", minXmm },
                    { "bbox_min_y_mm", minYmm },
                    { "bbox_max_x_mm", maxXmm },
                    { "bbox_max_y_mm", maxYmm },
                    { "area_cm2", areaCm2 },
                    { "fp_count", static_cast<int>( brd->Footprints().size() ) },
                    { "fp_top_count", fpTop },
                    { "fp_bot_count", fpBot },
                    { "fp_smd_count", fpSmd },
                    { "fp_tht_count", fpTht },
                    { "via_count", viaCount },
                    { "track_count", trackCount },
                    { "zone_count", zoneCount },
                    { "net_count", netCount },
                    { "unrouted_airwires", unroutedAirwires },
                    { "unrouted_nets", unroutedNets },
                    { "active_layer", toUtf8( brd->GetLayerName( actLyr ) ) },
                    { "active_layer_color", activeColorHex },
                    { "mask_finish", maskFinish },
                    { "stackup_layers", std::move( stackupArr ) },
                    { "rigid_flex", std::move( rfJson ) },
                    { "rigid_flex_drc", std::move( rfDrcArr ) },
                };

                s_summaryCache.boardPtr     = brd;
                s_summaryCache.boardPath    = curBoardPath;
                s_summaryCache.activeLayer  = static_cast<int>( actLyr );
                s_summaryCache.copperLayers = curCopperLayers;
                s_summaryCache.thicknessIU  = curThicknessIU;
                s_summaryCache.fpCount      = curFpCount;
                s_summaryCache.trkCount     = curTrkCount;
                s_summaryCache.zoneCount    = curZoneCount;
                s_summaryCache.netCount     = curNetCount;
                s_summaryCache.modified     = curModified;
                s_summaryCache.revision     = g_lixteenBoardSummaryRevision;
                s_summaryCache.builtAt      = nowTp;
                s_summaryCache.summary      = reply["board_summary"];
                s_summaryCache.hasBoardBox  = LixteenGetBoardContentBoxMm(
                        s_summaryCache.bMinX, s_summaryCache.bMinY,
                        s_summaryCache.bMaxX, s_summaryCache.bMaxY );
                s_summaryCache.valid        = true;
                }

                // Always emit live PCB Page & Title Block state (1:1 parity with Schematic)
                {
                    const PAGE_INFO&   pi        = brd->GetPageSettings();
                    const TITLE_BLOCK& tb        = brd->GetTitleBlock();
                    const bool         showFrame = brd->IsElementVisible( LAYER_DRAWINGSHEET );
                    const auto         tbDefs    = lixteen::sch::GetActiveTitleBlockDefaults();
                    const auto         tbMetrics = lixteen::sch::ComputeTitleBlockLayoutMetrics(
                            pi.GetWidthMM(), pi.GetHeightMM(), tbDefs.config );

                    const bool   hasBoard = s_summaryCache.hasBoardBox;
                    const double bMinX    = s_summaryCache.bMinX;
                    const double bMinY    = s_summaryCache.bMinY;
                    const double bMaxX    = s_summaryCache.bMaxX;
                    const double bMaxY    = s_summaryCache.bMaxY;
                    const auto colInfo  = lixteen::sch::EvaluateBoardFrameCollision(
                            pi.GetWidthMM(), pi.GetHeightMM(), tbDefs.config, hasBoard,
                            bMinX, bMinY, bMaxX, bMaxY, showFrame );

                    static const std::string s_osUser  = lixteen::sch::DetectSystemUserName();
                    static const std::string s_gitUser = lixteen::sch::DetectGitUserName();

                    lixteen::sch::TitleBlockFields rawTb;
                    rawTb.sheetTitle  = toUtf8( tb.GetTitle() );
                    rawTb.company     = toUtf8( tb.GetCompany() );
                    rawTb.revision    = toUtf8( tb.GetRevision() );
                    rawTb.date        = toUtf8( tb.GetDate() );
                    rawTb.author      = toUtf8( tb.GetComment( 0 ) );
                    rawTb.projectName = toUtf8( tb.GetComment( 1 ) );
                    rawTb.reviewer    = toUtf8( tb.GetComment( 2 ) );
                    rawTb.notes       = toUtf8( tb.GetComment( 3 ) );

                    lixteen::sch::TitleBlockAutoContext tbCtx;
                    tbCtx.projectName        = toUtf8( Prj().GetProjectName() );
                    tbCtx.sheetName          = toUtf8( GetScreenDesc() );
                    tbCtx.fileNameStem       = toUtf8( wxFileName( brd->GetFileName() ).GetName() );
                    tbCtx.osUserName         = s_osUser;
                    tbCtx.gitUserName        = s_gitUser;
                    tbCtx.rememberedCompany  = tbDefs.company;
                    tbCtx.rememberedAuthor   = tbDefs.author;
                    tbCtx.rememberedReviewer = tbDefs.reviewer;
                    tbCtx.rememberedNotes    = tbDefs.notes;
                    tbCtx.defaultDateMode    = tbDefs.defaultDateMode;

                    const auto  resTb       = lixteen::sch::ResolveTitleBlockFields( rawTb, tbCtx );
                    std::string dateDisplay = resTb.effective.date;
                    if( resTb.effective.dateMode == lixteen::sch::TitleBlockDateMode::AutoDate )
                        dateDisplay = lixteen::sch::FormatCurrentLocalDateIso();
                    else if( resTb.effective.dateMode == lixteen::sch::TitleBlockDateMode::AutoDateTime )
                        dateDisplay = lixteen::sch::FormatCurrentLocalDateTime();

                    reply["page"] = {
                        { "type", toUtf8( pi.GetTypeAsString() ) },
                        { "is_custom", pi.IsCustom() },
                        { "portrait", pi.IsPortrait() },
                        { "width_mm", pi.GetWidthMM() },
                        { "height_mm", pi.GetHeightMM() },
                        { "show_frame", showFrame },
                        { "has_board", hasBoard },
                        { "content_w_mm", hasBoard ? std::max( 0.0, bMaxX - bMinX ) : 0.0 },
                        { "content_h_mm", hasBoard ? std::max( 0.0, bMaxY - bMinY ) : 0.0 },
                        { "hits_title_block", colInfo.hitsTitleBlock },
                        { "outside_frame", colInfo.outsideFrame },
                        { "page_warn", showFrame && ( colInfo.hitsTitleBlock || colInfo.outsideFrame ) },
                        { "page_number", "1" },
                        { "page_count", 1 },
                        { "title", resTb.effective.sheetTitle },
                        { "title_auto", resTb.sheetTitleAuto },
                        { "project_name", resTb.effective.projectName },
                        { "project_name_auto", resTb.projectNameAuto },
                        { "company", resTb.effective.company },
                        { "company_auto", resTb.companyAuto },
                        { "rev", resTb.effective.revision },
                        { "rev_auto", resTb.revisionAuto },
                        { "author", resTb.effective.author },
                        { "author_auto", resTb.authorAuto },
                        { "reviewer", resTb.effective.reviewer },
                        { "reviewer_auto", resTb.reviewerAuto },
                        { "date", dateDisplay },
                        { "date_mode", lixteen::sch::TitleBlockDateModeToString( resTb.effective.dateMode ) },
                        { "date_auto", resTb.dateAuto },
                        { "notes", resTb.effective.notes },
                        { "notes_auto", resTb.notesAuto },
                        { "tb_style", lixteen::sch::TitleBlockStyleToString( tbDefs.config.style ) },
                        { "tb_lang", lixteen::sch::TitleBlockLangToString( tbDefs.config.lang ) },
                        { "tb_zones", tbDefs.config.showZones },
                        { "tb_auto_scale", tbDefs.config.autoScale },
                        { "tb_user_scale", tbDefs.config.userScale },
                        { "tb_width_mm", tbMetrics.tbWidthMm },
                        { "tb_height_mm", tbMetrics.tbHeightMm },
                        { "has_custom_wks", !Prj().GetProjectFile().m_BoardDrawingSheetFile.IsEmpty() },
                    };
                }
            }

            PCB_TEXT* selectedSingleText = nullptr;

            if( !routingActive && !measureActive && !textActive )
            {
                if( PCB_SELECTION_TOOL* selTool =
                            m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr )
                {
                    const PCB_SELECTION& sel = selTool->GetSelection();
                    reply["selection_count"] = static_cast<int>( sel.Size() );

                    if( sel.Size() >= 2 )
                    {
                        int nFp = 0, nTrk = 0, nVia = 0, nPad = 0, nZone = 0, nTxt = 0, nShp = 0, nOth = 0;
                        for( EDA_ITEM* item : sel )
                        {
                            if( !item ) continue;
                            switch( item->Type() )
                            {
                            case PCB_FOOTPRINT_T: ++nFp;   break;
                            case PCB_TRACE_T:
                            case PCB_ARC_T:       ++nTrk;  break;
                            case PCB_VIA_T:       ++nVia;  break;
                            case PCB_PAD_T:       ++nPad;  break;
                            case PCB_ZONE_T:      ++nZone; break;
                            case PCB_TEXT_T:
                            case PCB_FIELD_T:
                            case PCB_TEXTBOX_T:   ++nTxt;  break;
                            case PCB_SHAPE_T:     ++nShp;  break;
                            default:              ++nOth;  break;
                            }
                        }
                        reply["selection_summary"] = {
                            { "footprints", nFp },
                            { "tracks", nTrk },
                            { "vias", nVia },
                            { "pads", nPad },
                            { "zones", nZone },
                            { "texts", nTxt },
                            { "shapes", nShp },
                            { "other", nOth },
                        };
                    }

                    if( sel.Size() == 1 && sel.Front() && sel.Front()->Type() == PCB_TEXT_T )
                        selectedSingleText = static_cast<PCB_TEXT*>( sel.Front() );

                    if( sel.Size() == 1 && sel.Front() && sel.Front()->Type() == PCB_ZONE_T && GetBoard() )
                    {
                        ZONE* z = static_cast<ZONE*>( sel.Front() );
                        reply["is_single_zone"] = true;
                        reply["uuid"]           = toUtf8( z->m_Uuid.AsString() );

                        const LSET zLayers = z->GetLayerSet();
                        nlohmann::json zCuLayers = nlohmann::json::array();
                        for( PCB_LAYER_ID lid : GetBoard()->GetEnabledLayers().CuStack() )
                        {
                            std::string disp = toUtf8( GetBoard()->GetLayerName( lid ) );
                            if( disp.empty() ) disp = toUtf8( GetBoard()->GetStandardLayerName( lid ) );
                            if( disp == "F.Cu" ) disp = "Top";
                            else if( disp == "B.Cu" ) disp = "Bottom";
                            else if( disp.size() > 5 && disp.compare( 0, 2, "In" ) == 0
                                     && disp.compare( disp.size() - 3, 3, ".Cu" ) == 0 )
                                disp = disp.substr( 0, disp.size() - 3 );
                            zCuLayers.push_back( {
                                { "id", static_cast<int>( lid ) },
                                { "name", std::move( disp ) },
                                { "checked", zLayers.test( lid ) },
                            } );
                        }

                        std::vector<std::pair<int, std::string>> pNets, oNets;
                        for( const auto& kv : GetBoard()->GetNetInfo().NetsByNetcode() )
                        {
                            NETINFO_ITEM* ni = kv.second;
                            if( !ni || ni->GetNetCode() <= 0 ) continue;
                            std::string nn = toUtf8( ni->GetShortNetname() );
                            if( nn.empty() ) continue;
                            std::string up = nn;
                            std::transform( up.begin(), up.end(), up.begin(),
                                            []( unsigned char c ) { return static_cast<char>( std::toupper( c ) ); } );
                            if( up == "GND" || up.find( "GND" ) != std::string::npos || up.find( "VCC" ) != std::string::npos
                                || up.find( "VDD" ) != std::string::npos || up.find( "3V3" ) != std::string::npos
                                || up.find( "5V" ) != std::string::npos || up.find( "12V" ) != std::string::npos
                                || up.find( "VBUS" ) != std::string::npos || up.find( "VBAT" ) != std::string::npos )
                                pNets.emplace_back( ni->GetNetCode(), std::move( nn ) );
                            else
                                oNets.emplace_back( ni->GetNetCode(), std::move( nn ) );
                        }
                        auto ncmp = []( const auto& a, const auto& b ) {
                            if( a.second == "GND" ) return true;
                            if( b.second == "GND" ) return false;
                            return a.second < b.second;
                        };
                        std::sort( pNets.begin(), pNets.end(), ncmp );
                        std::sort( oNets.begin(), oNets.end(), ncmp );
                        nlohmann::json zNets = nlohmann::json::array();
                        for( const auto& p : pNets )
                        {
                            zNets.push_back( { { "code", p.first }, { "name", p.second } } );
                            if( zNets.size() >= 80 ) break;
                        }
                        for( const auto& p : oNets )
                        {
                            if( zNets.size() >= 80 ) break;
                            zNets.push_back( { { "code", p.first }, { "name", p.second } } );
                        }

                        int padConnIdx = 1;
                        switch( z->GetPadConnection() )
                        {
                        case ZONE_CONNECTION::FULL:        padConnIdx = 0; break;
                        case ZONE_CONNECTION::THERMAL:     padConnIdx = 1; break;
                        case ZONE_CONNECTION::THT_THERMAL: padConnIdx = 2; break;
                        case ZONE_CONNECTION::NONE:        padConnIdx = 3; break;
                        default:                           padConnIdx = 1; break;
                        }

                        int smoothIdx = 0;
                        if( z->GetCornerSmoothingType() == ZONE_SETTINGS::SMOOTHING_CHAMFER )      smoothIdx = 1;
                        else if( z->GetCornerSmoothingType() == ZONE_SETTINGS::SMOOTHING_FILLET ) smoothIdx = 2;

                        const int clrIU = z->GetLocalClearance().value_or( pcbIUScale.mmToIU( 0.25 ) );
                        reply["zone"] = {
                            { "is_rule_area", z->GetIsRuleArea() },
                            { "net_code", z->GetNetCode() },
                            { "net_name", z->GetNet() ? toUtf8( z->GetNet()->GetShortNetname() ) : std::string() },
                            { "priority", static_cast<int>( z->GetAssignedPriority() ) },
                            { "pad_connection", padConnIdx },
                            { "clearance_mm", pcbIUScale.IUTomm( clrIU ) },
                            { "corner_smoothing", smoothIdx },
                            { "corner_radius_mm", pcbIUScale.IUTomm( static_cast<int>( z->GetCornerRadius() ) ) },
                            { "frozen", LixteenIsZoneFillFrozen( z ) },
                            { "copper_layers", std::move( zCuLayers ) },
                            { "board_nets", std::move( zNets ) },
                        };
                    }

                    // Check if single PCB Dimension item is selected
                    PCB_DIMENSION_BASE* singleDim = nullptr;
                    if( sel.Size() == 1 )
                    {
                        if( EDA_ITEM* first = sel.Front() )
                        {
                            const KICAD_T t = first->Type();
                            if( t == PCB_DIM_ALIGNED_T || t == PCB_DIM_ORTHOGONAL_T ||
                                t == PCB_DIM_RADIAL_T || t == PCB_DIM_LEADER_T ||
                                t == PCB_DIM_CENTER_T || t == PCB_DIMENSION_T )
                            {
                                singleDim = static_cast<PCB_DIMENSION_BASE*>( first );
                            }
                        }
                    }

                    if( singleDim )
                    {
                        reply["is_single_dimension"] = true;
                        reply["uuid"] = toUtf8( singleDim->m_Uuid.AsString() );

                        std::string dimKind = "线性尺寸";
                        switch( singleDim->Type() )
                        {
                        case PCB_DIM_ALIGNED_T:    dimKind = "对齐线性尺寸"; break;
                        case PCB_DIM_ORTHOGONAL_T: dimKind = "正交线性尺寸"; break;
                        case PCB_DIM_RADIAL_T:     dimKind = "径向半径尺寸"; break;
                        case PCB_DIM_LEADER_T:     dimKind = "引线文字标注"; break;
                        case PCB_DIM_CENTER_T:     dimKind = "圆心十字标注"; break;
                        default: break;
                        }

                        std::string unitsModeStr = "auto";
                        switch( singleDim->GetUnitsMode() )
                        {
                        case DIM_UNITS_MODE::MM:        unitsModeStr = "mm";   break;
                        case DIM_UNITS_MODE::MILS:      unitsModeStr = "mil";  break;
                        case DIM_UNITS_MODE::INCH:      unitsModeStr = "inch"; break;
                        case DIM_UNITS_MODE::AUTOMATIC: unitsModeStr = "auto"; break;
                        }

                        std::string unitsFmtStr = "bare";
                        switch( singleDim->GetUnitsFormat() )
                        {
                        case DIM_UNITS_FORMAT::NO_SUFFIX:    unitsFmtStr = "none";  break;
                        case DIM_UNITS_FORMAT::BARE_SUFFIX:  unitsFmtStr = "bare";  break;
                        case DIM_UNITS_FORMAT::PAREN_SUFFIX: unitsFmtStr = "paren"; break;
                        }

                        int precInt = 2;
                        switch( singleDim->GetPrecision() )
                        {
                        case DIM_PRECISION::X:       precInt = 0; break;
                        case DIM_PRECISION::X_X:     precInt = 1; break;
                        case DIM_PRECISION::X_XX:    precInt = 2; break;
                        case DIM_PRECISION::X_XXX:   precInt = 3; break;
                        case DIM_PRECISION::X_XXXX:  precInt = 4; break;
                        case DIM_PRECISION::X_XXXXX: precInt = 5; break;
                        case DIM_PRECISION::V_VV:    precInt = 2; break;
                        case DIM_PRECISION::V_VVV:   precInt = 3; break;
                        case DIM_PRECISION::V_VVVV:  precInt = 4; break;
                        case DIM_PRECISION::V_VVVVV: precInt = 5; break;
                        }

                        std::string textPosStr = "outside";
                        switch( singleDim->GetTextPositionMode() )
                        {
                        case DIM_TEXT_POSITION::OUTSIDE: textPosStr = "outside"; break;
                        case DIM_TEXT_POSITION::INLINE:  textPosStr = "inline";  break;
                        case DIM_TEXT_POSITION::MANUAL:  textPosStr = "manual";  break;
                        }

                        const wxString layerCanonical = GetBoard() ? GetBoard()->GetStandardLayerName( singleDim->GetLayer() )
                                                                   : wxString( wxS( "User.Drawings" ) );

                        reply["dim"] = {
                            { "kind", dimKind },
                            { "text", toUtf8( singleDim->GetShownText( false ) ) },
                            { "measured_mm", pcbIUScale.IUTomm( singleDim->GetMeasuredValue() ) },
                            { "layer", toUtf8( layerCanonical ) },
                            { "units_mode", unitsModeStr },
                            { "units_format", unitsFmtStr },
                            { "show_units", singleDim->GetUnitsFormat() != DIM_UNITS_FORMAT::NO_SUFFIX },
                            { "precision", precInt },
                            { "suppress_zeroes", singleDim->GetSuppressZeroes() },
                            { "line_thickness_mm", pcbIUScale.IUTomm( singleDim->GetLineThickness() ) },
                            { "arrow_length_mm", pcbIUScale.IUTomm( singleDim->GetArrowLength() ) },
                            { "text_height_mm", pcbIUScale.IUTomm( singleDim->GetTextHeight() ) },
                            { "text_thickness_mm", pcbIUScale.IUTomm( singleDim->GetTextThickness() ) },
                            { "prefix", toUtf8( singleDim->GetPrefix() ) },
                            { "suffix", toUtf8( singleDim->GetSuffix() ) },
                            { "override_enabled", singleDim->GetOverrideTextEnabled() },
                            { "override_text", toUtf8( singleDim->GetOverrideText() ) },
                            { "keep_aligned", singleDim->GetKeepTextAligned() },
                            { "text_position", textPosStr },
                            { "locked", singleDim->IsLocked() },
                        };
                    }

                    FOOTPRINT* singleFp = nullptr;
                    for( EDA_ITEM* item : sel )
                    {
                        FOOTPRINT* cand = nullptr;
                        if( item && item->Type() == PCB_FOOTPRINT_T )
                            cand = static_cast<FOOTPRINT*>( item );
                        else if( item && item->GetParent() && item->GetParent()->Type() == PCB_FOOTPRINT_T )
                            cand = static_cast<FOOTPRINT*>( item->GetParent() );

                        if( !cand )
                        {
                            singleFp = nullptr;
                            break;
                        }
                        if( !singleFp )
                            singleFp = cand;
                        else if( singleFp != cand )
                        {
                            singleFp = nullptr;
                            break;
                        }
                    }

                    if( singleFp )
                    {
                        reply["is_single_component"] = true;
                        reply["uuid"]                = toUtf8( singleFp->m_Uuid.AsString() );
                        reply["ref"]                 = toUtf8( singleFp->GetReference() );
                        reply["ref_visible"]         = singleFp->Reference().IsVisible();
                        reply["value"]               = toUtf8( singleFp->GetValue() );
                        reply["value_visible"]       = singleFp->Value().IsVisible();

                        const std::string fpFull = toUtf8( singleFp->GetFPID().Format() );
                        reply["footprint"]       = fpFull;
                        reply["footprint_lib"]   = toUtf8( singleFp->GetFPID().GetLibNickname() );
                        reply["footprint_name"]  = toUtf8( singleFp->GetFPID().GetLibItemName() );

                        std::string descStr = toUtf8( singleFp->GetLibDescription() );
                        if( const PCB_FIELD* df = singleFp->GetField( FIELD_T::DESCRIPTION ) )
                        {
                            const std::string fd = toUtf8( df->GetText() );
                            if( !fd.empty() ) descStr = fd;
                        }
                        reply["description"] = descStr;

                        const VECTOR2I pos = singleFp->GetPosition();
                        reply["x_mm"]         = pcbIUScale.IUTomm( pos.x );
                        reply["y_mm"]         = pcbIUScale.IUTomm( pos.y );
                        reply["rotation_deg"] = singleFp->GetOrientation().AsDegrees();
                        reply["layer"]        = ( singleFp->GetLayer() == B_Cu ) ? "B.Cu" : "F.Cu";
                        reply["locked"]       = singleFp->IsLocked();
                        reply["pad_count"]    = static_cast<int>( singleFp->Pads().size() );
                        const double areaMm2  = singleFp->GetArea() / ( static_cast<double>( pcbIUScale.mmToIU( 1.0 ) ) *
                                                                        static_cast<double>( pcbIUScale.mmToIU( 1.0 ) ) );
                        reply["area_mm2"]     = areaMm2;
                        reply["model_3d_count"] = static_cast<int>( singleFp->Models().size() );

                        const int attrs = singleFp->GetAttributes();
                        int physSmdCnt = 0;
                        int physPthCnt = 0;
                        nlohmann::json padNetsObj = nlohmann::json::object();
                        for( const PAD* p : singleFp->Pads() )
                        {
                            if( !p )
                                continue;
                            const PAD_ATTRIB pa = p->GetAttribute();
                            if( pa == PAD_ATTRIB::SMD )
                                ++physSmdCnt;
                            else if( pa == PAD_ATTRIB::PTH || ( pa == PAD_ATTRIB::CONN && p->HasHole() ) )
                                ++physPthCnt;

                            const std::string pnum = toUtf8( p->GetNumber() );
                            const std::string pnet = toUtf8( p->GetNetname() );
                            if( !pnum.empty() && !pnet.empty() && !padNetsObj.contains( pnum ) )
                                padNetsObj[pnum] = pnet;
                        }
                        const std::string fpValStr = toUtf8( singleFp->GetValue() );
                        const bool fpValNc = lixteen::pcb::IsComponentValueMarkedNc( fpValStr );
                        const bool fpEffDnp = singleFp->IsDNP() || fpValNc;
                        reply["mount_type"] = lixteen::pcb::DerivePhysicalMountType(
                                physSmdCnt, physPthCnt,
                                ( attrs & FP_BOARD_ONLY ) != 0,
                                ( attrs & FP_SMD ) != 0,
                                ( attrs & FP_THROUGH_HOLE ) != 0 );
                        reply["dnp"]              = fpEffDnp;
                        reply["dnp_from_nc"]      = fpValNc;
                        reply["exclude_from_bom"] = singleFp->IsExcludedFromBOM() || fpEffDnp;
                        reply["exclude_from_pos"] = singleFp->IsExcludedFromPosFiles() || fpEffDnp;
                        reply["pad_nets"]         = std::move( padNetsObj );
                        reply["sheet_path"]       = toUtf8( singleFp->GetSheetfile() );
                        if( const PCB_FIELD* origFld = singleFp->GetField(
                                    wxString::FromUTF8( lixteen::pcb::kLixteenOrigValueField ) ) )
                            reply["orig_value"] = toUtf8( origFld->GetText() );
                        else
                            reply["orig_value"] = "";

                        if( const PCB_FIELD* pidFld = singleFp->GetField( wxS( "PartID" ) ) )
                            reply["part_id"] = toUtf8( pidFld->GetText() );
                        else
                            reply["part_id"] = "";

                        nlohmann::json fieldsArr = nlohmann::json::array();
                        for( const PCB_FIELD* fld : singleFp->GetFields() )
                        {
                            if( !fld )
                                continue;
                            const FIELD_T fid = fld->GetId();
                            if( fid == FIELD_T::REFERENCE || fid == FIELD_T::VALUE ||
                                fid == FIELD_T::FOOTPRINT || fid == FIELD_T::DESCRIPTION )
                                continue;
                            const std::string fname = toUtf8( fld->GetCanonicalName() );
                            if( fname.empty() || fname == lixteen::pcb::kLixteenOrigValueField )
                                continue;
                            fieldsArr.push_back( {
                                { "name", fname },
                                { "value", toUtf8( fld->GetText() ) },
                                { "visible", fld->IsVisible() },
                            } );
                        }
                        reply["fields"] = std::move( fieldsArr );

                        // Export authentic embedded board footprint geometry (pads + silk lines), cached per selected footprint state.
                        struct LiveFpGeomCache
                        {
                            const FOOTPRINT* fp       = nullptr;
                            KIID             uuid;
                            std::string      fpid;
                            size_t           padCnt   = 0;
                            size_t           gfxCnt   = 0;
                            bool             flipped  = false;
                            nlohmann::json   preview;
                        };
                        static LiveFpGeomCache s_fpGeomCache;
                        const bool curFpFlipped = ( singleFp->GetLayer() == B_Cu );
                        if( s_fpGeomCache.fp == singleFp
                            && s_fpGeomCache.uuid == singleFp->m_Uuid
                            && s_fpGeomCache.fpid == fpFull
                            && s_fpGeomCache.padCnt == singleFp->Pads().size()
                            && s_fpGeomCache.gfxCnt == singleFp->GraphicalItems().size()
                            && s_fpGeomCache.flipped == curFpFlipped
                            && s_fpGeomCache.preview.is_object() )
                        {
                            reply["live_fp_preview"] = s_fpGeomCache.preview;
                        }
                        else
                        {
                            const VECTOR2I fpOrg = singleFp->GetPosition();
                            const double fpRad = -singleFp->GetOrientation().AsRadians();
                            const double fpCos = std::cos( fpRad );
                            const double fpSin = std::sin( fpRad );
                            const bool fpFlipped = singleFp->IsFlipped();
                            auto toLocalMm = [&]( const VECTOR2I& aPt ) -> std::pair<double, double>
                            {
                                const double dx = pcbIUScale.IUTomm( aPt.x - fpOrg.x );
                                const double dy = pcbIUScale.IUTomm( aPt.y - fpOrg.y );
                                double lx = dx * fpCos - dy * fpSin;
                                double ly = dx * fpSin + dy * fpCos;
                                if( fpFlipped )
                                    ly = -ly;
                                return { lx, ly };
                            };

                            nlohmann::json padsArr = nlohmann::json::array();
                            int smdCnt = 0;
                            int thtCnt = 0;
                            const size_t padCount = singleFp->Pads().size();
                            const size_t padStep = ( padCount > 600 ) ? std::max<size_t>( 1, padCount / 600 ) : 1;
                            size_t padIdx = 0;
                            for( const PAD* pad : singleFp->Pads() )
                            {
                                if( !pad )
                                    continue;
                                const bool isTht = pad->HasHole()
                                                   || pad->GetAttribute() == PAD_ATTRIB::PTH
                                                   || pad->GetAttribute() == PAD_ATTRIB::NPTH;
                                if( isTht ) ++thtCnt; else ++smdCnt;
                                if( ( padIdx++ % padStep ) != 0 )
                                    continue;
                                const auto [lx, ly] = toLocalMm( pad->GetPosition() );
                                const double pw = pcbIUScale.IUTomm( pad->GetSizeX() );
                                const double ph = pcbIUScale.IUTomm( pad->GetSizeY() );
                                const double drill = pcbIUScale.IUTomm( std::max( pad->GetDrillSizeX(), pad->GetDrillSizeY() ) );
                                const PAD_SHAPE shp = pad->GetShape( PADSTACK::ALL_LAYERS );
                                const bool isCirc = ( shp == PAD_SHAPE::CIRCLE || shp == PAD_SHAPE::OVAL );
                                double relRot = pad->GetOrientationDegrees() - singleFp->GetOrientation().AsDegrees();
                                if( fpFlipped ) relRot = -relRot;
                                padsArr.push_back( {
                                    { "n", toUtf8( pad->GetNumber() ) },
                                    { "x", lx },
                                    { "y", ly },
                                    { "w", pw },
                                    { "h", ph },
                                    { "r", relRot },
                                    { "d", drill },
                                    { "tht", isTht },
                                    { "c", isCirc },
                                } );
                            }

                            nlohmann::json silkArr = nlohmann::json::array();
                            for( const BOARD_ITEM* gi : singleFp->GraphicalItems() )
                            {
                                if( silkArr.size() >= 280 )
                                    break;
                                if( !gi || gi->Type() != PCB_SHAPE_T )
                                    continue;
                                const PCB_LAYER_ID gl = gi->GetLayer();
                                if( gl != F_SilkS && gl != B_SilkS && gl != F_Fab && gl != B_Fab )
                                    continue;
                                const auto* shp = static_cast<const PCB_SHAPE*>( gi );
                                const SHAPE_T st = shp->GetShape();
                                if( st == SHAPE_T::SEGMENT )
                                {
                                    const auto [x1, y1] = toLocalMm( shp->GetStart() );
                                    const auto [x2, y2] = toLocalMm( shp->GetEnd() );
                                    silkArr.push_back( { x1, y1, x2, y2 } );
                                }
                                else if( st == SHAPE_T::RECTANGLE )
                                {
                                    const auto [x1, y1] = toLocalMm( shp->GetStart() );
                                    const auto [x2, y2] = toLocalMm( shp->GetEnd() );
                                    silkArr.push_back( { x1, y1, x2, y1 } );
                                    silkArr.push_back( { x2, y1, x2, y2 } );
                                    silkArr.push_back( { x2, y2, x1, y2 } );
                                    silkArr.push_back( { x1, y2, x1, y1 } );
                                }
                            }

                            const BOX2I fpBox = singleFp->GetBoundingBox( false );
                            s_fpGeomCache.fp      = singleFp;
                            s_fpGeomCache.uuid    = singleFp->m_Uuid;
                            s_fpGeomCache.fpid    = fpFull;
                            s_fpGeomCache.padCnt  = singleFp->Pads().size();
                            s_fpGeomCache.gfxCnt  = singleFp->GraphicalItems().size();
                            s_fpGeomCache.flipped = curFpFlipped;
                            s_fpGeomCache.preview = {
                                { "pads", std::move( padsArr ) },
                                { "silk", std::move( silkArr ) },
                                { "body_w_mm", pcbIUScale.IUTomm( fpBox.GetWidth() ) },
                                { "body_h_mm", pcbIUScale.IUTomm( fpBox.GetHeight() ) },
                                { "smd_count", smdCnt },
                                { "tht_count", thtCnt },
                            };
                            reply["live_fp_preview"] = s_fpGeomCache.preview;
                        }
                    }
                }
            }

            if( ( textActive && ts.draft ) || selectedSingleText )
            {
                PCB_TEXT* activeText = textActive ? ts.draft : selectedSingleText;
                reply["is_single_text"] = ( !textActive && selectedSingleText != nullptr );

                auto halignStr = []( GR_TEXT_H_ALIGN_T a ) -> std::string
                {
                    if( a == GR_TEXT_H_ALIGN_CENTER ) return "center";
                    if( a == GR_TEXT_H_ALIGN_RIGHT )  return "right";
                    return "left";
                };
                auto valignStr = []( GR_TEXT_V_ALIGN_T a ) -> std::string
                {
                    if( a == GR_TEXT_V_ALIGN_TOP )    return "top";
                    if( a == GR_TEXT_V_ALIGN_CENTER ) return "center";
                    return "bottom";
                };

                nlohmann::json availLayers = nlohmann::json::array();
                if( BOARD* brd = GetBoard() )
                {
                    COLOR_SETTINGS* theme = GetColorSettings();
                    for( PCB_LAYER_ID lid : brd->GetEnabledLayers().UIOrder() )
                    {
                        COLOR4D c = theme ? theme->GetColor( lid ) : COLOR4D( 0.5, 0.5, 0.5, 1.0 );
                        const int r = std::clamp( static_cast<int>( std::lround( c.r * 255.0 ) ), 0, 255 );
                        const int g = std::clamp( static_cast<int>( std::lround( c.g * 255.0 ) ), 0, 255 );
                        const int b = std::clamp( static_cast<int>( std::lround( c.b * 255.0 ) ), 0, 255 );
                        availLayers.push_back( {
                            { "id", static_cast<int>( lid ) },
                            { "name", toUtf8( brd->GetLayerName( lid ) ) },
                            { "canonical", toUtf8( LSET::Name( lid ) ) },
                            { "is_back", brd->IsBackLayer( lid ) },
                            { "r", r },
                            { "g", g },
                            { "b", b },
                        } );
                    }
                }

                const VECTOR2I tpos   = activeText->GetTextPos();
                const VECTOR2I tsize  = activeText->GetTextSize();
                const PCB_LAYER_ID tlid = activeText->GetLayer();
                const PCB_LAYER_ID actLyr = GetActiveLayer();

                reply["pcb_text"] = {
                    { "is_placing", textActive },
                    { "version", textActive ? ts.version : static_cast<uint64_t>( 0 ) },
                    { "uuid", toUtf8( activeText->m_Uuid.AsString() ) },
                    { "text", toUtf8( activeText->GetText() ) },
                    { "layer_id", static_cast<int>( tlid ) },
                    { "layer", GetBoard() ? toUtf8( GetBoard()->GetLayerName( tlid ) ) : toUtf8( LSET::Name( tlid ) ) },
                    { "active_layer_id", static_cast<int>( actLyr ) },
                    { "active_layer_name", GetBoard() ? toUtf8( GetBoard()->GetLayerName( actLyr ) ) : toUtf8( LSET::Name( actLyr ) ) },
                    { "available_layers", std::move( availLayers ) },
                    { "x_mm", pcbIUScale.IUTomm( tpos.x ) },
                    { "y_mm", pcbIUScale.IUTomm( tpos.y ) },
                    { "size_x_mm", pcbIUScale.IUTomm( tsize.x ) },
                    { "size_y_mm", pcbIUScale.IUTomm( tsize.y ) },
                    { "thickness_mm", pcbIUScale.IUTomm( activeText->GetTextThickness() ) },
                    { "auto_thickness", textActive ? ts.autoThickness : activeText->GetAutoThickness() },
                    { "rotation_deg", EDA_ANGLE( activeText->GetTextAngle() ).Normalize180().AsDegrees() },
                    { "bold", activeText->IsBold() },
                    { "italic", activeText->IsItalic() },
                    { "mirrored", activeText->IsMirrored() },
                    { "knockout", activeText->IsKnockout() },
                    { "keep_upright", activeText->IsKeepUpright() },
                    { "font", activeText->GetFont() ? toUtf8( activeText->GetFont()->GetName() ) : std::string( "default" ) },
                    { "default_font_name", toUtf8( KIFONT::FONT::GetPreferredDefaultFontName() ) },
                    { "halign", halignStr( activeText->GetHorizJustify() ) },
                    { "valign", valignStr( activeText->GetVertJustify() ) },
                    { "locked", activeText->IsLocked() },
                    { "visible", activeText->IsVisible() },
                };
            }

            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SET_INSPECTOR_PROP:", 0 ) == 0 )
        {
            aHandled = true;
            const nlohmann::json req   = nlohmann::json::parse( payload.substr( 27 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false }, { "error", "" } };

            if( GetBoard() && req.is_object() )
            {
                // 0. PCB Page Size, Drawing Sheet & Adaptive Title Block controls (1:1 parity with Schematic)
                if( req.value( "target", std::string() ) == "page" )
                {
                    if( req.value( "open_page_setup_dialog", false ) )
                    {
                        if( m_toolManager )
                            m_toolManager->RunAction( ACTIONS::pageSettings, true );
                        EmitLixteenPcbLinkContext( this );
                        reply["ok"] = true;
                        payload     = reply.dump();
                        break;
                    }

                    if( req.value( "focus_title_block", false ) )
                    {
                        LixteenFocusTitleBlockCorner();
                        reply["ok"] = true;
                        payload     = reply.dump();
                        break;
                    }

                    BOARD*      brd     = GetBoard();
                    bool        changed = false;
                    std::string statusMsg;

                    if( req.contains( "show_frame" ) && req["show_frame"].is_boolean() )
                    {
                        const bool vis = req["show_frame"].get<bool>();
                        brd->SetElementVisibility( LAYER_DRAWINGSHEET, vis );
                        if( APPEARANCE_CONTROLS* ap = GetAppearancePanel() )
                            ap->SetObjectVisible( LAYER_DRAWINGSHEET, vis );
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            GetCanvas()->GetView()->SetLayerVisible( LAYER_DRAWINGSHEET, vis );
                            GetCanvas()->Refresh();
                        }
                        changed   = true;
                        statusMsg = vis ? "已显示 PCB 图框与标题栏" : "已隐藏 PCB 图框与标题栏";
                    }

                    const bool hasTbStyleOp = req.contains( "tb_style" ) || req.contains( "tb_lang" )
                                              || req.contains( "tb_zones" ) || req.contains( "tb_auto_scale" )
                                              || req.contains( "tb_user_scale" );
                    if( hasTbStyleOp )
                    {
                        auto defs = lixteen::sch::GetActiveTitleBlockDefaults();
                        if( req.contains( "tb_style" ) && req["tb_style"].is_string() )
                            defs.config.style = lixteen::sch::TitleBlockStyleFromString( req["tb_style"].get<std::string>() );
                        if( req.contains( "tb_lang" ) && req["tb_lang"].is_string() )
                            defs.config.lang = lixteen::sch::TitleBlockLangFromString( req["tb_lang"].get<std::string>() );
                        if( req.contains( "tb_zones" ) && req["tb_zones"].is_boolean() )
                            defs.config.showZones = req["tb_zones"].get<bool>();
                        if( req.contains( "tb_auto_scale" ) && req["tb_auto_scale"].is_boolean() )
                            defs.config.autoScale = req["tb_auto_scale"].get<bool>();
                        if( req.contains( "tb_user_scale" ) && req["tb_user_scale"].is_number() )
                            defs.config.userScale = std::clamp( req["tb_user_scale"].get<double>(), 0.75, 1.50 );
                        lixteen::sch::SetActiveTitleBlockDefaults( defs, true );
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            GetCanvas()->GetView()->MarkDirty();
                            GetCanvas()->GetView()->UpdateAllItems( KIGFX::REPAINT );
                            GetCanvas()->Refresh();
                        }
                        changed = true;
                    }

                    if( req.value( "reset_auto_fields", false ) )
                    {
                        TITLE_BLOCK tb = brd->GetTitleBlock();
                        tb.SetTitle( wxEmptyString );
                        tb.SetRevision( wxEmptyString );
                        tb.SetDate( wxEmptyString );
                        tb.SetComment( 0, wxEmptyString );
                        tb.SetComment( 1, wxEmptyString );
                        brd->SetTitleBlock( tb );
                        OnModify();
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            GetCanvas()->GetView()->MarkDirty();
                            GetCanvas()->Refresh();
                        }
                        changed   = true;
                        statusMsg = "已恢复自动生成 PCB 标题栏信息";
                    }

                    if( req.value( "sync_from_sch", false ) )
                    {
                        lixteen::sch::TitleBlockFields schF;
                        if( LixteenQuerySchematicSharedTitleBlock( schF ) )
                        {
                            TITLE_BLOCK tb   = brd->GetTitleBlock();
                            auto        defs = lixteen::sch::GetActiveTitleBlockDefaults();
                            if( !schF.projectName.empty() )
                                tb.SetComment( 1, wxString::FromUTF8( schF.projectName ) );
                            if( !schF.company.empty() )
                            {
                                tb.SetCompany( wxString::FromUTF8( schF.company ) );
                                defs.company = schF.company;
                            }
                            if( !schF.revision.empty() )
                                tb.SetRevision( wxString::FromUTF8( schF.revision ) );
                            if( !schF.author.empty() )
                            {
                                tb.SetComment( 0, wxString::FromUTF8( schF.author ) );
                                defs.author = schF.author;
                            }
                            if( !schF.reviewer.empty() )
                            {
                                tb.SetComment( 2, wxString::FromUTF8( schF.reviewer ) );
                                defs.reviewer = schF.reviewer;
                            }
                            if( !schF.notes.empty() )
                            {
                                tb.SetComment( 3, wxString::FromUTF8( schF.notes ) );
                                defs.notes = schF.notes;
                            }
                            lixteen::sch::SetActiveTitleBlockDefaults( defs, true );
                            brd->SetTitleBlock( tb );
                            OnModify();
                            if( GetCanvas() && GetCanvas()->GetView() )
                            {
                                GetCanvas()->GetView()->MarkDirty();
                                GetCanvas()->Refresh();
                            }
                            changed   = true;
                            statusMsg = "已从当前工程原理图同步标题栏共享信息";
                        }
                        else
                        {
                            reply["ok"]    = false;
                            reply["error"] = "未找到同工程原理图文件或标题栏信息";
                            payload        = reply.dump();
                            break;
                        }
                    }

                    const bool hasTbFieldOp = req.contains( "title" ) || req.contains( "project_name" )
                                              || req.contains( "company" ) || req.contains( "rev" )
                                              || req.contains( "author" ) || req.contains( "reviewer" )
                                              || req.contains( "date" ) || req.contains( "date_mode" )
                                              || req.contains( "notes" );
                    if( hasTbFieldOp )
                    {
                        TITLE_BLOCK tb        = brd->GetTitleBlock();
                        auto        defs      = lixteen::sch::GetActiveTitleBlockDefaults();
                        bool        defsDirty = false;

                        if( req.contains( "title" ) && req["title"].is_string() )
                            tb.SetTitle( wxString::FromUTF8( req["title"].get<std::string>() ) );
                        if( req.contains( "project_name" ) && req["project_name"].is_string() )
                            tb.SetComment( 1, wxString::FromUTF8( req["project_name"].get<std::string>() ) );
                        if( req.contains( "rev" ) && req["rev"].is_string() )
                            tb.SetRevision( wxString::FromUTF8( req["rev"].get<std::string>() ) );
                        if( req.contains( "company" ) && req["company"].is_string() )
                        {
                            const std::string v = req["company"].get<std::string>();
                            tb.SetCompany( wxString::FromUTF8( v ) );
                            defs.company = v;
                            defsDirty    = true;
                        }
                        if( req.contains( "author" ) && req["author"].is_string() )
                        {
                            const std::string v = req["author"].get<std::string>();
                            tb.SetComment( 0, wxString::FromUTF8( v ) );
                            defs.author = v;
                            defsDirty   = true;
                        }
                        if( req.contains( "reviewer" ) && req["reviewer"].is_string() )
                        {
                            const std::string v = req["reviewer"].get<std::string>();
                            tb.SetComment( 2, wxString::FromUTF8( v ) );
                            defs.reviewer = v;
                            defsDirty     = true;
                        }
                        if( req.contains( "notes" ) && req["notes"].is_string() )
                        {
                            const std::string v = req["notes"].get<std::string>();
                            tb.SetComment( 3, wxString::FromUTF8( v ) );
                            defs.notes = v;
                            defsDirty  = true;
                        }
                        if( req.contains( "date_mode" ) && req["date_mode"].is_string() )
                        {
                            const auto mode = lixteen::sch::TitleBlockDateModeFromString( req["date_mode"].get<std::string>() );
                            const std::string fixedVal = req.value( "date", lixteen::sch::FormatCurrentLocalDateTime() );
                            tb.SetDate( wxString::FromUTF8( lixteen::sch::DateStringForMode( mode, fixedVal ) ) );
                            if( mode != lixteen::sch::TitleBlockDateMode::Fixed )
                            {
                                defs.defaultDateMode = mode;
                                defsDirty            = true;
                            }
                        }
                        else if( req.contains( "date" ) && req["date"].is_string() )
                        {
                            tb.SetDate( wxString::FromUTF8( req["date"].get<std::string>() ) );
                        }

                        if( defsDirty )
                            lixteen::sch::SetActiveTitleBlockDefaults( defs, true );

                        brd->SetTitleBlock( tb );
                        OnModify();
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            GetCanvas()->GetView()->MarkDirty();
                            GetCanvas()->Refresh();
                        }
                        changed = true;
                    }

                    const std::string autoFit = req.value( "auto_fit", std::string() );
                    const bool hasPageSizeOp = !autoFit.empty() || req.contains( "size_code" )
                                               || req.contains( "portrait" )
                                               || req.contains( "width_mm" )
                                               || req.contains( "height_mm" );
                    if( hasPageSizeOp )
                    {
                        const PAGE_INFO&  cur      = brd->GetPageSettings();
                        const std::string sizeCode = req.value( "size_code", std::string() );
                        const bool        portrait = req.value( "portrait", cur.IsPortrait() );
                        const double      wMm      = req.value( "width_mm", cur.GetWidthMM() );
                        const double      hMm      = req.value( "height_mm", cur.GetHeightMM() );
                        const bool        keepCrd  = req.value( "keep_coords", true );

                        const bool ok = LixteenApplyQuickPageSize( sizeCode, portrait, wMm, hMm,
                                                                   autoFit, keepCrd, &statusMsg );
                        reply["ok"]      = ok;
                        reply["message"] = statusMsg;
                        if( !ok )
                            reply["error"] = statusMsg;
                        EmitLixteenPcbLinkContext( this );
                        payload = reply.dump();
                        break;
                    }

                    if( changed )
                    {
                        EmitLixteenPcbLinkContext( this );
                        reply["ok"]      = true;
                        reply["message"] = statusMsg;
                    }
                    payload = reply.dump();
                    break;
                }

                // 1. Live Measurement Tool controls (Allegro snap filters / Mode / Select / Delete / Inline Edit / Clear / Exit)
                if( req.contains( "measure_clear" ) && req["measure_clear"].is_boolean() && req["measure_clear"].get<bool>() )
                {
                    LixteenCloseMeasureInlineEditor();
                    LixteenRequestClearMeasurements();
                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        GetCanvas()->GetView()->UpdateAllItems( KIGFX::GEOMETRY );
                        GetCanvas()->Refresh();
                    }
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_delete_id" ) && req["measure_delete_id"].is_number_unsigned() )
                {
                    LixteenCloseMeasureInlineEditor();
                    LixteenDeleteMeasurement( req["measure_delete_id"].get<uint64_t>() );
                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_select_id" ) && req["measure_select_id"].is_number_unsigned() )
                {
                    LixteenSelectMeasurement( req["measure_select_id"].get<uint64_t>() );
                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_display_mode" ) && req["measure_display_mode"].is_string() )
                {
                    const auto mode = LixteenMeasureModeFromString( req["measure_display_mode"].get<std::string>() );
                    LixteenSetMeasurementDisplayMode( mode, LixteenGetMeasureRuntime().selectedId );
                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_inline_edit" ) && req["measure_inline_edit"].is_object() )
                {
                    const auto& ie   = req["measure_inline_edit"];
                    uint64_t    id   = ie.value( "id", static_cast<uint64_t>( 0 ) );
                    std::string axis = ie.value( "axis", std::string( "x" ) );
                    if( id == 0 )
                        id = LixteenGetMeasureRuntime().selectedId;
                    if( id == 0 && !LixteenGetMeasureRuntime().history.empty() )
                        id = LixteenGetMeasureRuntime().history.back().id;
                    if( id != 0 )
                        LixteenOpenMeasureInlineEditor( this, id, axis );
                    reply["ok"] = ( id != 0 );
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_exit" ) && req["measure_exit"].is_boolean() && req["measure_exit"].get<bool>() )
                {
                    LixteenCloseMeasureInlineEditor();
                    if( LixteenGetMeasureRuntime().active )
                    {
                        if( m_toolManager )
                            m_toolManager->CancelTool();
                    }
                    else
                    {
                        LixteenSelectMeasurement( 0 );
                        if( GetCanvas() )
                            GetCanvas()->Refresh();
                    }
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_snap" ) && req["measure_snap"].is_object() )
                {
                    const auto& ms = req["measure_snap"];
                    auto& opt = LixteenGetMeasureRuntime().snap;
                    if( ms.contains( "pad_center" ) && ms["pad_center"].is_boolean() )
                        opt.padCenter = ms["pad_center"].get<bool>();
                    if( ms.contains( "via_center" ) && ms["via_center"].is_boolean() )
                        opt.viaCenter = ms["via_center"].get<bool>();
                    if( ms.contains( "fp_center" ) && ms["fp_center"].is_boolean() )
                        opt.fpCenter = ms["fp_center"].get<bool>();
                    if( ms.contains( "vertex" ) && ms["vertex"].is_boolean() )
                        opt.vertex = ms["vertex"].get<bool>();
                    if( ms.contains( "midpoint" ) && ms["midpoint"].is_boolean() )
                        opt.midpoint = ms["midpoint"].get<bool>();
                    if( ms.contains( "arc_center" ) && ms["arc_center"].is_boolean() )
                        opt.arcCenter = ms["arc_center"].get<bool>();
                    if( ms.contains( "grid" ) && ms["grid"].is_boolean() )
                        opt.grid = ms["grid"].get<bool>();
                    if( ms.contains( "keep_history" ) && ms["keep_history"].is_boolean() )
                        opt.keepHistory = ms["keep_history"].get<bool>();
                    ++LixteenGetMeasureRuntime().version;
                    LixteenSyncGlobalFromMeasureSnap();
                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }

                // 1.5 Live Interactive Routing Inspector controls (AD/Allegro style)
                if( req.value( "target", std::string() ) == "routing" )
                {
                    ROUTER_TOOL* rt = m_toolManager ? m_toolManager->GetTool<ROUTER_TOOL>() : nullptr;
                    if( rt && rt->Router() )
                    {
                        PNS::ROUTER*           pr   = rt->Router();
                        PNS::ROUTING_SETTINGS& rset = pr->Settings();
                        PNS::SIZES_SETTINGS    rsz  = pr->Sizes();
                        BOARD_DESIGN_SETTINGS& bds  = GetBoard()->GetDesignSettings();
                        bool sizesChanged = false;

                        if( req.contains( "mode" ) && req["mode"].is_string() )
                        {
                            const std::string m = req["mode"].get<std::string>();
                            if( m == "walkaround" )     rset.SetMode( PNS::RM_Walkaround );
                            else if( m == "highlight" ) rset.SetMode( PNS::RM_MarkObstacles );
                            else                        rset.SetMode( PNS::RM_Shove );
                        }
                        if( req.contains( "corner_mode" ) && req["corner_mode"].is_string() )
                        {
                            const std::string cm = req["corner_mode"].get<std::string>();
                            if( cm == "free" )
                            {
                                rset.SetFreeAngleMode( true );
                            }
                            else
                            {
                                rset.SetFreeAngleMode( false );
                                if( cm == "arc90" )    rset.SetCornerMode( DIRECTION_45::CORNER_MODE::ROUNDED_90 );
                                else if( cm == "arc" ) rset.SetCornerMode( DIRECTION_45::CORNER_MODE::ROUNDED_45 );
                                else if( cm == "90" )  rset.SetCornerMode( DIRECTION_45::CORNER_MODE::MITERED_90 );
                                else                   rset.SetCornerMode( DIRECTION_45::CORNER_MODE::MITERED_45 );
                            }
                        }
                        if( req.contains( "gloss" ) && req["gloss"].is_string() )
                        {
                            const std::string g = req["gloss"].get<std::string>();
                            if( g == "low" )       rset.SetOptimizerEffort( PNS::OE_LOW );
                            else if( g == "full" ) rset.SetOptimizerEffort( PNS::OE_FULL );
                            else                   rset.SetOptimizerEffort( PNS::OE_MEDIUM );
                        }
                        if( req.contains( "shove_vias" ) && req["shove_vias"].is_boolean() )
                            rset.SetShoveVias( req["shove_vias"].get<bool>() );
                        if( req.contains( "remove_loops" ) && req["remove_loops"].is_boolean() )
                            rset.SetRemoveLoops( req["remove_loops"].get<bool>() );
                        if( req.contains( "smooth_dragged" ) && req["smooth_dragged"].is_boolean() )
                            rset.SetSmoothDraggedSegments( req["smooth_dragged"].get<bool>() );
                        if( req.contains( "show_clearance" ) && req["show_clearance"].is_boolean() )
                        {
                            if( PCBNEW_SETTINGS* pcfg = GetPcbNewSettings() )
                                pcfg->m_Display.m_TrackClearance = req["show_clearance"].get<bool>()
                                                                       ? SHOW_WITH_VIA_WHILE_ROUTING
                                                                       : DO_NOT_SHOW_CLEARANCE;
                        }
                        if( req.contains( "auto_return_gnd_vias" ) && req["auto_return_gnd_vias"].is_boolean() )
                            LixteenSetAutoReturnGndVias( req["auto_return_gnd_vias"].get<bool>() );
                        if( req.contains( "use_netclass_track" ) && req["use_netclass_track"].is_boolean()
                            && req["use_netclass_track"].get<bool>() )
                        {
                            bds.UseCustomTrackWidth( false );
                            bds.m_UseConnectedTrackWidth = false;
                            bds.SetTrackWidthIndex( 0 );
                            if( !pr->GetCurrentNets().empty() && rt->GetInterface() )
                                rt->GetInterface()->ImportSizes( rsz, nullptr, pr->GetCurrentNets()[0], VECTOR2D() );
                            else
                                rsz.SetTrackWidth( bds.GetCurrentTrackWidth() );
                            sizesChanged = true;
                        }
                        if( req.contains( "use_netclass_via" ) && req["use_netclass_via"].is_boolean()
                            && req["use_netclass_via"].get<bool>() )
                        {
                            bds.UseCustomViaSize( false );
                            bds.SetViaSizeIndex( 0 );
                            if( !pr->GetCurrentNets().empty() && rt->GetInterface() )
                                rt->GetInterface()->ImportSizes( rsz, nullptr, pr->GetCurrentNets()[0], VECTOR2D() );
                            else
                            {
                                rsz.SetViaDiameter( bds.GetCurrentViaSize() );
                                rsz.SetViaDrill( bds.GetCurrentViaDrill() );
                            }
                            sizesChanged = true;
                        }
                        if( req.contains( "track_width_mm" ) && req["track_width_mm"].is_number() )
                        {
                            const double rawMm = req["track_width_mm"].get<double>();
                            if( rawMm <= 0.0 )
                            {
                                bds.UseCustomTrackWidth( false );
                                bds.m_UseConnectedTrackWidth = false;
                                bds.SetTrackWidthIndex( 0 );
                                rsz.SetTrackWidth( bds.GetCurrentTrackWidth() );
                            }
                            else
                            {
                                const int wIU = pcbIUScale.mmToIU( std::max( 0.025, rawMm ) );
                                if( pr->Mode() == PNS::PNS_MODE_ROUTE_DIFF_PAIR )
                                {
                                    bds.SetCustomDiffPairWidth( wIU );
                                    bds.UseCustomDiffPairDimensions( true );
                                    rsz.SetDiffPairWidth( wIU );
                                }
                                else
                                {
                                    bds.SetCustomTrackWidth( wIU );
                                    bds.UseCustomTrackWidth( true );
                                    rsz.SetTrackWidth( wIU );
                                }
                            }
                            sizesChanged = true;
                        }
                        if( req.contains( "diff_width_mm" ) && req["diff_width_mm"].is_number() )
                        {
                            const int wIU = pcbIUScale.mmToIU( std::max( 0.025, req["diff_width_mm"].get<double>() ) );
                            bds.SetCustomDiffPairWidth( wIU );
                            bds.UseCustomDiffPairDimensions( true );
                            rsz.SetDiffPairWidth( wIU );
                            sizesChanged = true;
                        }
                        if( req.contains( "diff_gap_mm" ) && req["diff_gap_mm"].is_number() )
                        {
                            const int gIU = pcbIUScale.mmToIU( std::max( 0.025, req["diff_gap_mm"].get<double>() ) );
                            bds.SetCustomDiffPairGap( gIU );
                            bds.UseCustomDiffPairDimensions( true );
                            rsz.SetDiffPairGap( gIU );
                            sizesChanged = true;
                        }
                        if( req.contains( "diff_via_gap_mm" ) && req["diff_via_gap_mm"].is_number() )
                        {
                            const int vgIU = pcbIUScale.mmToIU( std::max( 0.025, req["diff_via_gap_mm"].get<double>() ) );
                            bds.SetCustomDiffPairViaGap( vgIU );
                            bds.UseCustomDiffPairDimensions( true );
                            rsz.SetDiffPairViaGapSameAsTraceGap( false );
                            rsz.SetDiffPairViaGap( vgIU );
                            sizesChanged = true;
                        }
                        if( req.contains( "via_diameter_mm" ) && req["via_diameter_mm"].is_number() )
                        {
                            const int dIU = pcbIUScale.mmToIU( std::max( 0.1, req["via_diameter_mm"].get<double>() ) );
                            bds.SetCustomViaSize( dIU );
                            bds.UseCustomViaSize( true );
                            rsz.SetViaDiameter( dIU );
                            sizesChanged = true;
                        }
                        if( req.contains( "via_drill_mm" ) && req["via_drill_mm"].is_number() )
                        {
                            const int hIU = pcbIUScale.mmToIU( std::max( 0.05, req["via_drill_mm"].get<double>() ) );
                            bds.SetCustomViaDrill( hIU );
                            bds.UseCustomViaSize( true );
                            rsz.SetViaDrill( hIU );
                            sizesChanged = true;
                        }
                        if( req.contains( "via_type" ) && req["via_type"].is_string() )
                        {
                            const std::string vt = req["via_type"].get<std::string>();
                            if( vt == "blind" )
                            {
                                bds.m_CurrentViaType = VIATYPE::BLIND;
                                rsz.SetViaType( VIATYPE::BLIND );
                            }
                            else if( vt == "micro" )
                            {
                                bds.m_CurrentViaType = VIATYPE::MICROVIA;
                                rsz.SetViaType( VIATYPE::MICROVIA );
                            }
                            else
                            {
                                bds.m_CurrentViaType = VIATYPE::THROUGH;
                                rsz.SetViaType( VIATYPE::THROUGH );
                            }
                            sizesChanged = true;
                        }
                        if( sizesChanged )
                            pr->UpdateSizes( rsz );

                        if( req.contains( "active_layer_id" ) && req["active_layer_id"].is_number_integer() )
                        {
                            const PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( req["active_layer_id"].get<int>() );
                            if( IsCopperLayer( lid ) && GetBoard()->GetEnabledLayers().test( lid ) )
                            {
                                LSET visSet = GetBoard()->GetVisibleLayers();
                                if( !visSet.test( lid ) )
                                {
                                    visSet.set( lid, true );
                                    GetBoard()->SetVisibleLayers( visSet );
                                }
                                if( !rt->IsToolActive() || !rt->RequestLiveLayerSwitch( lid ) )
                                {
                                    SetActiveLayer( lid, true );
                                    if( rt->GetInterface() )
                                        pr->SwitchLayer( rt->GetInterface()->GetPNSLayerFromBoardLayer( lid ) );
                                }
                            }
                        }

                        if( req.value( "action", std::string() ) == "place_via" && m_toolManager )
                        {
                            m_toolManager->RunAction( "pcbnew.InteractiveRouter.PlaceVia" );
                        }
                        else if( req.value( "action", std::string() ) == "exit" && m_toolManager )
                        {
                            m_toolManager->CancelTool();
                        }

                        rt->UpdateMessagePanel();
                        if( GetCanvas() )
                            GetCanvas()->Refresh();
                        reply["ok"] = true;
                    }
                    payload = reply.dump();
                    break;
                }

                // 1.55 Live Zero-Modal Copper / Static / Keepout / Cutout / Free Via Draw Preset controls
                if( req.value( "target", std::string() ) == "draw_preset" )
                {
                    LIXTEEN_PCB_DRAW_PRESET_SESSION& dps = LixteenGetPcbDrawPresetSession();
                    if( req.value( "action", std::string() ) == "exit" && m_toolManager )
                    {
                        m_toolManager->CancelTool();
                        reply["ok"] = true;
                        payload     = reply.dump();
                        break;
                    }

                    if( req.contains( "draw_shape" ) && req["draw_shape"].is_string() )
                        dps.drawShape = req["draw_shape"].get<std::string>();
                    if( req.contains( "skip_modal" ) && req["skip_modal"].is_boolean() )
                        dps.skipModal = req["skip_modal"].get<bool>();
                    if( req.contains( "net_code" ) && req["net_code"].is_number_integer() )
                    {
                        dps.netCode = req["net_code"].get<int>();
                        if( GetBoard() && dps.netCode > 0 )
                        {
                            if( NETINFO_ITEM* ni = GetBoard()->FindNet( dps.netCode ) )
                            {
                                const wxScopedCharBuffer u = ni->GetShortNetname().ToUTF8();
                                dps.netName = u ? std::string( u.data(), u.length() ) : std::string();
                            }
                        }
                        else
                        {
                            dps.netName.clear();
                        }
                    }
                    if( req.contains( "priority" ) && req["priority"].is_number_integer() )
                        dps.priority = std::max( 0, req["priority"].get<int>() );
                    if( req.contains( "pad_connection" ) && req["pad_connection"].is_number_integer() )
                        dps.padConnection = std::clamp( req["pad_connection"].get<int>(), 0, 3 );
                    if( req.contains( "clearance_mm" ) && req["clearance_mm"].is_number() )
                        dps.clearanceMm = std::max( 0.05, req["clearance_mm"].get<double>() );
                    if( req.contains( "auto_fill" ) && req["auto_fill"].is_boolean() )
                        dps.autoFillOnClose = req["auto_fill"].get<bool>();
                    if( req.contains( "static_soldermask" ) && req["static_soldermask"].is_boolean() )
                        dps.staticSolderMask = req["static_soldermask"].get<bool>();

                    if( req.contains( "keepout_preset" ) && req["keepout_preset"].is_string() )
                    {
                        const std::string kp = req["keepout_preset"].get<std::string>();
                        dps.keepoutPreset    = kp;
                        if( kp == "all_copper" )
                        {
                            dps.koAllCuLayers  = true;
                            dps.koNoZones      = true;
                            dps.koNoTracks     = false;
                            dps.koNoVias       = false;
                            dps.koNoPads       = false;
                            dps.koNoFootprints = false;
                        }
                        else if( kp == "active_copper" )
                        {
                            dps.koAllCuLayers  = false;
                            dps.koNoZones      = true;
                            dps.koNoTracks     = false;
                            dps.koNoVias       = false;
                            dps.koNoPads       = false;
                            dps.koNoFootprints = false;
                        }
                        else if( kp == "no_route_via" )
                        {
                            dps.koAllCuLayers  = false;
                            dps.koNoZones      = false;
                            dps.koNoTracks     = true;
                            dps.koNoVias       = true;
                            dps.koNoPads       = false;
                            dps.koNoFootprints = false;
                        }
                        else if( kp == "no_footprint" )
                        {
                            dps.koAllCuLayers  = false;
                            dps.koNoZones      = false;
                            dps.koNoTracks     = false;
                            dps.koNoVias       = false;
                            dps.koNoPads       = false;
                            dps.koNoFootprints = true;
                        }
                    }
                    bool manualKoEdit = false;
                    if( req.contains( "ko_all_cu" ) && req["ko_all_cu"].is_boolean() )
                    { dps.koAllCuLayers = req["ko_all_cu"].get<bool>(); manualKoEdit = true; }
                    if( req.contains( "ko_no_zones" ) && req["ko_no_zones"].is_boolean() )
                    { dps.koNoZones = req["ko_no_zones"].get<bool>(); manualKoEdit = true; }
                    if( req.contains( "ko_no_tracks" ) && req["ko_no_tracks"].is_boolean() )
                    { dps.koNoTracks = req["ko_no_tracks"].get<bool>(); manualKoEdit = true; }
                    if( req.contains( "ko_no_vias" ) && req["ko_no_vias"].is_boolean() )
                    { dps.koNoVias = req["ko_no_vias"].get<bool>(); manualKoEdit = true; }
                    if( req.contains( "ko_no_pads" ) && req["ko_no_pads"].is_boolean() )
                    { dps.koNoPads = req["ko_no_pads"].get<bool>(); manualKoEdit = true; }
                    if( req.contains( "ko_no_footprints" ) && req["ko_no_footprints"].is_boolean() )
                    { dps.koNoFootprints = req["ko_no_footprints"].get<bool>(); manualKoEdit = true; }
                    if( manualKoEdit ) dps.keepoutPreset = "custom";

                    bool viaChanged = false;
                    if( req.contains( "via_lock_net" ) && req["via_lock_net"].is_boolean() )
                    {
                        dps.viaLockNet = req["via_lock_net"].get<bool>();
                        viaChanged     = true;
                    }
                    if( req.contains( "via_net_code" ) && req["via_net_code"].is_number_integer() )
                    {
                        dps.viaNetCode = req["via_net_code"].get<int>();
                        if( GetBoard() && dps.viaNetCode > 0 )
                        {
                            if( NETINFO_ITEM* ni = GetBoard()->FindNet( dps.viaNetCode ) )
                            {
                                const wxScopedCharBuffer u = ni->GetShortNetname().ToUTF8();
                                dps.viaNetName = u ? std::string( u.data(), u.length() ) : std::string();
                            }
                        }
                        viaChanged = true;
                    }
                    if( GetBoard() )
                    {
                        BOARD_DESIGN_SETTINGS& bds = GetBoard()->GetDesignSettings();
                        if( req.contains( "via_diameter_mm" ) && req["via_diameter_mm"].is_number() )
                        {
                            dps.viaDiamMm = std::max( 0.1, req["via_diameter_mm"].get<double>() );
                            bds.SetCustomViaSize( pcbIUScale.mmToIU( dps.viaDiamMm ) );
                            bds.UseCustomViaSize( true );
                            viaChanged = true;
                        }
                        if( req.contains( "via_drill_mm" ) && req["via_drill_mm"].is_number() )
                        {
                            dps.viaDrillMm = std::max( 0.05, req["via_drill_mm"].get<double>() );
                            bds.SetCustomViaDrill( pcbIUScale.mmToIU( dps.viaDrillMm ) );
                            bds.UseCustomViaSize( true );
                            viaChanged = true;
                        }
                        if( req.contains( "via_type" ) && req["via_type"].is_number_integer() )
                        {
                            dps.viaType = std::clamp( req["via_type"].get<int>(), 0, 2 );
                            bds.m_CurrentViaType = ( dps.viaType == 1 ) ? VIATYPE::BLIND
                                                   : ( dps.viaType == 2 ? VIATYPE::MICROVIA : VIATYPE::THROUGH );
                            viaChanged = true;
                        }
                        if( req.contains( "active_layer_id" ) && req["active_layer_id"].is_number_integer() )
                        {
                            const PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( req["active_layer_id"].get<int>() );
                            if( IsCopperLayer( lid ) && GetBoard()->GetEnabledLayers().test( lid ) )
                            {
                                SetActiveLayer( lid );
                                if( m_toolManager )
                                    m_toolManager->PostAction( PCB_ACTIONS::layerChanged );
                            }
                        }
                    }

                    ++dps.version;
                    if( viaChanged && m_toolManager )
                        m_toolManager->PostAction( PCB_ACTIONS::trackViaSizeChanged );
                    if( GetCanvas() )
                        GetCanvas()->Refresh();

                    reply["ok"] = true;
                    payload     = reply.dump();
                    break;
                }

                // 1.6 Multi-Selection Align / Distribute / Exact Pitch Spacing (Footprints, Vias, etc.)
                if( req.value( "target", std::string() ) == "align" )
                {
                    const std::string op = req.value( "op", std::string() );
                    if( op == "pitch_h" || op == "pitch_v" )
                    {
                        const double pitchMm = req.value( "pitch_mm", 1.0 );
                        const int    pitchIU = pcbIUScale.mmToIU( std::max( 0.05, pitchMm ) );
                        PCB_SELECTION_TOOL* st = m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr;
                        if( st && st->GetSelection().Size() >= 2 )
                        {
                            std::vector<BOARD_ITEM*> items;
                            for( EDA_ITEM* ei : st->GetSelection() )
                            {
                                if( ei && ei->IsBOARD_ITEM() )
                                    items.push_back( static_cast<BOARD_ITEM*>( ei ) );
                            }
                            if( items.size() >= 2 )
                            {
                                const bool horiz = ( op == "pitch_h" );
                                std::sort( items.begin(), items.end(), [horiz]( BOARD_ITEM* a, BOARD_ITEM* b ) {
                                    return horiz ? ( a->GetPosition().x < b->GetPosition().x )
                                                 : ( a->GetPosition().y < b->GetPosition().y );
                                } );
                                BOARD_COMMIT commit( this );
                                const VECTOR2I anchor = items[0]->GetPosition();
                                for( size_t i = 1; i < items.size(); ++i )
                                {
                                    commit.Modify( items[i] );
                                    const VECTOR2I cur = items[i]->GetPosition();
                                    const VECTOR2I dst = horiz
                                                             ? VECTOR2I( anchor.x + static_cast<int>( i ) * pitchIU, anchor.y )
                                                             : VECTOR2I( anchor.x, anchor.y + static_cast<int>( i ) * pitchIU );
                                    items[i]->Move( dst - cur );
                                }
                                commit.Push( wxString::FromUTF8( horiz ? "按指定水平间距等距排列" : "按指定垂直间距等距排列" ) );
                                OnModify();
                                if( GetBoard()->GetConnectivity() )
                                    GetBoard()->GetConnectivity()->RecalculateRatsnest();
                                if( GetCanvas() )
                                    GetCanvas()->Refresh();
                                reply["ok"] = true;
                            }
                        }
                    }
                    else if( m_toolManager )
                    {
                        std::string actName;
                        if( op == "left" )              actName = "pcbnew.AlignAndDistribute.alignLeft";
                        else if( op == "right" )        actName = "pcbnew.AlignAndDistribute.alignRight";
                        else if( op == "top" )          actName = "pcbnew.AlignAndDistribute.alignTop";
                        else if( op == "bottom" )       actName = "pcbnew.AlignAndDistribute.alignBottom";
                        else if( op == "center_x" )     actName = "pcbnew.AlignAndDistribute.alignCenterX";
                        else if( op == "center_y" )     actName = "pcbnew.AlignAndDistribute.alignCenterY";
                        else if( op == "dist_h_ctr" )   actName = "pcbnew.AlignAndDistribute.distributeHorizontallyCenters";
                        else if( op == "dist_h_gap" )   actName = "pcbnew.AlignAndDistribute.distributeHorizontallyGaps";
                        else if( op == "dist_v_ctr" )   actName = "pcbnew.AlignAndDistribute.distributeVerticallyCenters";
                        else if( op == "dist_v_gap" )   actName = "pcbnew.AlignAndDistribute.distributeVerticallyGaps";
                        else if( op == "move_exact" )   actName = "pcbnew.InteractiveEdit.moveExact";
                        else if( op == "pos_rel" )      actName = "pcbnew.PositionRelative.positionRelative";
                        else if( op == "create_array" ) actName = "pcbnew.Array.createArray";
                        else if( op == "paste_special" ) actName = "common.Interactive.pasteSpecial";
                        else if( op == "copy_ref" )     actName = "pcbnew.InteractiveMove.copyWithReference";
                        else if( op == "clear_selection" ) actName = "common.SelectionTool.clear";
                        else if( op == "flip" )         actName = "pcbnew.InteractiveEdit.flip";
                        else if( op == "toggle_lock" )  actName = "pcbnew.InteractiveEdit.toggleLock";

                        if( op == "board_setup" )
                        {
                            reply["ok"] = m_toolManager->RunAction( PCB_ACTIONS::boardSetup );
                        }
                        else if( op == "sequential_place_selected" )
                        {
                            reply["ok"] = LixteenStartSequentialPlaceSelected( this );
                        }
                        else if( op == "run_drc" )
                        {
                            reply["ok"] = m_toolManager->RunAction( PCB_ACTIONS::runDRC );
                        }
                        else if( op == "clear_selection" )
                        {
                            m_toolManager->RunAction( ACTIONS::selectionClear );
                            reply["ok"] = true;
                            if( GetCanvas() )
                                GetCanvas()->Refresh();
                        }
                        else if( !actName.empty() )
                        {
                            reply["ok"] = m_toolManager->RunAction( actName );
                            if( GetCanvas() )
                                GetCanvas()->Refresh();
                        }
                    }
                    payload = reply.dump();
                    break;
                }

                // 1.7 Quick Precision Move Command Bar (AD mx/my/m/xy/r + Allegro ix/iy/x/ixy)
                if( req.value( "target", std::string() ) == "move_cmd" )
                {
                    std::string raw = req.value( "cmd", std::string() );
                    for( char& ch : raw )
                    {
                        if( ch == ',' || ch == ';' || ch == '\t' )
                            ch = ' ';
                    }
                    std::istringstream iss( raw );
                    std::vector<std::string> toks;
                    std::string tok;
                    while( iss >> tok )
                        toks.push_back( tok );

                    auto parseLenMm = [&]( const std::string& s, double& outMm ) -> bool
                    {
                        std::string low = s;
                        std::transform( low.begin(), low.end(), low.begin(),
                                        []( unsigned char c ) { return static_cast<char>( std::tolower( c ) ); } );
                        bool forceMil = false;
                        bool forceMm  = false;
                        if( low.size() > 3 && low.substr( low.size() - 3 ) == "mil" )
                        {
                            forceMil = true;
                            low.resize( low.size() - 3 );
                        }
                        else if( low.size() > 2 && low.substr( low.size() - 2 ) == "mm" )
                        {
                            forceMm = true;
                            low.resize( low.size() - 2 );
                        }
                        char* endp = nullptr;
                        const double v = std::strtod( low.c_str(), &endp );
                        if( !endp || endp == low.c_str() || !std::isfinite( v ) )
                            return false;
                        const bool useMil = forceMil || ( !forceMm && EDA_UNIT_UTILS::IsImperialUnit( GetUserUnits() ) );
                        outMm = useMil ? ( v * 0.0254 ) : v;
                        return true;
                    };

                    PCB_SELECTION_TOOL* st = m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr;
                    std::vector<BOARD_ITEM*> items;
                    if( st )
                    {
                        for( EDA_ITEM* ei : st->GetSelection() )
                        {
                            if( ei && ei->IsBOARD_ITEM() )
                                items.push_back( static_cast<BOARD_ITEM*>( ei ) );
                        }
                    }

                    if( items.empty() )
                    {
                        reply["error"] = "请先选中至少一个器件、过孔或图形对象。";
                    }
                    else if( toks.size() >= 2 )
                    {
                        std::string verb = toks[0];
                        std::transform( verb.begin(), verb.end(), verb.begin(),
                                        []( unsigned char c ) { return static_cast<char>( std::tolower( c ) ); } );
                        double v1 = 0.0, v2 = 0.0;
                        bool okOp = false;
                        std::string undoLabel = "快捷坐标移动";

                        if( ( verb == "mx" || verb == "ix" ) && parseLenMm( toks[1], v1 ) )
                        {
                            const VECTOR2I delta( pcbIUScale.mmToIU( v1 ), 0 );
                            BOARD_COMMIT commit( this );
                            for( BOARD_ITEM* bi : items ) { commit.Modify( bi ); bi->Move( delta ); }
                            commit.Push( wxString::FromUTF8( "快捷水平平移 (mx/ix)" ) );
                            okOp = true;
                        }
                        else if( ( verb == "my" || verb == "iy" ) && parseLenMm( toks[1], v1 ) )
                        {
                            const VECTOR2I delta( 0, pcbIUScale.mmToIU( v1 ) );
                            BOARD_COMMIT commit( this );
                            for( BOARD_ITEM* bi : items ) { commit.Modify( bi ); bi->Move( delta ); }
                            commit.Push( wxString::FromUTF8( "快捷垂直平移 (my/iy)" ) );
                            okOp = true;
                        }
                        else if( ( verb == "m" || verb == "ixy" || verb == "d" ) && toks.size() >= 3 &&
                                 parseLenMm( toks[1], v1 ) && parseLenMm( toks[2], v2 ) )
                        {
                            const VECTOR2I delta( pcbIUScale.mmToIU( v1 ), pcbIUScale.mmToIU( v2 ) );
                            BOARD_COMMIT commit( this );
                            for( BOARD_ITEM* bi : items ) { commit.Modify( bi ); bi->Move( delta ); }
                            commit.Push( wxString::FromUTF8( "快捷相对平移 (m/ixy)" ) );
                            okOp = true;
                        }
                        else if( ( verb == "x" || verb == "xy" || verb == "pos" ) && toks.size() >= 3 &&
                                 parseLenMm( toks[1], v1 ) && parseLenMm( toks[2], v2 ) )
                        {
                            const VECTOR2I target( pcbIUScale.mmToIU( v1 ), pcbIUScale.mmToIU( v2 ) );
                            const VECTOR2I refPos = items[0]->GetPosition();
                            const VECTOR2I delta = target - refPos;
                            BOARD_COMMIT commit( this );
                            for( BOARD_ITEM* bi : items ) { commit.Modify( bi ); bi->Move( delta ); }
                            commit.Push( wxString::FromUTF8( "快捷绝对坐标定位 (x/xy)" ) );
                            okOp = true;
                        }
                        else if( ( verb == "r" || verb == "rot" ) && parseLenMm( toks[1], v1 ) )
                        {
                            char* ep = nullptr;
                            const double deg = std::strtod( toks[1].c_str(), &ep );
                            if( ep && ep != toks[1].c_str() && std::isfinite( deg ) )
                            {
                                BOARD_COMMIT commit( this );
                                for( BOARD_ITEM* bi : items )
                                {
                                    commit.Modify( bi );
                                    bi->Rotate( bi->GetPosition(), EDA_ANGLE( deg, DEGREES_T ) );
                                }
                                commit.Push( wxString::FromUTF8( "快捷精确旋转 (r)" ) );
                                okOp = true;
                            }
                        }
                        else if( ( verb == "ph" || verb == "pv" ) && items.size() >= 2 && parseLenMm( toks[1], v1 ) && v1 > 0.0 )
                        {
                            const bool horiz = ( verb == "ph" );
                            const int pitchIU = pcbIUScale.mmToIU( v1 );
                            std::sort( items.begin(), items.end(), [horiz]( BOARD_ITEM* a, BOARD_ITEM* b ) {
                                return horiz ? ( a->GetPosition().x < b->GetPosition().x )
                                             : ( a->GetPosition().y < b->GetPosition().y );
                            } );
                            BOARD_COMMIT commit( this );
                            const VECTOR2I anchor = items[0]->GetPosition();
                            for( size_t i = 1; i < items.size(); ++i )
                            {
                                commit.Modify( items[i] );
                                const VECTOR2I cur = items[i]->GetPosition();
                                const VECTOR2I dst = horiz
                                                         ? VECTOR2I( anchor.x + static_cast<int>( i ) * pitchIU, anchor.y )
                                                         : VECTOR2I( anchor.x, anchor.y + static_cast<int>( i ) * pitchIU );
                                items[i]->Move( dst - cur );
                            }
                            commit.Push( wxString::FromUTF8( horiz ? "快捷定距水平排列 (ph)" : "快捷定距垂直排列 (pv)" ) );
                            okOp = true;
                        }
                        else if( parseLenMm( toks[0], v1 ) && parseLenMm( toks[1], v2 ) )
                        {
                            // Bare "dx dy" shorthand = relative move!
                            const VECTOR2I delta( pcbIUScale.mmToIU( v1 ), pcbIUScale.mmToIU( v2 ) );
                            BOARD_COMMIT commit( this );
                            for( BOARD_ITEM* bi : items ) { commit.Modify( bi ); bi->Move( delta ); }
                            commit.Push( wxString::FromUTF8( "快捷相对平移" ) );
                            okOp = true;
                        }

                        if( okOp )
                        {
                            OnModify();
                            if( GetBoard()->GetConnectivity() )
                                GetBoard()->GetConnectivity()->RecalculateRatsnest();
                            if( GetCanvas() && GetCanvas()->GetView() )
                            {
                                for( BOARD_ITEM* bi : items )
                                    GetCanvas()->GetView()->Update( bi, KIGFX::ALL );
                                GetCanvas()->Refresh();
                            }
                            UpdateProperties();
                            reply["ok"] = true;
                        }
                        else
                        {
                            reply["error"] = "格式示例：mx 1 / my -2 / ix 10mil / m 1 2 / xy 20 30 / r 90 / ph 1.27";
                        }
                    }
                    payload = reply.dump();
                    break;
                }

                PCB_SELECTION_TOOL* selTool =
                        m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr;

                // 1.8 Live PlaceText session OR Single Selected PCB_TEXT edits (non-modal inspector)
                if( req.value( "target", std::string() ) == "pcb_text" )
                {
                    LIXTEEN_PCB_TEXT_SESSION& ts = LixteenGetPcbTextSession();
                    const bool isPlacing = ts.active && ( ts.draft != nullptr ) && ( ts.frame == this );

                    PCB_TEXT* txt = nullptr;
                    if( isPlacing )
                    {
                        txt = ts.draft;
                    }
                    else if( selTool && selTool->GetSelection().Size() == 1 )
                    {
                        if( EDA_ITEM* it = selTool->GetSelection().Front() )
                        {
                            if( it->Type() == PCB_TEXT_T )
                                txt = static_cast<PCB_TEXT*>( it );
                        }
                    }

                    const std::string actionStr = req.value( "action", std::string() );
                    if( isPlacing && actionStr == "exit" )
                    {
                        ts.pendingCancel = true;
                        if( m_toolManager )
                            m_toolManager->CancelTool();
                        reply["ok"] = true;
                        payload     = reply.dump();
                        break;
                    }

                    if( !txt )
                    {
                        reply["error"] = "当前未处于放置或单选 PCB 文本状态。";
                    }
                    else
                    {
                        std::unique_ptr<BOARD_COMMIT> commit;
                        if( !isPlacing )
                        {
                            commit = std::make_unique<BOARD_COMMIT>( this );
                            commit->Modify( txt );
                        }

                        if( actionStr == "rotate_cw" || actionStr == "rotate_ccw" )
                        {
                            EDA_ANGLE step = GetRotationAngle();
                            if( actionStr == "rotate_cw" )
                                step = -step;
                            txt->Rotate( txt->GetPosition(), step );
                        }

                        if( req.contains( "text" ) && req["text"].is_string() )
                        {
                            const wxString newText = wxString::FromUTF8( req["text"].get<std::string>() );
                            wxString       trimmed = newText;
                            trimmed.Trim( true ).Trim( false );
                            if( isPlacing || !trimmed.IsEmpty() )
                                txt->SetText( newText );
                        }

                        if( !isPlacing && ( req.contains( "x_mm" ) || req.contains( "y_mm" ) ) )
                        {
                            VECTOR2I pos = txt->GetTextPos();
                            if( req.contains( "x_mm" ) && req["x_mm"].is_number() )
                                pos.x = pcbIUScale.mmToIU( req["x_mm"].get<double>() );
                            if( req.contains( "y_mm" ) && req["y_mm"].is_number() )
                                pos.y = pcbIUScale.mmToIU( req["y_mm"].get<double>() );
                            txt->SetTextPos( pos );
                        }

                        if( req.contains( "layer_id" ) && req["layer_id"].is_number_integer() )
                        {
                            const int rawId = req["layer_id"].get<int>();
                            if( rawId >= 0 && rawId < PCB_LAYER_ID_COUNT )
                            {
                                const PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( rawId );
                                if( !GetBoard()->IsLayerEnabled( lid ) )
                                {
                                    LSET en = GetBoard()->GetEnabledLayers();
                                    en.set( lid );
                                    GetBoard()->SetEnabledLayers( en );
                                }
                                txt->SetLayer( lid );
                                if( !req.contains( "mirrored" ) )
                                    txt->SetMirrored( GetBoard()->IsBackLayer( lid ) );
                                if( GetAppearancePanel() && !GetBoard()->IsLayerVisible( lid ) )
                                    GetAppearancePanel()->SetLayerVisible( lid, true );
                            }
                        }
                        else if( req.contains( "layer" ) && req["layer"].is_string() )
                        {
                            const PCB_LAYER_ID lid = GetBoard()->GetLayerID(
                                    wxString::FromUTF8( req["layer"].get<std::string>() ) );
                            if( lid != UNDEFINED_LAYER )
                            {
                                if( !GetBoard()->IsLayerEnabled( lid ) )
                                {
                                    LSET en = GetBoard()->GetEnabledLayers();
                                    en.set( lid );
                                    GetBoard()->SetEnabledLayers( en );
                                }
                                txt->SetLayer( lid );
                                if( !req.contains( "mirrored" ) )
                                    txt->SetMirrored( GetBoard()->IsBackLayer( lid ) );
                                if( GetAppearancePanel() && !GetBoard()->IsLayerVisible( lid ) )
                                    GetAppearancePanel()->SetLayerVisible( lid, true );
                            }
                        }

                        VECTOR2I curSize = txt->GetTextSize();
                        bool sizeChanged = false;
                        if( req.contains( "size_x_mm" ) && req["size_x_mm"].is_number() )
                        {
                            curSize.x   = pcbIUScale.mmToIU( std::clamp( req["size_x_mm"].get<double>(), 0.1, 100.0 ) );
                            sizeChanged = true;
                        }
                        if( req.contains( "size_y_mm" ) && req["size_y_mm"].is_number() )
                        {
                            curSize.y   = pcbIUScale.mmToIU( std::clamp( req["size_y_mm"].get<double>(), 0.1, 100.0 ) );
                            sizeChanged = true;
                        }
                        if( sizeChanged )
                            txt->SetTextSize( curSize );

                        if( req.contains( "auto_thickness" ) && req["auto_thickness"].is_boolean() )
                        {
                            const bool autoT = req["auto_thickness"].get<bool>();
                            txt->SetAutoThickness( autoT );
                            if( isPlacing )
                                ts.autoThickness = autoT;
                        }

                        if( req.contains( "bold" ) && req["bold"].is_boolean() )
                        {
                            const bool b = req["bold"].get<bool>();
                            txt->SetBoldFlag( b );
                            if( !req.contains( "thickness_mm" ) && !txt->GetAutoThickness() )
                            {
                                const int refSz = std::min( txt->GetTextSize().x, txt->GetTextSize().y );
                                int       th    = b ? GetPenSizeForBold( refSz ) : GetPenSizeForNormal( refSz );
                                int       maxTh = ClampTextPenSize( th, txt->GetTextSize() );
                                txt->SetTextThickness( std::min( th, maxTh ) );
                            }
                        }

                        if( req.contains( "thickness_mm" ) && req["thickness_mm"].is_number() )
                        {
                            int thIU = pcbIUScale.mmToIU( std::clamp( req["thickness_mm"].get<double>(), 0.01, 20.0 ) );
                            int maxTh = ClampTextPenSize( thIU, txt->GetTextSize() );
                            txt->SetAutoThickness( false );
                            if( isPlacing )
                                ts.autoThickness = false;
                            txt->SetTextThickness( std::min( thIU, maxTh ) );
                            const int refSz = std::min( txt->GetTextSize().x, txt->GetTextSize().y );
                            txt->SetBoldFlag( std::abs( txt->GetTextThickness() - GetPenSizeForBold( refSz ) )
                                              < std::abs( txt->GetTextThickness() - GetPenSizeForNormal( refSz ) ) );
                        }

                        if( req.contains( "rotation_deg" ) && req["rotation_deg"].is_number() )
                            txt->SetTextAngle( EDA_ANGLE( req["rotation_deg"].get<double>(), DEGREES_T ).Normalize() );

                        if( req.contains( "italic" ) && req["italic"].is_boolean() )
                            txt->SetItalicFlag( req["italic"].get<bool>() );
                        if( req.contains( "mirrored" ) && req["mirrored"].is_boolean() )
                            txt->SetMirrored( req["mirrored"].get<bool>() );
                        if( req.contains( "knockout" ) && req["knockout"].is_boolean() )
                            txt->SetIsKnockout( req["knockout"].get<bool>() );
                        if( req.contains( "font" ) && req["font"].is_string() )
                        {
                            const std::string fstr = req["font"].get<std::string>();
                            if( fstr.empty() || fstr == "default" || fstr == "system" )
                                txt->SetFont( nullptr );
                            else
                                txt->SetFont( KIFONT::FONT::GetFont( wxString::FromUTF8( fstr ),
                                                                     txt->IsBold(), txt->IsItalic() ) );
                        }
                        if( req.contains( "keep_upright" ) && req["keep_upright"].is_boolean() )
                            txt->SetKeepUpright( req["keep_upright"].get<bool>() );
                        if( req.contains( "locked" ) && req["locked"].is_boolean() )
                            txt->SetLocked( req["locked"].get<bool>() );
                        if( req.contains( "visible" ) && req["visible"].is_boolean() )
                            txt->SetVisible( req["visible"].get<bool>() );

                        if( req.contains( "halign" ) && req["halign"].is_string() )
                        {
                            const std::string ha = req["halign"].get<std::string>();
                            if( ha == "center" )     txt->SetHorizJustify( GR_TEXT_H_ALIGN_CENTER );
                            else if( ha == "right" ) txt->SetHorizJustify( GR_TEXT_H_ALIGN_RIGHT );
                            else                     txt->SetHorizJustify( GR_TEXT_H_ALIGN_LEFT );
                        }
                        if( req.contains( "valign" ) && req["valign"].is_string() )
                        {
                            const std::string va = req["valign"].get<std::string>();
                            if( va == "top" )         txt->SetVertJustify( GR_TEXT_V_ALIGN_TOP );
                            else if( va == "center" ) txt->SetVertJustify( GR_TEXT_V_ALIGN_CENTER );
                            else                      txt->SetVertJustify( GR_TEXT_V_ALIGN_BOTTOM );
                        }

                        if( isPlacing )
                        {
                            ts.hasSessionDefaults = true;
                            if( !txt->GetText().IsEmpty() )
                                ts.lastText = txt->GetText();
                            ts.lastSize          = txt->GetTextSize();
                            ts.lastStrokeWidth   = txt->GetTextThickness();
                            ts.lastAutoThickness = ts.autoThickness;
                            ts.lastBold          = txt->IsBold();
                            ts.lastItalic        = txt->IsItalic();
                            ts.lastKnockout      = txt->IsKnockout();
                            ts.lastKeepUpright   = txt->IsKeepUpright();
                            ts.lastAngle         = txt->GetTextAngle();
                            ts.lastHalign        = txt->GetHorizJustify();
                            ts.lastValign        = txt->GetVertJustify();
                            ++ts.version;

                            if( ts.view && ts.previewGroup )
                                ts.view->Update( ts.previewGroup );
                            if( GetCanvas() )
                                GetCanvas()->Refresh();
                            SetMsgPanel( txt );
                        }
                        else
                        {
                            commit->Push( wxString::FromUTF8( "属性面板修改 PCB 文本属性" ) );
                            OnModify();
                            if( GetCanvas() && GetCanvas()->GetView() )
                            {
                                GetCanvas()->GetView()->Update( txt, KIGFX::ALL );
                                GetCanvas()->Refresh();
                            }
                            UpdateProperties();
                        }

                        reply["ok"] = true;
                    }
                    payload = reply.dump();
                    break;
                }

                // 1.9 Live Sequoia Zone Inspector Card edits (Layer toggle / Net / Priority / Thermal / Clearance / Corner / Freeze / Allegro Actions)
                if( req.value( "target", std::string() ) == "zone" )
                {
                    ZONE* z = nullptr;
                    if( selTool && selTool->GetSelection().Size() == 1 && selTool->GetSelection().Front()
                        && selTool->GetSelection().Front()->Type() == PCB_ZONE_T )
                    {
                        z = static_cast<ZONE*>( selTool->GetSelection().Front() );
                    }

                    const std::string actStr = req.value( "action", std::string() );
                    if( !actStr.empty() )
                    {
                        if( actStr == "edit_boundary" && m_toolManager )
                            reply["ok"] = m_toolManager->RunAction( PCB_ACTIONS::lixteenZoneEditBoundary );
                        else if( actStr == "slice" && m_toolManager )
                            reply["ok"] = m_toolManager->RunAction( PCB_ACTIONS::lixteenZoneSlice );
                        else if( actStr == "convert_static" && m_toolManager )
                            reply["ok"] = m_toolManager->RunAction( PCB_ACTIONS::lixteenZoneConvertDynamicStatic );
                        else if( actStr == "refill_this" && z && GetBoard() )
                        {
                            BOARD_COMMIT zc( this );
                            zc.Modify( z );
                            ZONE_FILLER filler( GetBoard(), &zc );
                            filler.Fill( { z } );
                            zc.Push( wxString::FromUTF8( "局部重灌选中铜皮" ) );
                            OnModify();
                            if( GetBoard()->GetConnectivity() )
                                GetBoard()->GetConnectivity()->RecalculateRatsnest();
                            if( GetCanvas() && GetCanvas()->GetView() )
                            {
                                GetCanvas()->GetView()->Update( z, KIGFX::ALL );
                                GetCanvas()->Refresh();
                            }
                            reply["ok"] = true;
                        }
                        payload = reply.dump();
                        break;
                    }

                    if( !z )
                    {
                        reply["error"] = "当前未选中覆铜区。";
                    }
                    else
                    {
                        if( req.contains( "frozen" ) && req["frozen"].is_boolean() )
                        {
                            LixteenSetZoneFillFrozen( z, req["frozen"].get<bool>() );
                            reply["ok"] = true;
                        }
                        else
                        {
                            BOARD_COMMIT commit( this );
                            commit.Modify( z );
                            bool needRefill = false;

                            if( req.contains( "toggle_layer_id" ) && req["toggle_layer_id"].is_number_integer()
                                && req.contains( "checked" ) && req["checked"].is_boolean() )
                            {
                                const PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( req["toggle_layer_id"].get<int>() );
                                const bool wantOn = req["checked"].get<bool>();
                                if( IsCopperLayer( lid ) && GetBoard()->GetEnabledLayers().test( lid ) )
                                {
                                    LSET ls = z->GetLayerSet();
                                    ls.set( lid, wantOn );
                                    // Always keep at least one copper layer enabled on the zone
                                    if( ( ls & LSET::AllCuMask() ).any() )
                                    {
                                        z->SetLayerSetAndRemoveUnusedFills( ls );
                                        needRefill = true;
                                    }
                                }
                            }
                            if( req.contains( "net_code" ) && req["net_code"].is_number_integer() )
                            {
                                z->SetNetCode( std::max( 0, req["net_code"].get<int>() ) );
                                needRefill = true;
                            }
                            if( req.contains( "priority" ) && req["priority"].is_number_integer() )
                            {
                                z->SetAssignedPriority( static_cast<unsigned>( std::max( 0, req["priority"].get<int>() ) ) );
                                needRefill = true;
                            }
                            if( req.contains( "pad_connection" ) && req["pad_connection"].is_number_integer() )
                            {
                                const int idx = req["pad_connection"].get<int>();
                                if( idx == 0 )      z->SetPadConnection( ZONE_CONNECTION::FULL );
                                else if( idx == 2 ) z->SetPadConnection( ZONE_CONNECTION::THT_THERMAL );
                                else if( idx == 3 ) z->SetPadConnection( ZONE_CONNECTION::NONE );
                                else                z->SetPadConnection( ZONE_CONNECTION::THERMAL );
                                needRefill = true;
                            }
                            if( req.contains( "clearance_mm" ) && req["clearance_mm"].is_number() )
                            {
                                z->SetLocalClearance( pcbIUScale.mmToIU( std::max( 0.05, req["clearance_mm"].get<double>() ) ) );
                                needRefill = true;
                            }
                            if( req.contains( "corner_smoothing" ) && req["corner_smoothing"].is_number_integer() )
                            {
                                const int s = req["corner_smoothing"].get<int>();
                                if( s == 1 )      z->SetCornerSmoothingType( ZONE_SETTINGS::SMOOTHING_CHAMFER );
                                else if( s == 2 ) z->SetCornerSmoothingType( ZONE_SETTINGS::SMOOTHING_FILLET );
                                else              z->SetCornerSmoothingType( ZONE_SETTINGS::SMOOTHING_NONE );
                                needRefill = true;
                            }
                            if( req.contains( "corner_radius_mm" ) && req["corner_radius_mm"].is_number() )
                            {
                                const int rIU = pcbIUScale.mmToIU( std::max( 0.0, req["corner_radius_mm"].get<double>() ) );
                                z->SetCornerRadius( static_cast<unsigned int>( std::max( 0, rIU ) ) );
                                needRefill = true;
                            }

                            if( needRefill && !z->GetIsRuleArea() && !LixteenIsZoneFillFrozen( z ) )
                            {
                                ZONE_FILLER filler( GetBoard(), &commit );
                                filler.Fill( { z } );
                            }
                            commit.Push( wxString::FromUTF8( "属性面板修改铜皮参数" ) );
                            OnModify();
                            if( GetBoard()->GetConnectivity() )
                                GetBoard()->GetConnectivity()->RecalculateRatsnest();
                            if( GetCanvas() && GetCanvas()->GetView() )
                            {
                                GetCanvas()->GetView()->Update( z, KIGFX::ALL );
                                GetCanvas()->Refresh();
                            }
                            UpdateProperties();
                            reply["ok"] = true;
                        }
                    }
                    payload = reply.dump();
                    break;
                }

                // 2. Single PCB Dimension Inspector edits
                if( req.value( "target", std::string() ) == "dimension" )
                {
                    PCB_DIMENSION_BASE* dim = nullptr;
                    if( selTool && selTool->GetSelection().Size() == 1 )
                    {
                        if( EDA_ITEM* it = selTool->GetSelection().Front() )
                        {
                            const KICAD_T t = it->Type();
                            if( t == PCB_DIM_ALIGNED_T || t == PCB_DIM_ORTHOGONAL_T ||
                                t == PCB_DIM_RADIAL_T || t == PCB_DIM_LEADER_T ||
                                t == PCB_DIM_CENTER_T || t == PCB_DIMENSION_T )
                            {
                                dim = static_cast<PCB_DIMENSION_BASE*>( it );
                            }
                        }
                    }

                    if( !dim )
                    {
                        reply["error"] = "当前未选中尺寸标注对象。";
                    }
                    else
                    {
                        BOARD_COMMIT commit( this );
                        commit.Modify( dim );

                        if( req.contains( "locked" ) && req["locked"].is_boolean() )
                            dim->SetLocked( req["locked"].get<bool>() );

                        if( req.contains( "show_units" ) && req["show_units"].is_boolean() )
                        {
                            const bool showU = req["show_units"].get<bool>();
                            if( !showU )
                                dim->SetUnitsFormat( DIM_UNITS_FORMAT::NO_SUFFIX );
                            else if( dim->GetUnitsFormat() == DIM_UNITS_FORMAT::NO_SUFFIX )
                                dim->SetUnitsFormat( DIM_UNITS_FORMAT::BARE_SUFFIX );
                        }
                        if( req.contains( "units_format" ) && req["units_format"].is_string() )
                        {
                            const std::string uf = req["units_format"].get<std::string>();
                            if( uf == "none" )       dim->SetUnitsFormat( DIM_UNITS_FORMAT::NO_SUFFIX );
                            else if( uf == "bare" )  dim->SetUnitsFormat( DIM_UNITS_FORMAT::BARE_SUFFIX );
                            else if( uf == "paren" ) dim->SetUnitsFormat( DIM_UNITS_FORMAT::PAREN_SUFFIX );
                        }
                        if( req.contains( "units_mode" ) && req["units_mode"].is_string() )
                        {
                            const std::string um = req["units_mode"].get<std::string>();
                            if( um == "mm" )        dim->SetUnitsMode( DIM_UNITS_MODE::MM );
                            else if( um == "mil" )  dim->SetUnitsMode( DIM_UNITS_MODE::MILS );
                            else if( um == "inch" ) dim->SetUnitsMode( DIM_UNITS_MODE::INCH );
                            else                    dim->SetUnitsMode( DIM_UNITS_MODE::AUTOMATIC );
                        }
                        if( req.contains( "precision" ) && req["precision"].is_number_integer() )
                        {
                            const int p = std::clamp( req["precision"].get<int>(), 0, 5 );
                            DIM_PRECISION dp = DIM_PRECISION::X_XX;
                            switch( p )
                            {
                            case 0: dp = DIM_PRECISION::X;       break;
                            case 1: dp = DIM_PRECISION::X_X;     break;
                            case 2: dp = DIM_PRECISION::X_XX;    break;
                            case 3: dp = DIM_PRECISION::X_XXX;   break;
                            case 4: dp = DIM_PRECISION::X_XXXX;  break;
                            case 5: dp = DIM_PRECISION::X_XXXXX; break;
                            }
                            dim->SetPrecision( dp );
                        }
                        if( req.contains( "suppress_zeroes" ) && req["suppress_zeroes"].is_boolean() )
                            dim->SetSuppressZeroes( req["suppress_zeroes"].get<bool>() );
                        if( req.contains( "line_thickness_mm" ) && req["line_thickness_mm"].is_number() )
                            dim->SetLineThickness( pcbIUScale.mmToIU( std::max( 0.01, req["line_thickness_mm"].get<double>() ) ) );
                        if( req.contains( "arrow_length_mm" ) && req["arrow_length_mm"].is_number() )
                            dim->SetArrowLength( pcbIUScale.mmToIU( std::max( 0.05, req["arrow_length_mm"].get<double>() ) ) );
                        if( req.contains( "text_height_mm" ) && req["text_height_mm"].is_number() )
                        {
                            const int hIU = pcbIUScale.mmToIU( std::max( 0.2, req["text_height_mm"].get<double>() ) );
                            dim->SetTextSize( VECTOR2I( hIU, hIU ) );
                        }
                        if( req.contains( "text_thickness_mm" ) && req["text_thickness_mm"].is_number() )
                            dim->SetTextThickness( pcbIUScale.mmToIU( std::max( 0.02, req["text_thickness_mm"].get<double>() ) ) );
                        if( req.contains( "prefix" ) && req["prefix"].is_string() )
                            dim->SetPrefix( wxString::FromUTF8( req["prefix"].get<std::string>() ) );
                        if( req.contains( "suffix" ) && req["suffix"].is_string() )
                            dim->SetSuffix( wxString::FromUTF8( req["suffix"].get<std::string>() ) );
                        if( req.contains( "override_enabled" ) && req["override_enabled"].is_boolean() )
                            dim->SetOverrideTextEnabled( req["override_enabled"].get<bool>() );
                        if( req.contains( "override_text" ) && req["override_text"].is_string() )
                            dim->SetOverrideText( wxString::FromUTF8( req["override_text"].get<std::string>() ) );
                        if( req.contains( "keep_aligned" ) && req["keep_aligned"].is_boolean() )
                            dim->ChangeKeepTextAligned( req["keep_aligned"].get<bool>() );
                        if( req.contains( "text_position" ) && req["text_position"].is_string() )
                        {
                            const std::string tp = req["text_position"].get<std::string>();
                            if( tp == "inline" )      dim->SetTextPositionMode( DIM_TEXT_POSITION::INLINE );
                            else if( tp == "manual" ) dim->SetTextPositionMode( DIM_TEXT_POSITION::MANUAL );
                            else                      dim->SetTextPositionMode( DIM_TEXT_POSITION::OUTSIDE );
                        }
                        if( req.contains( "layer" ) && req["layer"].is_string() )
                        {
                            const PCB_LAYER_ID lid = GetBoard()->GetLayerID( wxString::FromUTF8( req["layer"].get<std::string>() ) );
                            if( lid != UNDEFINED_LAYER )
                                dim->SetLayer( lid );
                        }

                        dim->Update();
                        commit.Push( wxString::FromUTF8( "属性面板修改尺寸标注属性" ) );
                        OnModify();
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            GetCanvas()->GetView()->Update( dim, KIGFX::ALL );
                            GetCanvas()->Refresh();
                        }
                        UpdateProperties();
                        reply["ok"] = true;
                    }
                    payload = reply.dump();
                    break;
                }

                FOOTPRINT* fp = nullptr;
                if( selTool )
                {
                    for( EDA_ITEM* item : selTool->GetSelection() )
                    {
                        if( item && item->Type() == PCB_FOOTPRINT_T )
                        {
                            fp = static_cast<FOOTPRINT*>( item );
                            break;
                        }
                        if( item && item->GetParent() && item->GetParent()->Type() == PCB_FOOTPRINT_T )
                        {
                            fp = static_cast<FOOTPRINT*>( item->GetParent() );
                            break;
                        }
                    }
                }

                if( !fp )
                {
                    reply["error"] = "当前未选中 PCB 封装器件。";
                }
                else if( req.contains( "exchange_footprint" ) && req["exchange_footprint"].is_string() )
                {
                    const std::string chosenFpStr = req["exchange_footprint"].get<std::string>();
                    LIB_ID            newFPID;
                    newFPID.Parse( wxString::FromUTF8( chosenFpStr ) );
                    if( !newFPID.IsValid() )
                    {
                        reply["error"] = "无效的封装库标识: " + chosenFpStr;
                    }
                    else if( FOOTPRINT* newFp = LoadFootprint( newFPID ) )
                    {
                        BOARD_COMMIT exchCommit( this );
                        bool         updated = true;
                        ExchangeFootprint( fp, newFp, exchCommit,
                                           false /* deleteExtraTexts */,
                                           true  /* resetTextLayers */,
                                           false /* resetTextEffects */,
                                           true  /* resetTextPositions */,
                                           false /* resetTextContent */,
                                           true  /* resetFabricationAttrs */,
                                           false /* resetClearanceOverrides */,
                                           true  /* reset3DModels */,
                                           &updated );
                        exchCommit.Push( wxString::FromUTF8( "属性面板更换 PCB 封装" ) );
                        if( selTool && newFp )
                        {
                            selTool->ClearSelection();
                            EDA_ITEMS newSel{ newFp };
                            selTool->AddItemsToSel( &newSel );
                        }
                        OnModify();
                        if( GetBoard()->GetConnectivity() )
                            GetBoard()->GetConnectivity()->RecalculateRatsnest();
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            if( newFp )
                                GetCanvas()->GetView()->Update( newFp, KIGFX::ALL );
                            GetCanvas()->Refresh();
                        }
                        if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
                            v3d->ReloadRequest();
                        UpdateProperties();
                        reply["ok"] = true;
                    }
                    else
                    {
                        reply["error"] = "未在当前封装库中找到该封装: " + chosenFpStr;
                    }
                }
                else
                {
                    BOARD_COMMIT commit( this );
                    commit.Modify( fp );

                    if( req.contains( "locked" ) && req["locked"].is_boolean() )
                        fp->SetLocked( req["locked"].get<bool>() );
                    if( req.contains( "x_mm" ) || req.contains( "y_mm" ) )
                    {
                        const VECTOR2I curPos = fp->GetPosition();
                        const int nx = req.contains( "x_mm" ) && req["x_mm"].is_number()
                                           ? pcbIUScale.mmToIU( req["x_mm"].get<double>() )
                                           : curPos.x;
                        const int ny = req.contains( "y_mm" ) && req["y_mm"].is_number()
                                           ? pcbIUScale.mmToIU( req["y_mm"].get<double>() )
                                           : curPos.y;
                        fp->SetPosition( VECTOR2I( nx, ny ) );
                    }
                    if( req.contains( "rotation_deg" ) && req["rotation_deg"].is_number() )
                    {
                        fp->SetOrientation( EDA_ANGLE( req["rotation_deg"].get<double>(), DEGREES_T ) );
                    }
                    if( req.contains( "layer" ) && req["layer"].is_string() )
                    {
                        const std::string lay = req["layer"].get<std::string>();
                        const PCB_LAYER_ID targetLayer = ( lay == "B.Cu" ) ? B_Cu : F_Cu;
                        if( fp->GetLayer() != targetLayer )
                            fp->SetLayerAndFlip( targetLayer );
                    }
                    if( req.contains( "ref" ) && req["ref"].is_string() )
                    {
                        const std::string r = req["ref"].get<std::string>();
                        if( !r.empty() )
                            fp->SetReference( wxString::FromUTF8( r ) );
                    }
                    if( req.contains( "ref_visible" ) && req["ref_visible"].is_boolean() )
                        fp->Reference().SetVisible( req["ref_visible"].get<bool>() );
                    auto setFpOrigValBackup = [&]( FOOTPRINT* aFp, const std::string& aOrig )
                    {
                        const wxString origName = wxString::FromUTF8( lixteen::pcb::kLixteenOrigValueField );
                        if( PCB_FIELD* of = aFp->GetField( origName ) )
                        {
                            of->SetText( wxString::FromUTF8( aOrig ) );
                            of->SetVisible( false );
                        }
                        else if( !aOrig.empty() )
                        {
                            auto* nf = new PCB_FIELD( aFp, FIELD_T::USER, origName );
                            nf->SetText( wxString::FromUTF8( aOrig ) );
                            nf->SetVisible( false );
                            aFp->Add( nf );
                        }
                    };
                    auto getFpOrigValBackup = [&]( FOOTPRINT* aFp ) -> std::string
                    {
                        const wxString origName = wxString::FromUTF8( lixteen::pcb::kLixteenOrigValueField );
                        if( const PCB_FIELD* of = aFp->GetField( origName ) )
                            return toUtf8( of->GetText() );
                        return {};
                    };

                    bool dnpChangedFor3D = false;
                    if( req.contains( "value" ) && req["value"].is_string() )
                    {
                        const std::string newValStr  = req["value"].get<std::string>();
                        const std::string prevValStr = toUtf8( fp->GetValue() );
                        fp->SetValue( wxString::FromUTF8( newValStr ) );

                        if( !req.contains( "dnp" ) )
                        {
                            const bool nowNc = lixteen::pcb::IsComponentValueMarkedNc( newValStr );
                            const bool wasNc = lixteen::pcb::IsComponentValueMarkedNc( prevValStr );
                            if( nowNc )
                            {
                                if( !wasNc && !prevValStr.empty() )
                                    setFpOrigValBackup( fp, prevValStr );
                                fp->SetDNP( true );
                                fp->SetExcludedFromBOM( true );
                                fp->SetExcludedFromPosFiles( true );
                                dnpChangedFor3D         = true;
                                reply["sync_dnp_ref"]   = toUtf8( fp->GetReference() );
                                reply["sync_dnp_val"]   = true;
                                reply["sync_dnp_orig"]  = getFpOrigValBackup( fp );
                            }
                            else if( wasNc || fp->IsDNP() )
                            {
                                setFpOrigValBackup( fp, "" );
                                fp->SetDNP( false );
                                fp->SetExcludedFromBOM( false );
                                fp->SetExcludedFromPosFiles( false );
                                dnpChangedFor3D         = true;
                                reply["sync_dnp_ref"]   = toUtf8( fp->GetReference() );
                                reply["sync_dnp_val"]   = false;
                                reply["sync_dnp_orig"]  = newValStr;
                            }
                        }
                    }
                    if( req.contains( "value_visible" ) && req["value_visible"].is_boolean() )
                        fp->Value().SetVisible( req["value_visible"].get<bool>() );
                    if( req.contains( "description" ) && req["description"].is_string() )
                    {
                        const wxString dWx = wxString::FromUTF8( req["description"].get<std::string>() );
                        fp->SetLibDescription( dWx );
                        if( PCB_FIELD* df = fp->GetField( FIELD_T::DESCRIPTION ) )
                            df->SetText( dWx );
                    }
                    // Note: SMD/THT mount type is intrinsic to physical pads and intentionally read-only.
                    if( req.contains( "dnp" ) && req["dnp"].is_boolean() )
                    {
                        const bool wantDnp   = req["dnp"].get<bool>();
                        const std::string curValStr = toUtf8( fp->GetValue() );
                        const std::string savedOrig = getFpOrigValBackup( fp );
                        std::string nextVal;
                        std::string nextSaved;
                        lixteen::pcb::FormatValueForNcState( curValStr, savedOrig, wantDnp, nextVal, nextSaved );
                        setFpOrigValBackup( fp, nextSaved );
                        if( !nextVal.empty() )
                            fp->SetValue( wxString::FromUTF8( nextVal ) );
                        fp->SetDNP( wantDnp );
                        fp->SetExcludedFromBOM( wantDnp );
                        fp->SetExcludedFromPosFiles( wantDnp );
                        dnpChangedFor3D         = true;
                        reply["sync_dnp_ref"]   = toUtf8( fp->GetReference() );
                        reply["sync_dnp_val"]   = wantDnp;
                        reply["sync_dnp_orig"]  = wantDnp ? nextSaved : nextVal;
                    }
                    if( req.contains( "exclude_from_bom" ) && req["exclude_from_bom"].is_boolean() )
                        fp->SetExcludedFromBOM( req["exclude_from_bom"].get<bool>() );
                    if( req.contains( "exclude_from_pos" ) && req["exclude_from_pos"].is_boolean() )
                        fp->SetExcludedFromPosFiles( req["exclude_from_pos"].get<bool>() );

                    if( req.contains( "set_field" ) && req["set_field"].is_object() )
                    {
                        const auto& sf = req["set_field"];
                        const std::string fn = sf.value( "name", std::string() );
                        if( !fn.empty() )
                        {
                            const wxString fnWx = wxString::FromUTF8( fn );
                            PCB_FIELD* fld = fp->GetField( fnWx );
                            if( !fld )
                            {
                                fld = new PCB_FIELD( fp, FIELD_T::USER, fnWx );
                                fld->SetVisible( sf.value( "visible", false ) );
                                if( sf.contains( "value" ) && sf["value"].is_string() )
                                    fld->SetText( wxString::FromUTF8( sf["value"].get<std::string>() ) );
                                fp->Add( fld );
                            }
                            else
                            {
                                if( sf.contains( "value" ) && sf["value"].is_string() )
                                    fld->SetText( wxString::FromUTF8( sf["value"].get<std::string>() ) );
                                if( sf.contains( "visible" ) && sf["visible"].is_boolean() )
                                    fld->SetVisible( sf["visible"].get<bool>() );
                            }
                        }
                    }

                    commit.Push( wxString::FromUTF8( "属性面板修改 PCB 器件属性" ) );
                    OnModify();
                    if( GetBoard()->GetConnectivity() )
                        GetBoard()->GetConnectivity()->RecalculateRatsnest();
                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        GetCanvas()->GetView()->Update( fp, KIGFX::ALL );
                        GetCanvas()->Refresh();
                    }
                    if( dnpChangedFor3D )
                    {
                        if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
                            v3d->ReloadRequest();
                    }
                    UpdateProperties();
                    reply["ok"] = true;
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SYNC_THEME:", 0 ) == 0
            || payload == "LIXTEEN_SYNC_PREFS" )
        {
            aHandled = true;
            if( PCB_DRAW_PANEL_GAL* canvas = GetCanvas() )
            {
                if( KIGFX::VIEW_CONTROLS* vc = canvas->GetViewControls() )
                    vc->LoadSettings();

                (void) GetColorSettings( true );
                canvas->UpdateColors();

                if( KIGFX::VIEW* view = canvas->GetView() )
                {
                    if( KIGFX::PAINTER* painter = view->GetPainter() )
                    {
                        if( auto* rs = static_cast<KIGFX::PCB_RENDER_SETTINGS*>( painter->GetSettings() ) )
                            rs->SetDefaultFont( KIFONT::FONT::GetPreferredDefaultFontName() );
                    }

                    if( payload == "LIXTEEN_SYNC_PREFS" )
                    {
                        if( BOARD* brd = GetBoard() )
                        {
                            for( BOARD_ITEM* item : brd->Drawings() )
                            {
                                if( auto* txt = dynamic_cast<EDA_TEXT*>( item ) )
                                {
                                    txt->ClearRenderCache();
                                    txt->ClearBoundingBoxCache();
                                }
                            }
                            for( FOOTPRINT* fp : brd->Footprints() )
                            {
                                if( !fp )
                                    continue;
                                for( PCB_FIELD* f : fp->GetFields() )
                                {
                                    if( f )
                                    {
                                        f->ClearRenderCache();
                                        f->ClearBoundingBoxCache();
                                    }
                                }
                                for( BOARD_ITEM* item : fp->GraphicalItems() )
                                {
                                    if( auto* txt = dynamic_cast<EDA_TEXT*>( item ) )
                                    {
                                        txt->ClearRenderCache();
                                        txt->ClearBoundingBoxCache();
                                    }
                                }
                            }
                        }
                        view->UpdateAllItems( KIGFX::ALL );
                        view->RecacheAllItems();
                    }
                    else
                    {
                        view->UpdateAllLayersColor();
                        view->UpdateAllItems( KIGFX::COLOR );
                    }

                    view->MarkDirty();
                }
            }

            if( APPEARANCE_CONTROLS* ap = GetAppearancePanel() )
            {
                ap->OnColorThemeChanged();
                ap->OnDarkModeToggle();
                ap->Refresh();
            }

            if( EDA_3D_VIEWER_FRAME* viewer3D = Get3DViewerFrame() )
            {
                viewer3D->OnDarkModeToggle();
            }

            PrepareLayerIndicator();
            if( GetCanvas() )
                GetCanvas()->Refresh();

            payload = R"({"ok":true})";
            break;
        }

        if( payload.rfind( "LIXTEEN_OPEN_BOARD_SETUP:", 0 ) == 0 )
        {
            aHandled = true;
            const wxString initPage = wxString::FromUTF8( payload.substr( 25 ) );
            ShowBoardSetupDialog( initPage );
            payload = R"({"ok":true})";
            break;
        }

        if( payload.rfind( "LIXTEEN_RIGID_FLEX_ACTION:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json out = { { "ok", false } };
            BOARD* brd = GetBoard();
            if( !brd )
            {
                payload = out.dump();
                break;
            }

            const nlohmann::json req = nlohmann::json::parse( payload.substr( 26 ), nullptr, false );
            const std::string    act = ( req.is_object() && req.contains( "action" ) && req["action"].is_string() )
                                               ? req["action"].get<std::string>()
                                               : std::string();

            const BOX2I  edgeBox = brd->GetBoardEdgesBoundingBox();
            const double minXmm  = edgeBox.GetWidth() > 0 ? pcbIUScale.IUTomm( edgeBox.GetLeft() ) : 0.0;
            const double minYmm  = edgeBox.GetHeight() > 0 ? pcbIUScale.IUTomm( edgeBox.GetTop() ) : 0.0;
            const double maxXmm  = edgeBox.GetWidth() > 0 ? pcbIUScale.IUTomm( edgeBox.GetRight() ) : 60.0;
            const double maxYmm  = edgeBox.GetHeight() > 0 ? pcbIUScale.IUTomm( edgeBox.GetBottom() ) : 30.0;
            const double thickMm = pcbIUScale.IUTomm( brd->GetDesignSettings().GetBoardThickness() );
            const std::filesystem::path brdPath( brd->GetFileName().ToStdWstring() );

            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.utf8_str();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            auto collectObstacles = [&]() -> std::vector<lixteen::pcb::FlexBoardObstacleMm>
            {
                std::vector<lixteen::pcb::FlexBoardObstacleMm> obs;
                for( const FOOTPRINT* fp : brd->Footprints() )
                {
                    if( !fp ) continue;
                    const BOX2I fb = fp->GetBoundingBox();
                    obs.push_back( { toUtf8( fp->GetReference() ),
                                     pcbIUScale.IUTomm( fb.GetLeft() ), pcbIUScale.IUTomm( fb.GetTop() ),
                                     pcbIUScale.IUTomm( fb.GetRight() ), pcbIUScale.IUTomm( fb.GetBottom() ) } );
                }
                for( const PCB_TRACK* trk : brd->Tracks() )
                {
                    if( !trk || trk->Type() != PCB_VIA_T ) continue;
                    const BOX2I vb = trk->GetBoundingBox();
                    obs.push_back( { "Via(" + toUtf8( trk->GetNetname() ) + ")",
                                     pcbIUScale.IUTomm( vb.GetLeft() ), pcbIUScale.IUTomm( vb.GetTop() ),
                                     pcbIUScale.IUTomm( vb.GetRight() ), pcbIUScale.IUTomm( vb.GetBottom() ) } );
                }
                return obs;
            };

            auto refresh2dAnd3d = [&]()
            {
                if( PCB_DRAW_PANEL_GAL* canvas = GetCanvas() )
                {
                    if( KIGFX::VIEW* view = canvas->GetView() )
                    {
                        if( PCB_BOARD_OUTLINE* bo = brd->BoardOutline() )
                            view->Update( bo, KIGFX::GEOMETRY | KIGFX::APPEARANCE );
                        view->MarkDirty();
                    }
                    canvas->Refresh();
                }
                if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
                    v3d->ReloadRequest();
            };

            if( act == "detect" )
            {
                lixteen::pcb::FlexAutoDetectInput detIn;
                detIn.board_min_x_mm     = minXmm;
                detIn.board_min_y_mm     = minYmm;
                detIn.board_max_x_mm     = maxXmm;
                detIn.board_max_y_mm     = maxYmm;
                detIn.board_thickness_mm = thickMm;
                detIn.copper_layers      = brd->GetCopperLayerCount();
                detIn.board_name_hint    = toUtf8( brd->GetFileName() );

                const BOARD_STACKUP& stackup = brd->GetDesignSettings().GetStackupDescriptor();
                for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
                {
                    if( !item ) continue;
                    const std::string mat = toUtf8( item->GetMaterial() );
                    if( !mat.empty() )
                    {
                        if( !detIn.dielectric_material.empty() ) detIn.dielectric_material += " ";
                        detIn.dielectric_material += mat;
                    }
                }

                // Collect text notes on User/Eco/Comment layers for association with nearby shapes
                struct TextNote { PCB_LAYER_ID layer; BOX2I box; std::string text; };
                std::vector<TextNote> notes;
                for( const BOARD_ITEM* drw : brd->Drawings() )
                {
                    if( !drw ) continue;
                    if( drw->Type() == PCB_TEXT_T )
                    {
                        const auto* t = static_cast<const PCB_TEXT*>( drw );
                        notes.push_back( { t->GetLayer(), t->GetBoundingBox(), toUtf8( t->GetText() ) } );
                    }
                }

                auto nearNote = [&]( PCB_LAYER_ID aLyr, const BOX2I& aBox ) -> std::string
                {
                    BOX2I expanded = aBox;
                    expanded.Inflate( pcbIUScale.mmToIU( 4.0 ) );
                    std::string s;
                    for( const auto& n : notes )
                    {
                        if( n.layer == aLyr || expanded.Intersects( n.box ) )
                        {
                            if( !s.empty() ) s += " ";
                            s += n.text;
                        }
                    }
                    return s;
                };

                for( const BOARD_ITEM* drw : brd->Drawings() )
                {
                    if( !drw || drw->Type() != PCB_SHAPE_T ) continue;
                    const auto* shp = static_cast<const PCB_SHAPE*>( drw );
                    const PCB_LAYER_ID lid = shp->GetLayer();
                    if( lid == Edge_Cuts || IsCopperLayer( lid ) || lid == F_SilkS || lid == B_SilkS ||
                        lid == F_Mask || lid == B_Mask || lid == F_Paste || lid == B_Paste )
                        continue;

                    const BOX2I sb = shp->GetBoundingBox();
                    lixteen::pcb::FlexLayerPolygonHint h;
                    h.layer_name   = toUtf8( brd->GetLayerName( lid ) );
                    h.text_hint    = nearNote( lid, sb );
                    h.x0_mm        = pcbIUScale.IUTomm( sb.GetLeft() );
                    h.y0_mm        = pcbIUScale.IUTomm( sb.GetTop() );
                    h.x1_mm        = pcbIUScale.IUTomm( sb.GetRight() );
                    h.y1_mm        = pcbIUScale.IUTomm( sb.GetBottom() );
                    h.is_line_only = ( shp->GetShape() == SHAPE_T::SEGMENT );
                    detIn.layer_hints.push_back( std::move( h ) );
                }

                const auto det = lixteen::pcb::DetectRigidFlexFromHints( detIn );
                if( det.detected_flex && !brdPath.empty() )
                {
                    lixteen::pcb::SaveRigidFlexConfig( brdPath, det.config );
                    ++g_lixteenBoardSummaryRevision;
                    refresh2dAnd3d();
                }

                nlohmann::json drcArr = nlohmann::json::array();
                if( det.detected_flex )
                {
                    for( const auto& is : lixteen::pcb::EvaluateRigidFlexDrc( det.config, det.config.preview_fold_ratio,
                                                                              minXmm, minYmm, maxXmm, maxYmm, collectObstacles() ) )
                    {
                        drcArr.push_back( { { "severity", static_cast<int>( is.severity ) },
                                            { "code", is.code },
                                            { "message_zh", is.message_zh } } );
                    }
                }
                out = {
                    { "ok", true },
                    { "detected", det.detected_flex },
                    { "summary_zh", det.summary_zh },
                    { "config", nlohmann::json::parse( lixteen::pcb::SerializeRigidFlexConfigJson( det.config ), nullptr, false ) },
                    { "drc", std::move( drcArr ) }
                };
            }
            else if( act == "apply" && req.contains( "config" ) )
            {
                lixteen::pcb::RigidFlexConfig cfg;
                if( lixteen::pcb::DeserializeRigidFlexConfigJson( req["config"].dump(), cfg ) )
                {
                    const bool saved = !brdPath.empty() && lixteen::pcb::SaveRigidFlexConfig( brdPath, cfg );
                    ++g_lixteenBoardSummaryRevision;
                    refresh2dAnd3d();

                    nlohmann::json drcArr = nlohmann::json::array();
                    for( const auto& is : lixteen::pcb::EvaluateRigidFlexDrc( cfg, cfg.preview_fold_ratio,
                                                                              minXmm, minYmm, maxXmm, maxYmm, collectObstacles() ) )
                    {
                        drcArr.push_back( { { "severity", static_cast<int>( is.severity ) },
                                            { "code", is.code },
                                            { "message_zh", is.message_zh } } );
                    }
                    out = { { "ok", saved || brdPath.empty() }, { "saved", saved }, { "drc", std::move( drcArr ) } };
                }
            }
            else if( act == "pick_selection_rect" )
            {
                if( PCB_SELECTION_TOOL* selTool = m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr )
                {
                    const PCB_SELECTION& sel = selTool->GetSelection();
                    if( !sel.Empty() )
                    {
                        BOX2I sb = sel.GetBoundingBox();
                        out = {
                            { "ok", true },
                            { "x0_mm", pcbIUScale.IUTomm( sb.GetLeft() ) },
                            { "y0_mm", pcbIUScale.IUTomm( sb.GetTop() ) },
                            { "x1_mm", pcbIUScale.IUTomm( sb.GetRight() ) },
                            { "y1_mm", pcbIUScale.IUTomm( sb.GetBottom() ) }
                        };
                    }
                }
            }
            else if( act == "open_3d_preview" )
            {
                if( EDA_3D_VIEWER_FRAME* v3d = CreateAndShow3D_Frame() )
                {
                    v3d->ReloadRequest();
                    v3d->Raise();
                }
                out = { { "ok", true } };
            }

            payload = out.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SYNC_PCB_DNP_FROM_SCH:", 0 ) == 0 )
        {
            aHandled = true;
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 30 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false }, { "updated", 0 } };

            if( board && req.is_object() )
            {
                const std::string targetRef = req.value( "ref", std::string() );
                const bool        wantDnp   = req.value( "dnp", false );
                const std::string schValue  = req.value( "value", std::string() );

                if( !targetRef.empty() )
                {
                    const wxString targetRefWx = wxString::FromUTF8( targetRef );
                    const wxString origFldName = wxString::FromUTF8( lixteen::pcb::kLixteenOrigValueField );
                    BOARD_COMMIT   commit( this );
                    int            updated = 0;

                    for( FOOTPRINT* fp : board->Footprints() )
                    {
                        if( !fp || !fp->GetReference().IsSameAs( targetRefWx, false ) )
                            continue;

                        commit.Modify( fp );
                        const std::string curValStr = toUtf8( fp->GetValue() );
                        std::string savedOrig;
                        if( const PCB_FIELD* of = fp->GetField( origFldName ) )
                            savedOrig = toUtf8( of->GetText() );

                        std::string nextVal;
                        std::string nextSaved;
                        lixteen::pcb::FormatValueForNcState( curValStr, savedOrig, wantDnp, nextVal, nextSaved );
                        if( !schValue.empty() )
                            nextVal = schValue;

                        if( PCB_FIELD* of = fp->GetField( origFldName ) )
                        {
                            of->SetText( wxString::FromUTF8( nextSaved ) );
                            of->SetVisible( false );
                        }
                        else if( !nextSaved.empty() )
                        {
                            auto* nf = new PCB_FIELD( fp, FIELD_T::USER, origFldName );
                            nf->SetText( wxString::FromUTF8( nextSaved ) );
                            nf->SetVisible( false );
                            fp->Add( nf );
                        }

                        if( !nextVal.empty() )
                            fp->SetValue( wxString::FromUTF8( nextVal ) );
                        fp->SetDNP( wantDnp );
                        fp->SetExcludedFromBOM( wantDnp );
                        fp->SetExcludedFromPosFiles( wantDnp );
                        ++updated;

                        if( GetCanvas() && GetCanvas()->GetView() )
                            GetCanvas()->GetView()->Update( fp, KIGFX::ALL );
                    }

                    if( updated > 0 )
                    {
                        commit.Push( wxString::FromUTF8( "原理图同步器件不贴装 (NC) 状态" ) );
                        OnModify();
                        if( GetCanvas() )
                            GetCanvas()->Refresh();
                        if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
                            v3d->ReloadRequest();
                        UpdateProperties();
                    }
                    reply["ok"]      = ( updated > 0 );
                    reply["updated"] = updated;
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_QUERY_PCB_PREFS" )
        {
            aHandled = true;
            nlohmann::json reply;
            reply["ok"] = false;
            if( PCBNEW_SETTINGS* cfg = GetPcbNewSettings() )
            {
                auto* winCfg = GetWindowSettings( cfg );
                reply["ok"] = true;
                reply["op_track_pct"] = static_cast<int>( std::lround( ( 1.0 - cfg->m_Display.m_DefaultTrackOpacity ) * 100.0 ) );
                reply["op_via_pct"] = static_cast<int>( std::lround( ( 1.0 - cfg->m_Display.m_DefaultViaOpacity ) * 100.0 ) );
                reply["op_pad_pct"] = static_cast<int>( std::lround( ( 1.0 - cfg->m_Display.m_DefaultPadOpacity ) * 100.0 ) );
                reply["op_zone_pct"] = static_cast<int>( std::lround( ( 1.0 - cfg->m_Display.m_DefaultZoneOpacity ) * 100.0 ) );
                reply["op_shape_pct"] = static_cast<int>( std::lround( ( 1.0 - cfg->m_Display.m_DefaultFilledShapeOpacity ) * 100.0 ) );
                reply["op_image_pct"] = static_cast<int>( std::lround( ( 1.0 - cfg->m_Display.m_DefaultImageOpacity ) * 100.0 ) );
                reply["override_all_opacity"] = cfg->m_Display.m_OverrideAllBoardOpacity;
                reply["net_names"] = cfg->m_Display.m_NetNames;
                reply["track_clearance_mode"] = static_cast<int>( cfg->m_Display.m_TrackClearance );
                reply["curved_ratsnest"] = cfg->m_Display.m_DisplayRatsnestLinesCurved;
                reply["pad_numbers"] = cfg->m_ViewersDisplay.m_DisplayPadNumbers;
                reply["live_3d_refresh"] = cfg->m_Display.m_Live3DRefresh;
                reply["display_origin"] = static_cast<int>( cfg->m_Display.m_DisplayOrigin );
                reply["invert_y_axis"] = cfg->m_Display.m_DisplayInvertYAxis;
                reply["polar_coords"] = cfg->m_PolarCoords;
                reply["magnetic_pads"] = static_cast<int>( cfg->m_MagneticItems.pads );
                reply["magnetic_tracks"] = static_cast<int>( cfg->m_MagneticItems.tracks );
                reply["track_drag_action"] = static_cast<int>( cfg->m_TrackDragAction );
                reply["flip_direction"] = static_cast<int>( cfg->m_FlipDirection );
                reply["ctrl_click_highlight"] = cfg->m_CtrlClickHighlight;
                reply["esc_clears_highlight"] = cfg->m_ESCClearsNetHighlight;
                reply["color_theme"] = cfg->m_ColorTheme.ToStdString();
                if( winCfg )
                {
                    reply["grid_show"] = winCfg->grid.show;
                    reply["grid_style"] = winCfg->grid.style;
                }
                if( BOARD* brd = GetBoard() )
                {
                    BOARD_DESIGN_SETTINGS& bds = brd->GetDesignSettings();
                    const ZONE_SETTINGS& zs = bds.GetDefaultZoneSettings();
                    const ZONE_CONNECTION pc = zs.GetPadConnection();
                    reply["pad_connection"] = ( pc == ZONE_CONNECTION::NONE ) ? 0
                                            : ( pc == ZONE_CONNECTION::FULL ) ? 2 : 1;
                    reply["spoke_width_mm"] = pcbIUScale.IUTomm( zs.m_ThermalReliefSpokeWidth );
                    reply["thermal_gap_mm"] = pcbIUScale.IUTomm( zs.m_ThermalReliefGap );
                    reply["min_width_mm"] = pcbIUScale.IUTomm( zs.m_ZoneMinThickness );
                    reply["clearance_mm"] = pcbIUScale.IUTomm( zs.m_ZoneClearance );
                    const ISLAND_REMOVAL_MODE im = zs.GetIslandRemovalMode();
                    reply["island_mode"] = ( im == ISLAND_REMOVAL_MODE::AREA ) ? 1
                                         : ( im == ISLAND_REMOVAL_MODE::NEVER ) ? 2 : 0;
                    const double iuPerMmSq = static_cast<double>( pcbIUScale.IU_PER_MM ) *
                                             static_cast<double>( pcbIUScale.IU_PER_MM );
                    reply["min_island_mm2"] = std::max( 0.1, static_cast<double>( zs.GetMinIslandArea() ) / iuPerMmSq );
                    reply["corner_style"] = zs.GetCornerSmoothingType();
                    reply["corner_radius_mm"] = pcbIUScale.IUTomm( zs.GetCornerRadius() );

                    auto serializeMeander = [&]( const PNS::MEANDER_SETTINGS& m ) -> nlohmann::json
                    {
                        return {
                            { "min_a_mm", pcbIUScale.IUTomm( m.m_minAmplitude ) },
                            { "max_a_mm", pcbIUScale.IUTomm( m.m_maxAmplitude ) },
                            { "spacing_mm", pcbIUScale.IUTomm( m.m_spacing ) },
                            { "step_mm", pcbIUScale.IUTomm( m.m_step ) },
                            { "radius_pct", m.m_cornerRadiusPercentage },
                            { "rounded", m.m_cornerStyle == PNS::MEANDER_STYLE_ROUND },
                            { "single_sided", m.m_singleSided },
                        };
                    };
                    reply["meander_single"] = serializeMeander( bds.m_SingleTrackMeanderSettings );
                    reply["meander_diff"]   = serializeMeander( bds.m_DiffPairMeanderSettings );
                    reply["meander_skew"]   = serializeMeander( bds.m_SkewMeanderSettings );
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_APPLY_PCB_PREFS:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply;
            reply["ok"] = false;
            const nlohmann::json req = nlohmann::json::parse(
                    payload.substr( sizeof( "LIXTEEN_APPLY_PCB_PREFS:" ) - 1 ), nullptr, false );
            if( req.is_object() && GetPcbNewSettings() )
            {
                PCBNEW_SETTINGS* cfg = GetPcbNewSettings();
                auto pctToOpacity = []( int aPct ) -> double
                {
                    return std::clamp( 1.0 - ( static_cast<double>( std::clamp( aPct, 0, 95 ) ) / 100.0 ), 0.05, 1.0 );
                };
                if( req.contains( "op_track_pct" ) )
                    cfg->m_Display.m_DefaultTrackOpacity = pctToOpacity( req["op_track_pct"].get<int>() );
                if( req.contains( "op_via_pct" ) )
                    cfg->m_Display.m_DefaultViaOpacity = pctToOpacity( req["op_via_pct"].get<int>() );
                if( req.contains( "op_pad_pct" ) )
                    cfg->m_Display.m_DefaultPadOpacity = pctToOpacity( req["op_pad_pct"].get<int>() );
                if( req.contains( "op_zone_pct" ) )
                    cfg->m_Display.m_DefaultZoneOpacity = pctToOpacity( req["op_zone_pct"].get<int>() );
                if( req.contains( "op_shape_pct" ) )
                    cfg->m_Display.m_DefaultFilledShapeOpacity = pctToOpacity( req["op_shape_pct"].get<int>() );
                if( req.contains( "op_image_pct" ) )
                    cfg->m_Display.m_DefaultImageOpacity = pctToOpacity( req["op_image_pct"].get<int>() );
                if( req.contains( "override_all_opacity" ) )
                    cfg->m_Display.m_OverrideAllBoardOpacity = req["override_all_opacity"].get<bool>();
                if( req.contains( "net_names" ) )
                    cfg->m_Display.m_NetNames = std::clamp( req["net_names"].get<int>(), 0, 3 );
                if( req.contains( "track_clearance_mode" ) )
                    cfg->m_Display.m_TrackClearance = static_cast<TRACK_CLEARANCE_MODE>( std::clamp( req["track_clearance_mode"].get<int>(), 0, 4 ) );
                if( req.contains( "curved_ratsnest" ) )
                    cfg->m_Display.m_DisplayRatsnestLinesCurved = req["curved_ratsnest"].get<bool>();
                if( req.contains( "pad_numbers" ) )
                    cfg->m_ViewersDisplay.m_DisplayPadNumbers = req["pad_numbers"].get<bool>();
                if( req.contains( "live_3d_refresh" ) )
                    cfg->m_Display.m_Live3DRefresh = req["live_3d_refresh"].get<bool>();
                if( req.contains( "display_origin" ) )
                    cfg->m_Display.m_DisplayOrigin = static_cast<PCB_DISPLAY_ORIGIN>( std::clamp( req["display_origin"].get<int>(), 0, 2 ) );
                if( req.contains( "invert_y_axis" ) )
                    cfg->m_Display.m_DisplayInvertYAxis = req["invert_y_axis"].get<bool>();
                if( req.contains( "polar_coords" ) )
                    cfg->m_PolarCoords = req["polar_coords"].get<bool>();
                if( req.contains( "magnetic_pads" ) )
                    cfg->m_MagneticItems.pads = static_cast<MAGNETIC_OPTIONS>( std::clamp( req["magnetic_pads"].get<int>(), 0, 2 ) );
                if( req.contains( "magnetic_tracks" ) )
                    cfg->m_MagneticItems.tracks = static_cast<MAGNETIC_OPTIONS>( std::clamp( req["magnetic_tracks"].get<int>(), 0, 2 ) );
                if( req.contains( "track_drag_action" ) )
                    cfg->m_TrackDragAction = static_cast<TRACK_DRAG_ACTION>( std::clamp( req["track_drag_action"].get<int>(), 0, 2 ) );
                if( req.contains( "flip_direction" ) )
                    cfg->m_FlipDirection = static_cast<FLIP_DIRECTION>( std::clamp( req["flip_direction"].get<int>(), 0, 1 ) );
                if( req.contains( "ctrl_click_highlight" ) )
                    cfg->m_CtrlClickHighlight = req["ctrl_click_highlight"].get<bool>();
                if( req.contains( "esc_clears_highlight" ) )
                    cfg->m_ESCClearsNetHighlight = req["esc_clears_highlight"].get<bool>();
                if( req.contains( "color_theme" ) && req["color_theme"].is_string() )
                {
                    const std::string ct = req["color_theme"].get<std::string>();
                    if( !ct.empty() )
                        cfg->m_ColorTheme = wxString::FromUTF8( ct );
                }
                if( auto* winCfg = GetWindowSettings( cfg ) )
                {
                    if( req.contains( "grid_show" ) )
                        winCfg->grid.show = req["grid_show"].get<bool>();
                    if( req.contains( "grid_style" ) )
                        winCfg->grid.style = std::clamp( req["grid_style"].get<int>(), 0, 2 );
                }

                if( BOARD* brd = GetBoard() )
                {
                    BOARD_DESIGN_SETTINGS& bds = brd->GetDesignSettings();
                    ZONE_SETTINGS zs = bds.GetDefaultZoneSettings();
                    if( req.contains( "pad_connection" ) )
                    {
                        const int pc = req["pad_connection"].get<int>();
                        zs.SetPadConnection( pc == 0 ? ZONE_CONNECTION::NONE
                                           : ( pc == 2 ? ZONE_CONNECTION::FULL : ZONE_CONNECTION::THERMAL ) );
                    }
                    if( req.contains( "spoke_width_mm" ) )
                        zs.m_ThermalReliefSpokeWidth = pcbIUScale.mmToIU( std::max( 0.05, req["spoke_width_mm"].get<double>() ) );
                    if( req.contains( "thermal_gap_mm" ) )
                        zs.m_ThermalReliefGap = pcbIUScale.mmToIU( std::max( 0.05, req["thermal_gap_mm"].get<double>() ) );
                    if( req.contains( "min_width_mm" ) )
                        zs.m_ZoneMinThickness = pcbIUScale.mmToIU( std::max( 0.05, req["min_width_mm"].get<double>() ) );
                    if( req.contains( "clearance_mm" ) )
                        zs.m_ZoneClearance = pcbIUScale.mmToIU( std::max( 0.05, req["clearance_mm"].get<double>() ) );
                    if( req.contains( "island_mode" ) )
                    {
                        const int im = req["island_mode"].get<int>();
                        zs.SetIslandRemovalMode( im == 1 ? ISLAND_REMOVAL_MODE::AREA
                                               : ( im == 2 ? ISLAND_REMOVAL_MODE::NEVER : ISLAND_REMOVAL_MODE::ALWAYS ) );
                    }
                    if( req.contains( "min_island_mm2" ) )
                    {
                        const double mm2 = std::max( 0.1, req["min_island_mm2"].get<double>() );
                        const double iuPerMmSq = static_cast<double>( pcbIUScale.IU_PER_MM ) *
                                                 static_cast<double>( pcbIUScale.IU_PER_MM );
                        zs.SetMinIslandArea( static_cast<long long int>( std::llround( mm2 * iuPerMmSq ) ) );
                    }
                    if( req.contains( "corner_style" ) )
                        zs.SetCornerSmoothingType( std::clamp( req["corner_style"].get<int>(), 0, 2 ) );
                    if( req.contains( "corner_radius_mm" ) )
                        zs.SetCornerRadius( pcbIUScale.mmToIU( std::max( 0.0, req["corner_radius_mm"].get<double>() ) ) );
                    bool boardChanged = zs != bds.GetDefaultZoneSettings();
                    if( boardChanged )
                        bds.SetDefaultZoneSettings( zs );

                    auto applyMeander = [&]( const char* aKey, PNS::MEANDER_SETTINGS& aDst )
                    {
                        if( !req.contains( aKey ) || !req[aKey].is_object() )
                            return;
                        auto values = [&]()
                        {
                            return std::make_tuple( aDst.m_minAmplitude, aDst.m_maxAmplitude,
                                                    aDst.m_spacing, aDst.m_step,
                                                    aDst.m_cornerRadiusPercentage,
                                                    aDst.m_cornerStyle, aDst.m_singleSided );
                        };
                        const auto before = values();
                        const auto& j = req[aKey];
                        if( j.contains( "min_a_mm" ) )
                            aDst.m_minAmplitude = pcbIUScale.mmToIU( std::max( 0.05, j["min_a_mm"].get<double>() ) );
                        if( j.contains( "max_a_mm" ) )
                            aDst.m_maxAmplitude = pcbIUScale.mmToIU( std::max( 0.10, j["max_a_mm"].get<double>() ) );
                        if( j.contains( "spacing_mm" ) )
                            aDst.m_spacing = pcbIUScale.mmToIU( std::max( 0.05, j["spacing_mm"].get<double>() ) );
                        if( j.contains( "step_mm" ) )
                            aDst.m_step = pcbIUScale.mmToIU( std::max( 0.01, j["step_mm"].get<double>() ) );
                        if( j.contains( "radius_pct" ) )
                            aDst.m_cornerRadiusPercentage = std::clamp( j["radius_pct"].get<int>(), 10, 100 );
                        if( j.contains( "rounded" ) )
                            aDst.m_cornerStyle = j["rounded"].get<bool>() ? PNS::MEANDER_STYLE_ROUND : PNS::MEANDER_STYLE_CHAMFER;
                        if( j.contains( "single_sided" ) )
                            aDst.m_singleSided = j["single_sided"].get<bool>();
                        boardChanged |= before != values();
                    };
                    applyMeander( "meander_single", bds.m_SingleTrackMeanderSettings );
                    applyMeander( "meander_diff",   bds.m_DiffPairMeanderSettings );
                    applyMeander( "meander_skew",   bds.m_SkewMeanderSettings );

                    if( cfg->m_Display.m_OverrideAllBoardOpacity )
                    {
                        PCB_DISPLAY_OPTIONS opts = GetDisplayOptions();
                        opts.m_TrackOpacity       = std::clamp( cfg->m_Display.m_DefaultTrackOpacity, 0.0, 1.0 );
                        opts.m_ViaOpacity         = std::clamp( cfg->m_Display.m_DefaultViaOpacity, 0.0, 1.0 );
                        opts.m_PadOpacity         = std::clamp( cfg->m_Display.m_DefaultPadOpacity, 0.0, 1.0 );
                        opts.m_ZoneOpacity        = std::clamp( cfg->m_Display.m_DefaultZoneOpacity, 0.0, 1.0 );
                        opts.m_FilledShapeOpacity = std::clamp( cfg->m_Display.m_DefaultFilledShapeOpacity, 0.0, 1.0 );
                        opts.m_ImageOpacity       = std::clamp( cfg->m_Display.m_DefaultImageOpacity, 0.0, 1.0 );
                        Prj().GetLocalSettings().m_HasCustomOpacity = false;
                        SetDisplayOptions( opts );
                    }
                    if( boardChanged )
                        OnModify();
                }

                if( TOOL_MANAGER* tm = GetToolManager() )
                {
                    if( auto* rt = tm->GetTool<ROUTER_TOOL>(); rt && rt->Router() )
                    {
                        PNS::ROUTING_SETTINGS& rs = rt->Router()->Settings();
                        if( req.contains( "pns_obstacle_mode" ) )
                        {
                            const int m = req["pns_obstacle_mode"].get<int>();
                            rs.SetMode( m == 0 ? PNS::RM_MarkObstacles
                                      : ( m == 1 ? PNS::RM_Walkaround : PNS::RM_Shove ) );
                        }
                        if( req.contains( "pns_remove_loops" ) )
                        {
                            rs.SetRemoveLoops( req["pns_remove_loops"].get<bool>() );
                        }
                        if( req.contains( "pns_corner_mode" ) )
                        {
                            const int cm = req["pns_corner_mode"].get<int>();
                            rs.SetFreeAngleMode( false );
                            if( cm == 1 )
                                rs.SetCornerMode( DIRECTION_45::CORNER_MODE::ROUNDED_45 );
                            else if( cm == 2 )
                                rs.SetCornerMode( DIRECTION_45::CORNER_MODE::MITERED_90 );
                            else
                                rs.SetCornerMode( DIRECTION_45::CORNER_MODE::MITERED_45 );
                        }
                    }
                }

                Pgm().GetSettingsManager().Save( cfg );
                CommonSettingsChanged( 0 );
                if( GetCanvas() )
                {
                    GetCanvas()->Refresh();
                }
                reply["ok"] = true;
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SET_MEANDER_RULES:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply;
            reply["ok"] = false;
            const nlohmann::json req = nlohmann::json::parse(
                    payload.substr( sizeof( "LIXTEEN_SET_MEANDER_RULES:" ) - 1 ), nullptr, false );
            if( req.is_object() && GetBoard() )
            {
                BOARD*                 brd = GetBoard();
                BOARD_DESIGN_SETTINGS& bds = brd->GetDesignSettings();

                const std::string modeStr = req.value( "mode", "single" );
                PNS::MEANDER_SETTINGS& dst = ( modeStr == "diff" ) ? bds.m_DiffPairMeanderSettings
                                           : ( modeStr == "skew" ) ? bds.m_SkewMeanderSettings
                                                                   : bds.m_SingleTrackMeanderSettings;

                auto applyFields = [&]( PNS::MEANDER_SETTINGS& s )
                {
                    if( req.contains( "min_amp_mm" ) )
                        s.m_minAmplitude = pcbIUScale.mmToIU( std::max( 0.05, req["min_amp_mm"].get<double>() ) );
                    if( req.contains( "max_amp_mm" ) )
                        s.m_maxAmplitude = pcbIUScale.mmToIU( std::max( 0.10, req["max_amp_mm"].get<double>() ) );
                    if( s.m_maxAmplitude < s.m_minAmplitude )
                        s.m_maxAmplitude = s.m_minAmplitude;
                    if( req.contains( "spacing_mm" ) )
                        s.m_spacing = pcbIUScale.mmToIU( std::max( 0.05, req["spacing_mm"].get<double>() ) );
                    if( req.contains( "step_mm" ) )
                        s.m_step = pcbIUScale.mmToIU( std::max( 0.01, req["step_mm"].get<double>() ) );
                    if( req.contains( "radius_pct" ) )
                        s.m_cornerRadiusPercentage = std::clamp( req["radius_pct"].get<int>(), 10, 100 );
                    if( req.contains( "corner_style" ) && req["corner_style"].is_string() )
                    {
                        const std::string cs = req["corner_style"].get<std::string>();
                        if( cs == "chamfer" ) s.m_cornerStyle = PNS::MEANDER_STYLE_CHAMFER;
                        else if( cs == "sawtooth" ) s.m_cornerStyle = PNS::MEANDER_STYLE_SAWTOOTH;
                        else s.m_cornerStyle = PNS::MEANDER_STYLE_ROUND;
                    }
                    if( req.contains( "single_sided" ) )
                        s.m_singleSided = req["single_sided"].get<bool>();

                    if( req.contains( "unconstrained" ) && req["unconstrained"].get<bool>() )
                    {
                        s.m_overrideCustomRules = false;
                        if( modeStr == "skew" )
                            s.SetTargetSkew( PNS::MEANDER_SETTINGS::SKEW_UNCONSTRAINED );
                        else
                            s.SetTargetLength( PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED );
                    }
                    else if( req.contains( "target_length_mm" ) )
                    {
                        const double tgtMm = req["target_length_mm"].get<double>();
                        const double tolMm = std::max( 0.01, req.value( "tolerance_mm", 0.10 ) );
                        s.m_isTimeDomain = false;
                        if( modeStr == "skew" )
                        {
                            const int optIU = pcbIUScale.mmToIU( tgtMm );
                            const int tolIU = pcbIUScale.mmToIU( tolMm );
                            s.m_targetSkew.SetMin( optIU - tolIU );
                            s.m_targetSkew.SetOpt( optIU );
                            s.m_targetSkew.SetMax( optIU + tolIU );
                            s.m_overrideCustomRules = true;
                        }
                        else if( tgtMm > 0.05 )
                        {
                            const long long optIU = pcbIUScale.mmToIU( tgtMm );
                            const long long tolIU = pcbIUScale.mmToIU( tolMm );
                            s.m_targetLength.SetMin( std::max<long long>( 0, optIU - tolIU ) );
                            s.m_targetLength.SetOpt( optIU );
                            s.m_targetLength.SetMax( optIU + tolIU );
                            s.m_overrideCustomRules = true;
                        }
                        else
                        {
                            s.SetTargetLength( PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED );
                            s.m_overrideCustomRules = false;
                        }
                    }
                };

                applyFields( dst );

                // If user is editing an already-placed selected PCB_TUNING_PATTERN, update & regenerate it live!
                if( m_toolManager )
                {
                    if( DRAWING_TOOL* dt = m_toolManager->GetTool<DRAWING_TOOL>();
                        dt && dt->GetActiveTuningPattern() )
                    {
                        applyFields( dt->GetActiveTuningPattern()->GetSettings() );
                    }
                    else if( PCB_SELECTION_TOOL* st = m_toolManager->GetTool<PCB_SELECTION_TOOL>();
                             st && st->GetSelection().GetSize() == 1 )
                    {
                        EDA_ITEM* firstSel = st->GetSelection().Front();
                        if( firstSel && firstSel->Type() == PCB_GENERATOR_T )
                        {
                            if( auto* pat = dynamic_cast<PCB_TUNING_PATTERN*>( firstSel ) )
                            {
                                if( auto* genTool = m_toolManager->GetTool<GENERATOR_TOOL>() )
                                {
                                    BOARD_COMMIT commit( this );
                                    commit.Modify( pat );
                                    applyFields( pat->GetSettings() );
                                    pat->EditStart( genTool, brd, &commit );
                                    pat->Update( genTool, brd, &commit );
                                    pat->EditFinish( genTool, brd, &commit );
                                    commit.Push( wxS( "更新蛇形等长规则" ) );
                                    brd->BuildConnectivity();
                                }
                            }
                        }
                    }
                }

                OnModify();
                if( GetCanvas() )
                {
                    if( auto* v = GetCanvas()->GetView() )
                        v->UpdateItems();
                    GetCanvas()->Refresh();
                }
                reply["ok"] = true;
            }
            payload = reply.dump();
            break;
        }

        break;
    } while( false );
}
