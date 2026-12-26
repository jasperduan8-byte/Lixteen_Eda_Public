#include "pcb_mail_shared.h"
#include <wx/tokenzr.h>
#include <board.h>
#include <board_commit.h>
#include <board_design_settings.h>
#include <connectivity/connectivity_data.h>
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
#include <lixteen/pcb/drc_check_profile.h>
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
#include <pcb_dimension.h>
#include <pcb_shape.h>
#include <pcb_text.h>
#include <gr_text.h>
#include <view/view.h>
#include <preview_items/ruler_item.h>
#include "../lixteen_pcb_text_runtime.h"
#include <progress_reporter.h>
#include <lixteen/agent/agent_core.h>
#include <drc/drc_engine.h>
#include <drc/drc_run_observer.h>
#include <lixteen/pcb/drc_run_record.h>
#include <chrono>
#include <filesystem>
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
#include <filesystem>
#include <lixteen/agent/pcb_synthesis.h>
#include <lixteen/contracts/cross_probe_contract.h>
#include <lixteen/agent/sch_synthesis.h>
#include <lixteen/cad/efficiency_ops.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <lixteen/sim/sim_types.h>
#include <view/view_overlay.h>
#include <unordered_map>
#include <unordered_set>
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
#include <widgets/wx_treebook.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace lixteen::pcb_mail;

void PCB_EDIT_FRAME::lixteenHandleRunCheckMail( std::string& payload )
{
    bool handled = false;
    lixteenHandlePcbSearchLocateMail( payload, handled );
    if( handled ) return;
    lixteenHandlePcbInspectorLayersMail( payload, handled );
    if( handled ) return;
    lixteenHandlePcbDocsExportMail( payload, handled );
    if( handled ) return;
    lixteenHandlePcbEditAiMail( payload, handled );
    if( handled ) return;
    lixteenHandlePcbModularLayoutMail( payload, handled );
    if( handled ) return;

    // Default fallback: run PCB DRC check (supports LIXTEEN_RUN_PCB_DRC:<profile>,
    // LIXTEEN_RUN_DRC_SELECTIVE:<json>, and LIXTEEN_COLLECT_EXISTING_PCB_DRC)
    BOARD* board = GetBoard();
    do
    {
        std::string impedanceSkipped;
        lixteen::pcb::DrcRunProfile runProfile;
        auto serializeCurrentMarkers =
                [&]( bool aIncludeUnconnected, bool aIncludeParity, bool aIncludeImpedance ) -> std::string
                {
                    std::vector<lixteen::workbench::DiagnosticEntry> entries;
                    if( !board )
                        return lixteen::workbench::SerializeEntriesPayload( entries );

                    auto collectProvider =
                            [&]( DRC_ITEMS_PROVIDER& aProvider, bool aForceUnconnected )
                            {
                                aProvider.SetSeverities( RPT_SEVERITY_ERROR | RPT_SEVERITY_WARNING );

                                for( int i = 0; i < aProvider.GetCount(); ++i )
                                {
                                    std::shared_ptr<RC_ITEM> rcItem = aProvider.GetItem( i );

                                    if( !rcItem )
                                        continue;

                                    PCB_MARKER* marker = dynamic_cast<PCB_MARKER*>( rcItem->GetParent() );

                                    if( marker && marker->IsExcluded() )
                                        continue;

                                    lixteen::workbench::DiagnosticEntry entry;
                                    entry.source = lixteen::workbench::DiagnosticSource::Drc;

                                    if( aForceUnconnected )
                                    {
                                        entry.severity = lixteen::workbench::DiagnosticSeverity::Unconnected;
                                    }
                                    else if( marker && marker->GetSeverity() == RPT_SEVERITY_WARNING )
                                    {
                                        entry.severity = lixteen::workbench::DiagnosticSeverity::Warning;
                                    }
                                    else
                                    {
                                        entry.severity = lixteen::workbench::DiagnosticSeverity::Error;
                                    }

                                    entry.code   = rcItem->GetSettingsKey().ToStdString();
                                    entry.title  = rcItem->GetErrorText( true ).ToUTF8().data();
                                    entry.detail = rcItem->GetErrorMessage( true ).ToUTF8().data();

                                    KIID        mainUuid   = rcItem->GetMainItemID();
                                    KIID        auxUuid    = rcItem->GetAuxItemID();
                                    KIID        targetUuid = ( mainUuid != niluuid ) ? mainUuid
                                                                                     : ( marker ? marker->GetUUID() : niluuid );
                                    BOARD_ITEM* resolved = ( targetUuid != niluuid )
                                                                   ? board->ResolveItem( targetUuid, true )
                                                                   : nullptr;

                                    PCB_LAYER_ID layer = UNDEFINED_LAYER;

                                    if( marker && marker->GetLayer() > UNDEFINED_LAYER )
                                        layer = marker->GetLayer();
                                    else if( resolved && resolved->GetLayerSet().any() )
                                        layer = resolved->GetLayerSet().Seq().front();

                                    VECTOR2I pos = marker ? marker->GetPosition()
                                                          : ( resolved ? resolved->GetPosition() : VECTOR2I( 0, 0 ) );

                                    wxString layerName = ( layer >= 0 && layer < PCB_LAYER_ID_COUNT )
                                                                 ? board->GetLayerName( layer )
                                                                 : wxString( "PCB" );
                                    wxString locStr = wxString::Format( "%s (%.2f, %.2f mm)", layerName,
                                                                        pcbIUScale.IUTomm( pos.x ),
                                                                        pcbIUScale.IUTomm( pos.y ) );

                                    auto ownerRef = []( BOARD_ITEM* item ) -> wxString {
                                        if( !item )
                                            return {};
                                        FOOTPRINT* fp = item->Type() == PCB_FOOTPRINT_T
                                                              ? static_cast<FOOTPRINT*>( item )
                                                              : item->GetParentFootprint();
                                        return fp ? fp->GetReference() : wxString();
                                    };
                                    const auto mainRef = ownerRef( resolved );
                                    const auto auxRef = ownerRef( auxUuid == niluuid ? nullptr
                                                                  : board->ResolveItem( auxUuid, true ) );
                                    if( !mainRef.empty() )
                                        locStr += " · " + mainRef;
                                    if( !auxRef.empty() && auxRef != mainRef )
                                        locStr += " · " + auxRef;
                                    entry.location             = locStr.ToUTF8().data();
                                    entry.target.document      = lixteen::workbench::DocumentKind::Pcb;
                                    entry.target.item_uuid     = ( targetUuid != niluuid ) ? targetUuid.AsString().ToStdString() : std::string();
                                    entry.target.aux_item_uuid = ( auxUuid != niluuid ) ? auxUuid.AsString().ToStdString() : std::string();
                                    entry.target.layer_id      = static_cast<int>( layer );
                                    entry.target.pos_x_iu      = pos.x;
                                    entry.target.pos_y_iu      = pos.y;

                                    entries.push_back( std::move( entry ) );
                                }
                            };

                    DRC_ITEMS_PROVIDER markersProvider( board, MARKER_BASE::MARKER_DRC,
                                                        MARKER_BASE::MARKER_DRAWING_SHEET );
                    DRC_ITEMS_PROVIDER ratsnestProvider( board, MARKER_BASE::MARKER_RATSNEST );
                    DRC_ITEMS_PROVIDER parityProvider( board, MARKER_BASE::MARKER_PARITY );

                    collectProvider( markersProvider, false );
                    if( aIncludeUnconnected )
                        collectProvider( ratsnestProvider, true );
                    if( aIncludeParity )
                        collectProvider( parityProvider, false );

                    if( aIncludeImpedance )
                    {
                        for( auto& impEntry : LixteenEvaluateBoardImpedanceDrc( board, Prj(), &impedanceSkipped ) )
                            entries.push_back( std::move( impEntry ) );
                    }
                    return lixteen::workbench::SerializeEntriesPayload( entries );
                };

        if( payload == "LIXTEEN_COLLECT_EXISTING_PCB_DRC" )
        {
            payload = serializeCurrentMarkers( true, true, false );
            break;
        }

        bool                            isSelective          = false;
        bool                            useDisabledSet       = false;
        std::unordered_set<std::string> enabledProviders;
        std::unordered_set<std::string> disabledProviders;
        bool                            refillZones          = false;
        bool                            reportAllTrackErrors = false;
        bool                            testFootprints       = false;
        bool                            runImpedance         = true;
        bool                            runConnectivity      = true;
        bool                            runParity            = true;

        if( payload.rfind( "LIXTEEN_RUN_PCB_DRC:", 0 ) == 0 )
        {
            const lixteen::pcb::DrcRunProfile prof =
                    lixteen::pcb::DeserializeDrcRunProfileJson( payload.substr( 20 ) );
            runProfile           = prof;
            useDisabledSet       = true;
            disabledProviders    = lixteen::pcb::BuildDisabledDrcProviders( prof );
            refillZones          = prof.refill_zones;
            reportAllTrackErrors = prof.report_all_track_errors;
            runImpedance         = lixteen::pcb::IsDrcImpedanceCheckEnabled( prof );
            runConnectivity      = prof.IsItemEnabled( "connectivity" );
            const bool wantSchParity = lixteen::pcb::IsDrcSchematicParityEnabled( prof );
            const bool wantLibParity = prof.IsItemEnabled( "lib_parity" );
            testFootprints       = wantSchParity;
            runParity            = wantSchParity || wantLibParity;
        }
        else if( payload.rfind( "LIXTEEN_RUN_DRC_SELECTIVE:", 0 ) == 0 )
        {
            const nlohmann::json req = nlohmann::json::parse(
                    payload.substr( sizeof( "LIXTEEN_RUN_DRC_SELECTIVE:" ) - 1 ), nullptr, false );
            if( req.is_object() )
            {
                isSelective          = true;
                refillZones          = req.value( "refill_zones", false );
                reportAllTrackErrors = req.value( "report_all_track_errors", false );
                runImpedance         = req.value( "run_impedance", true );
                testFootprints       = req.value( "test_footprints", false );
                if( req.contains( "enabled_providers" ) && req["enabled_providers"].is_array() )
                {
                    for( const auto& item : req["enabled_providers"] )
                    {
                        if( item.is_string() )
                            enabledProviders.insert( item.get<std::string>() );
                    }
                }
                if( enabledProviders.count( "library_parity" ) > 0 ||
                    enabledProviders.count( "footprint checks" ) > 0 )
                {
                    testFootprints = true;
                }
                runConnectivity = ( enabledProviders.count( "connectivity" ) > 0 );
                runParity       = ( enabledProviders.count( "schematic_parity" ) > 0 || testFootprints );
            }
        }

        DRC_TOOL* drcTool = m_toolManager ? m_toolManager->GetTool<DRC_TOOL>() : nullptr;

        if( !board || !drcTool )
        {
            payload.clear();
            break;
        }

        ZONE_FILLER_TOOL* zoneFillerTool = m_toolManager->GetTool<ZONE_FILLER_TOOL>();

        if( zoneFillerTool && zoneFillerTool->IsBusy() )
        {
            lixteen::workbench::DiagnosticEntry busyEntry;
            busyEntry.source   = lixteen::workbench::DiagnosticSource::Drc;
            busyEntry.severity = lixteen::workbench::DiagnosticSeverity::Warning;
            busyEntry.code     = "zone_fill_busy";
            busyEntry.title    = "铺铜任务正在执行";
            busyEntry.detail   = "请等待当前铺铜完成后再运行 DRC 检查。";
            busyEntry.target.document = lixteen::workbench::DocumentKind::Pcb;
            payload = lixteen::workbench::SerializeEntriesPayload( { busyEntry } );
            break;
        }

        m_toolManager->RunAction( ACTIONS::selectionClear );

        if( GetCanvas() && GetCanvas()->GetView() )
        {
            for( PCB_MARKER* marker : board->Markers() )
                GetCanvas()->GetView()->Remove( marker );
        }

        board->RecordDRCExclusions();
        board->DeleteMARKERs( true, true );

        try
        {
            drcTool->GetDRCEngine()->InitEngine( GetDesignRulesPath() );
        }
        catch( const PARSE_ERROR& err )
        {
            lixteen::workbench::DiagnosticEntry ruleErr;
            ruleErr.source   = lixteen::workbench::DiagnosticSource::Drc;
            ruleErr.severity = lixteen::workbench::DiagnosticSeverity::Error;
            ruleErr.code     = "custom_rules_parse";
            ruleErr.title    = "自定义规则编译失败";
            ruleErr.detail   = err.What().ToUTF8().data();
            ruleErr.target.document = lixteen::workbench::DocumentKind::Pcb;
            payload = lixteen::workbench::SerializeEntriesPayload( { ruleErr } );
            break;
        }

        if( GetCanvas() )
            drcTool->GetDRCEngine()->SetDrawingSheet( GetCanvas()->GetDrawingSheet() );

        LIXTEEN_PCB_SILENT_PROGRESS_REPORTER reporter;
        struct ProviderFilterGuard
        {
            std::shared_ptr<DRC_ENGINE> engine;
            ~ProviderFilterGuard()
            {
                if( engine )
                {
                    engine->SetEnabledProviders( nullptr );
                    engine->ClearDisabledProviders();
                }
            }
        } filterGuard{ drcTool->GetDRCEngine() };

        if( isSelective )
            drcTool->GetDRCEngine()->SetEnabledProviders( &enabledProviders );
        if( useDisabledSet )
            drcTool->GetDRCEngine()->SetDisabledProviders( disabledProviders );

        DRC_RUN_OBSERVER observer;
        drcTool->RunTests( &reporter, refillZones, reportAllTrackErrors, testFootprints );

        if( GetCanvas() )
            GetCanvas()->Refresh();

        payload = serializeCurrentMarkers(
                ( !isSelective && !useDisabledSet ) || runConnectivity,
                ( !isSelective && !useDisabledSet ) || runParity,
                runImpedance );

        if( useDisabledSet )
        {
            lixteen::pcb::DrcExecutionEvidence facts;
            facts.providers = std::move( observer.finished );
            facts.finished = observer.complete;
            facts.refilled = observer.refilled;
            facts.impedance_evaluated = runImpedance && impedanceSkipped.empty();
            if( !impedanceSkipped.empty() )
                facts.exceptions["impedance"] = { impedanceSkipped == "没有可计算的走线段"
                                                   ? "not_applicable" : "missing_config", impedanceSkipped };
            auto& settings = board->GetDesignSettings();
            for( int code = DRCE_FIRST; code <= DRCE_LAST; ++code )
                if( settings.Ignore( code ) )
                    facts.ignored_codes.push_back( code );
            facts.outline_enabled = !settings.Ignore( DRCE_INVALID_OUTLINE );
            if( settings.Ignore( DRCE_CREEPAGE ) )
                facts.exceptions["creepage"] = { "ignored", "已忽略爬电违规" };
            else if( !drcTool->GetDRCEngine()->HasRulesForConstraintType( CREEPAGE_CONSTRAINT ) )
                facts.exceptions["creepage"] = { "missing_config", "未设爬电约束" };
            if( !observer.netlistFetched )
                facts.exceptions["sch_parity"] = { "failed", "没有获取原理图网表" };
            if( board->Footprints().empty() )
                facts.exceptions["lib_parity"] = { "not_applicable", "板上无封装" };

            auto record = lixteen::pcb::BuildDrcRunRecord( runProfile, facts );
            record["board_revision"] = board->GetTimeStamp();
            record["board"] = board->GetFileName().ToStdString( wxConvUTF8 );
            record["run_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch() ).count();
            std::error_code ec;
#ifdef _WIN32
            const std::filesystem::path rules( GetDesignRulesPath().ToStdWstring() );
#else
            const std::filesystem::path rules( GetDesignRulesPath().ToStdString( wxConvUTF8 ) );
#endif
            const auto stamp = std::filesystem::last_write_time( rules, ec );
            const std::int64_t rulesRev =
                    ec ? 0LL
                       : static_cast<std::int64_t>(
                                 std::chrono::duration_cast<std::chrono::nanoseconds>(
                                         stamp.time_since_epoch() )
                                         .count() );
            record["rules_path"] = GetDesignRulesPath().ToStdString( wxConvUTF8 );
            record["rules_revision"] = rulesRev;
            payload += lixteen::pcb::kDrcRecordPrefix + record.dump() + "\n";
        }
        break;
    } while( false );
}
