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
#include <wx/stdpaths.h>
#include <dialogs/dialog_export_step.h>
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
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace lixteen::pcb_mail;

void PCB_EDIT_FRAME::lixteenHandlePcbDocsExportMail( std::string& payload, bool& aHandled )
{
    BOARD* board = GetBoard();
    (void)board;
    do
    {
        if( payload == "LIXTEEN_LIST_MODIFIED_DOCS" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            nlohmann::json docs = nlohmann::json::array();
            if( GetBoard() && GetScreen() && GetScreen()->IsContentModified() )
            {
                const wxString fullPath = GetBoard()->GetFileName();
                wxFileName fn( fullPath );
                docs.push_back( {
                    { "id", toUtf8( fullPath ) },
                    { "name", toUtf8( fn.GetFullName() ) },
                    { "path", toUtf8( fullPath ) },
                    { "category", "PCB 文档" },
                } );
            }
            payload = nlohmann::json{ { "ok", true }, { "docs", std::move( docs ) } }.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_COMMIT_CLOSE_SAVE:", 0 ) == 0 )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            const nlohmann::json req = nlohmann::json::parse( payload.substr( 26 ), nullptr, false );
            std::set<std::string> savePaths;
            if( req.is_object() && req.contains( "save_paths" ) && req["save_paths"].is_array() )
            {
                for( const auto& sp : req["save_paths"] )
                {
                    if( sp.is_string() )
                        savePaths.insert( sp.get<std::string>() );
                }
            }

            bool ok = true;
            if( GetBoard() && GetScreen() && GetScreen()->IsContentModified() )
            {
                const wxString fullPath = GetBoard()->GetFileName();
                const std::string pathUtf8 = toUtf8( fullPath );
                if( savePaths.count( pathUtf8 ) > 0 )
                {
                    ok = SavePcbFile( fullPath, false, false );
                }
                else
                {
                    GetScreen()->SetContentModified( false );
                    LixteenClearSessionStageRedirect( fullPath, true );
                }
                UpdateTitle();
            }
            payload = nlohmann::json{ { "ok", ok } }.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_STAGE_MODIFIED_DOCS:", 0 ) == 0 )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            const nlohmann::json req = nlohmann::json::parse( payload.substr( 28 ), nullptr, false );
            const std::string stageDirUtf8 =
                    ( req.is_object() && req.contains( "stage_dir" ) && req["stage_dir"].is_string() )
                            ? req["stage_dir"].get<std::string>()
                            : std::string();
            const bool clearDirty = req.is_object() ? req.value( "clear_dirty", true ) : true;

            nlohmann::json stagedDocs = nlohmann::json::array();
            nlohmann::json cleanPaths = nlohmann::json::array();
            bool           ok         = true;

            if( !stageDirUtf8.empty() && GetBoard() && GetScreen() )
            {
                const wxString    fullPath = GetBoard()->GetFileName();
                const std::string pathUtf8 = toUtf8( fullPath );

                if( !pathUtf8.empty() )
                {
                    if( !GetScreen()->IsContentModified() )
                    {
                        LixteenClearSessionStageRedirect( fullPath, true );
                        cleanPaths.push_back( pathUtf8 );
                    }
                    else
                    {
                        std::error_code ec;
                        const std::filesystem::path stageDir(
                                std::u8string( reinterpret_cast<const char8_t*>( stageDirUtf8.data() ),
                                               stageDirUtf8.size() ) );
                        std::filesystem::create_directories( stageDir, ec );

                        std::string normKey = pathUtf8;
                        for( char& ch : normKey )
                        {
                            if( ch == '/' ) ch = '\\';
                            ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );
                        }
                        const std::size_t h = std::hash<std::string>{}( normKey );
                        char              hexBuf[32];
                        std::snprintf( hexBuf, sizeof( hexBuf ), "pcb_%016llx.kicad_pcb",
                                       static_cast<unsigned long long>( h ) );
                        const std::filesystem::path stagedFs = stageDir / hexBuf;
                        const auto                  u8s      = stagedFs.u8string();
                        const std::string           stagedUtf8(
                                reinterpret_cast<const char*>( u8s.data() ), u8s.size() );
                        const wxString stagedWx =
                                wxString::FromUTF8( stagedUtf8.data(), stagedUtf8.size() );

                        try
                        {
                            IO_RELEASER<PCB_IO> pi( PCB_IO_MGR::FindPlugin( PCB_IO_MGR::KICAD_SEXP ) );
                            if( pi )
                            {
                                pi->SaveBoard( stagedWx, GetBoard(), nullptr );
                                LixteenSetSessionStageRedirect( fullPath, stagedWx );
                                if( clearDirty )
                                    GetScreen()->SetContentModified( false );

                                wxFileName fn( fullPath );
                                stagedDocs.push_back( {
                                    { "name", toUtf8( fn.GetFullName() ) },
                                    { "path", pathUtf8 },
                                    { "staged_path", stagedUtf8 },
                                    { "category", "PCB 文档" },
                                } );
                            }
                            else
                            {
                                ok = false;
                            }
                        }
                        catch( ... )
                        {
                            ok = false;
                        }
                    }
                }
            }

            payload = nlohmann::json{
                { "ok", ok },
                { "staged", std::move( stagedDocs ) },
                { "clean_paths", std::move( cleanPaths ) },
            }.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_EXPORT_FAB:", 0 ) == 0 )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            const nlohmann::json req   = nlohmann::json::parse( payload.substr( 19 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false } };

            if( !board )
            {
                reply["error"] = "当前 PCB 编辑器尚未加载板卡对象";
                payload        = reply.dump();
                break;
            }

            const std::string outDirU8     = req.is_object() ? req.value( "output_dir", std::string() ) : std::string();
            const bool        useProtel    = req.is_object() ? req.value( "protel_extensions", true ) : true;
            const bool        createJob    = req.is_object() ? req.value( "create_gerber_job", !useProtel ) : !useProtel;
            const bool        refillZones  = req.is_object() ? req.value( "refill_zones", true ) : true;

            if( outDirU8.empty() )
            {
                reply["error"] = "输出目录 output_dir 不能为空";
                payload        = reply.dump();
                break;
            }

            const wxString outDirWx = wxString::FromUTF8( outDirU8 );
            const std::filesystem::path outDirPath( outDirWx.wc_str() );
            std::error_code ec;
            std::filesystem::create_directories( outDirPath, ec );

            // Clean any previous fab output inside the dedicated gerber staging dir
            if( !ec )
            {
                for( const auto& entry : std::filesystem::directory_iterator( outDirPath, ec ) )
                {
                    if( entry.is_regular_file( ec ) )
                    {
                        std::filesystem::remove( entry.path(), ec );
                    }
                }
            }

            if( refillZones && !board->Zones().empty() )
            {
                std::vector<ZONE*>                   allZones( board->Zones().begin(), board->Zones().end() );
                BOARD_COMMIT                         fillCommit( this );
                LIXTEEN_PCB_SILENT_PROGRESS_REPORTER reporter;
                ZONE_FILLER                          filler( board, &fillCommit );
                filler.SetProgressReporter( &reporter );
                filler.Fill( allZones, false, nullptr );
                fillCommit.Push( wxS( "Lixteen 制板导出重灌铜箔" ) );
                board->BuildConnectivity();
            }

            PCB_PLOT_PARAMS plotOpts = board->GetPlotOptions();
            plotOpts.SetFormat( PLOT_FORMAT::GERBER );
            plotOpts.SetOutputDirectory( outDirWx );
            plotOpts.SetUseGerberProtelExtensions( useProtel );
            plotOpts.SetUseGerberX2format( !useProtel );
            plotOpts.SetIncludeGerberNetlistInfo( !useProtel );
            plotOpts.SetCreateGerberJobFile( createJob );
            plotOpts.SetSubtractMaskFromSilk( true );
            plotOpts.SetPlotFrameRef( false );

            const LSET enabledLayers = board->GetEnabledLayers();
            const LSET techLayers( { F_Paste, B_Paste, F_SilkS, B_SilkS, F_Mask, B_Mask, Edge_Cuts } );
            const LSET layersToPlot  = ( ( enabledLayers & LSET::AllCuMask() ) | techLayers ) & enabledLayers;

            GERBER_JOBFILE_WRITER jobfileWriter( board );
            nlohmann::json        gerberFiles = nlohmann::json::array();
            wxString              boardFileName = board->GetFileName();
            if( boardFileName.IsEmpty() )
            {
                boardFileName = wxS( "board.kicad_pcb" );
            }

            for( PCB_LAYER_ID layer : layersToPlot.UIOrder() )
            {
                wxFileName      fn( boardFileName );
                const wxString  layerName = board->GetLayerName( layer );
                const wxString  fileExt   = useProtel ? GetGerberProtelExtension( layer )
                                                      : FILEEXT::GerberFileExtension;
                BuildPlotFileName( &fn, outDirWx, layerName, fileExt );
                wxString fullName = fn.GetFullName();

                LSEQ     plotSeq = { layer };
                PLOTTER* plotter = StartPlotBoard( board, &plotOpts, layer, layerName,
                                                   fn.GetFullPath(), wxEmptyString, wxEmptyString );
                if( plotter )
                {
                    PlotBoardLayers( board, plotter, plotSeq, plotOpts );
                    plotter->EndPlot();
                    delete plotter;
                    if( fn.FileExists() )
                    {
                        gerberFiles.push_back( toUtf8( fn.GetFullPath() ) );
                        jobfileWriter.AddGbrFile( layer, fullName );
                    }
                }
            }

            // Detect V-CUT score lines / callouts on user/comment scoring layers and export V-CUT Gerber into ZIP
            bool                     hasVcutGerber = false;
            std::vector<PCB_LAYER_ID> vcutLayers;
            auto addVcutLayerUnique = [&]( PCB_LAYER_ID aLay )
            {
                if( aLay == UNDEFINED_LAYER || layersToPlot[aLay] )
                    return;
                if( std::find( vcutLayers.begin(), vcutLayers.end(), aLay ) == vcutLayers.end() )
                    vcutLayers.push_back( aLay );
            };
            auto containsVcutKeyword = []( const wxString& aTxt ) -> bool
            {
                const wxString up = aTxt.Upper();
                return up.Contains( wxS( "V-CUT" ) ) || up.Contains( wxS( "VCUT" ) )
                       || up.Contains( wxS( "V_CUT" ) ) || up.Contains( wxS( "VSCORE" ) )
                       || up.Contains( wxS( "V-SCORE" ) );
            };

            const PCB_LAYER_ID kCandidateScoringLayers[] = {
                Cmts_User, Eco1_User, Eco2_User, User_1, User_2
            };
            for( PCB_LAYER_ID candLay : kCandidateScoringLayers )
            {
                if( containsVcutKeyword( board->GetLayerName( candLay ) ) )
                {
                    for( const BOARD_ITEM* dr : board->Drawings() )
                    {
                        if( dr && dr->GetLayer() == candLay )
                        {
                            addVcutLayerUnique( candLay );
                            break;
                        }
                    }
                }
            }
            for( const BOARD_ITEM* dr : board->Drawings() )
            {
                if( !dr )
                    continue;
                const PCB_LAYER_ID lay = dr->GetLayer();
                if( lay != Cmts_User && lay != Eco1_User && lay != Eco2_User
                    && lay != User_1 && lay != User_2 && lay != Dwgs_User )
                {
                    continue;
                }
                if( const auto* txt = dynamic_cast<const EDA_TEXT*>( dr ) )
                {
                    if( containsVcutKeyword( txt->GetShownText( false ) )
                        || containsVcutKeyword( txt->GetText() ) )
                    {
                        addVcutLayerUnique( lay );
                    }
                }
            }

            for( std::size_t vi = 0; vi < vcutLayers.size(); ++vi )
            {
                const PCB_LAYER_ID vLay  = vcutLayers[vi];
                wxFileName         vFn( boardFileName );
                const wxString     vSuffix = ( vcutLayers.size() == 1 )
                                                 ? wxString( wxT( "VCUT" ) )
                                                 : ( wxString( wxT( "VCUT_" ) ) + board->GetLayerName( vLay ) );
                BuildPlotFileName( &vFn, outDirWx, vSuffix, FILEEXT::GerberFileExtension );

                LSEQ     vSeq     = { vLay };
                PLOTTER* vPlotter = StartPlotBoard( board, &plotOpts, vLay, board->GetLayerName( vLay ),
                                                    vFn.GetFullPath(), wxEmptyString, wxEmptyString );
                if( vPlotter )
                {
                    PlotBoardLayers( board, vPlotter, vSeq, plotOpts );
                    vPlotter->EndPlot();
                    delete vPlotter;
                    if( vFn.FileExists() )
                    {
                        gerberFiles.push_back( toUtf8( vFn.GetFullPath() ) );
                        wxString vFullName = vFn.GetFullName();
                        jobfileWriter.AddGbrFile( vLay, vFullName );
                        hasVcutGerber = true;
                    }
                }
            }

            if( createJob )
            {
                wxFileName jobFn( boardFileName );
                BuildPlotFileName( &jobFn, outDirWx, wxT( "job" ), FILEEXT::GerberJobFileExtension );
                if( jobfileWriter.CreateJobFile( jobFn.GetFullPath() ) && jobFn.FileExists() )
                {
                    gerberFiles.push_back( toUtf8( jobFn.GetFullPath() ) );
                }
            }

            const VECTOR2I auxOrigin = plotOpts.GetUseAuxOrigin()
                                           ? board->GetDesignSettings().GetAuxOrigin()
                                           : VECTOR2I( 0, 0 );

            EXCELLON_WRITER drillWriter( board );
            drillWriter.SetFormat( true, EXCELLON_WRITER::DECIMAL_FORMAT );
            drillWriter.SetOptions( false, false, auxOrigin, false );
            drillWriter.SetRouteModeForOvalHoles( true );
            drillWriter.CreateDrillandMapFilesSet( outDirWx, true, false, nullptr );

            wxFileName rptFn( boardFileName );
            BuildPlotFileName( &rptFn, outDirWx, wxT( "drill" ), FILEEXT::ReportFileExtension );
            drillWriter.GenDrillReportFile( rptFn.GetFullPath(), nullptr );

            nlohmann::json drillFiles = nlohmann::json::array();
            for( const auto& entry : std::filesystem::directory_iterator( outDirPath, ec ) )
            {
                if( !entry.is_regular_file( ec ) )
                    continue;
                const std::string ext = toUtf8( wxString( entry.path().extension().c_str() ) );
                const std::string fnStr = toUtf8( wxString( entry.path().filename().c_str() ) );
                if( ext == ".drl" || ext == ".DRL" || fnStr.find( "-drill." ) != std::string::npos )
                {
                    drillFiles.push_back( toUtf8( wxString( entry.path().c_str() ) ) );
                }
            }

            const nlohmann::json components = CollectPcbFabComponentsJson( board, auxOrigin );

            const BOX2I bBox = board->GetBoardEdgesBoundingBox();
            reply["ok"]              = !gerberFiles.empty();
            reply["gerber_files"]    = gerberFiles;
            reply["drill_files"]     = drillFiles;
            reply["has_vcut_gerber"] = hasVcutGerber;
            reply["components"]      = components;
            reply["copper_layers"]   = board->GetCopperLayerCount();
            reply["board_width_mm"]  = pcbIUScale.IUTomm( bBox.GetWidth() );
            reply["board_height_mm"] = pcbIUScale.IUTomm( bBox.GetHeight() );
            if( gerberFiles.empty() )
            {
                reply["error"] = "未能生成任何 Gerber 图层文件";
            }

            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_LIST_PCB_LAYERS" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            nlohmann::json reply = { { "ok", false }, { "layers", nlohmann::json::array() } };
            if( BOARD* b = GetBoard() )
            {
                const LSET enabled = b->GetEnabledLayers();
                int        copperCount = 0;
                for( PCB_LAYER_ID lay : enabled.UIOrder() )
                {
                    const bool isCu = IsCopperLayer( lay );
                    if( isCu )
                        ++copperCount;

                    const bool includeTech =
                            ( lay == F_SilkS || lay == B_SilkS ||
                              lay == F_Fab || lay == B_Fab ||
                              lay == F_Mask || lay == B_Mask ||
                              lay == F_Paste || lay == B_Paste ||
                              lay == Edge_Cuts || lay == F_CrtYd ||
                              lay == B_CrtYd || lay == Dwgs_User );
                    if( !isCu && !includeTech )
                        continue;

                    std::string hexColor = "#64748b";
                    if( lay == F_Cu )        hexColor = "#e03e3e";
                    else if( lay == B_Cu )   hexColor = "#2563eb";
                    else if( isCu )          hexColor = "#d97706";
                    else if( lay == F_SilkS ) hexColor = "#0d9488";
                    else if( lay == B_SilkS ) hexColor = "#7c3aed";
                    else if( lay == F_Mask )  hexColor = "#ec4899";
                    else if( lay == B_Mask )  hexColor = "#a855f7";
                    else if( lay == Edge_Cuts ) hexColor = "#eab308";
                    else if( lay == F_CrtYd ) hexColor = "#f97316";
                    else if( lay == B_CrtYd ) hexColor = "#06b6d4";
                    else if( lay == Dwgs_User ) hexColor = "#6366f1";

                    reply["layers"].push_back( {
                            { "id", static_cast<int>( lay ) },
                            { "canonical", toUtf8( LSET::Name( lay ) ) },
                            { "label", toUtf8( b->GetLayerName( lay ) ) },
                            { "color", hexColor },
                            { "is_copper", isCu },
                    } );
                }
                reply["copper_count"] = copperCount;
                reply["ok"]           = true;
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_EXPORT_PCB_DOC:", 0 ) == 0 )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            const nlohmann::json req = nlohmann::json::parse(
                    payload.substr( sizeof( "LIXTEEN_EXPORT_PCB_DOC:" ) - 1 ), nullptr, false );
            nlohmann::json reply = { { "ok", false } };

            if( !board )
            {
                reply["error"] = "当前 PCB 编辑器尚未加载板卡对象";
                payload        = reply.dump();
                break;
            }

            const std::string kind      = req.is_object() ? req.value( "kind", std::string() ) : std::string();
            if( kind == "list_components" )
            {
                const PCB_PLOT_PARAMS& opts = board->GetPlotOptions();
                const VECTOR2I auxOrigin = opts.GetUseAuxOrigin()
                                               ? board->GetDesignSettings().GetAuxOrigin()
                                               : VECTOR2I( 0, 0 );
                reply["ok"]         = true;
                reply["components"] = CollectPcbFabComponentsJson( board, auxOrigin );
                payload             = reply.dump();
                break;
            }

            const std::string outFileU8 = req.is_object() ? req.value( "output_file", std::string() ) : std::string();
            if( kind.empty() || outFileU8.empty() )
            {
                reply["error"] = "导出类型或目标文件路径不能为空";
                payload        = reply.dump();
                break;
            }

            const wxString              outFileWx = wxString::FromUTF8( outFileU8 );
            const std::filesystem::path outPath( outFileWx.wc_str() );
            std::error_code             ec;
            if( outPath.has_parent_path() )
                std::filesystem::create_directories( outPath.parent_path(), ec );
            if( std::filesystem::exists( outPath, ec ) )
                std::filesystem::remove( outPath, ec );

            auto makePrintColorSettings = []() -> std::unique_ptr<COLOR_SETTINGS>
            {
                COLOR_SETTINGS* base = ::GetColorSettings( COLOR_SETTINGS::COLOR_BUILTIN_DEFAULT );
                if( !base )
                    return nullptr;
                auto cs = std::make_unique<COLOR_SETTINGS>( *base );
                cs->SetColor( LAYER_PCB_BACKGROUND, COLOR4D( 1.0, 1.0, 1.0, 1.0 ) );
                cs->SetColor( LAYER_DRAWINGSHEET,   COLOR4D( 0.25, 0.28, 0.34, 1.0 ) );
                cs->SetColor( Edge_Cuts,            COLOR4D( 0.08, 0.09, 0.12, 1.0 ) );
                cs->SetColor( Margin,               COLOR4D( 0.35, 0.20, 0.45, 1.0 ) );
                cs->SetColor( F_Fab,                COLOR4D( 0.09, 0.35, 0.72, 1.0 ) );
                cs->SetColor( B_Fab,                COLOR4D( 0.05, 0.45, 0.38, 1.0 ) );
                cs->SetColor( F_SilkS,              COLOR4D( 0.14, 0.16, 0.22, 1.0 ) );
                cs->SetColor( B_SilkS,              COLOR4D( 0.16, 0.38, 0.36, 1.0 ) );
                cs->SetColor( F_Cu,                 COLOR4D( 0.78, 0.16, 0.16, 1.0 ) );
                cs->SetColor( B_Cu,                 COLOR4D( 0.10, 0.38, 0.80, 1.0 ) );
                cs->SetColor( F_Mask,               COLOR4D( 0.58, 0.34, 0.08, 1.0 ) );
                cs->SetColor( B_Mask,               COLOR4D( 0.42, 0.18, 0.62, 1.0 ) );
                return cs;
            };

            try
            {
                if( kind == "assembly_refdes_pdf" )
                {
                    const bool includeValues = req.value( "include_values", false );
                    const bool blackAndWhite = req.value( "black_and_white", false );
                    const bool fitPage       = req.value( "fit_page", true );

                    struct ScopedRefVisibilityGuard
                    {
                        std::vector<FOOTPRINT*> restoredFps;
                        ~ScopedRefVisibilityGuard()
                        {
                            for( FOOTPRINT* fp : restoredFps )
                            {
                                if( fp )
                                    fp->Reference().SetVisible( false );
                            }
                        }
                    } refVisGuard;

                    for( FOOTPRINT* fp : board->Footprints() )
                    {
                        if( fp && !fp->Reference().GetText().IsEmpty() && !fp->Reference().IsVisible() )
                        {
                            fp->Reference().SetVisible( true );
                            refVisGuard.restoredFps.push_back( fp );
                        }
                    }

                    std::unique_ptr<COLOR_SETTINGS> printCs = makePrintColorSettings();
                    PCB_PLOT_PARAMS                 plotOpts = board->GetPlotOptions();
                    if( printCs )
                        plotOpts.SetColorSettings( printCs.get() );
                    plotOpts.SetFormat( PLOT_FORMAT::PDF );
                    plotOpts.SetBlackAndWhite( blackAndWhite );
                    plotOpts.SetPDFBackgroundColor( COLOR4D::UNSPECIFIED );
                    plotOpts.SetPlotFrameRef( true );
                    plotOpts.SetPlotReference( true );
                    plotOpts.SetPlotValue( includeValues );
                    plotOpts.SetPlotFPText( true );
                    plotOpts.SetSubtractMaskFromSilk( false );
                    plotOpts.SetCrossoutDNPFPsOnFabLayers( true );
                    plotOpts.SetSketchPadsOnFabLayers( true );
                    plotOpts.SetDrillMarksType( DRILL_MARKS::SMALL_DRILL_SHAPE );
                    plotOpts.SetAutoScale( fitPage );
                    if( !fitPage )
                        plotOpts.SetScale( 1.0 );
                    plotOpts.SetMirror( false );

                    PLOTTER* plotter = StartPlotBoard(
                            board, &plotOpts, F_Fab,
                            wxString::FromUTF8( "正面位号装配图 (Top)" ),
                            outFileWx,
                            wxString::FromUTF8( "正面位号装配图 (Top View)" ),
                            wxS( "/Top" ),
                            wxString::FromUTF8( "1. 正面位号装配图 (Top Assembly)" ),
                            wxS( "1" ), 2 );

                    if( !plotter )
                    {
                        reply["error"] = "无法创建 PCB 位号装配图 PDF 文件";
                    }
                    else
                    {
                        const LSEQ topSeq = { Edge_Cuts, F_Fab, F_SilkS };
                        PlotBoardLayers( board, plotter, topSeq, plotOpts );

                        // Page 2: Bottom assembly mirrored so physical bottom inspection matches left-to-right
                        plotOpts.SetMirror( true );
                        static_cast<PDF_PLOTTER*>( plotter )->ClosePage();
                        static_cast<PDF_PLOTTER*>( plotter )->StartPage(
                                wxS( "2" ), wxString::FromUTF8( "2. 背面镜像位号装配图 (Bottom Mirrored)" ) );
                        setupPlotterNewPDFPage(
                                plotter, board, &plotOpts,
                                wxString::FromUTF8( "背面位号装配图 (Bottom)" ),
                                wxString::FromUTF8( "背面镜像位号装配图 (Bottom Mirrored)" ),
                                wxS( "/Bottom" ), wxS( "2" ), 2 );

                        const LSEQ botSeq = { Edge_Cuts, B_Fab, B_SilkS };
                        PlotBoardLayers( board, plotter, botSeq, plotOpts );

                        plotter->EndPlot();
                        delete plotter->RenderSettings();
                        delete plotter;

                        std::error_code szEc;
                        const auto fsz = std::filesystem::exists( outPath, szEc )
                                                 ? std::filesystem::file_size( outPath, szEc )
                                                 : 0ULL;
                        reply["ok"]          = ( fsz > 0 );
                        reply["output_file"] = outFileU8;
                        reply["page_count"]  = 2;
                        reply["file_size"]   = static_cast<unsigned long long>( fsz );
                    }
                }
                else if( kind == "pcb_layered_pdf" )
                {
                    std::unique_ptr<COLOR_SETTINGS> printCs = makePrintColorSettings();
                    PCB_PLOT_PARAMS                 plotOpts = board->GetPlotOptions();
                    if( printCs )
                        plotOpts.SetColorSettings( printCs.get() );
                    plotOpts.SetFormat( PLOT_FORMAT::PDF );
                    plotOpts.SetBlackAndWhite( req.value( "black_and_white", false ) );
                    plotOpts.SetPDFBackgroundColor( COLOR4D::UNSPECIFIED );
                    plotOpts.m_PDFSingle   = true;
                    plotOpts.m_PDFMetadata = true;
                    plotOpts.SetMirror( false );
                    plotOpts.SetPlotFrameRef( true );
                    plotOpts.SetPlotReference( true );
                    plotOpts.SetPlotValue( true );
                    plotOpts.SetAutoScale( true );
                    plotOpts.SetDrillMarksType( DRILL_MARKS::SMALL_DRILL_SHAPE );

                    const LSET enabled = board->GetEnabledLayers();
                    LSEQ       layers;
                    for( PCB_LAYER_ID lay : enabled.UIOrder() )
                    {
                        if( IsCopperLayer( lay ) )
                            layers.push_back( lay );
                    }
                    for( PCB_LAYER_ID lay : { F_SilkS, B_SilkS, F_Mask, B_Mask } )
                    {
                        if( enabled.test( lay ) )
                            layers.push_back( lay );
                    }
                    if( layers.empty() )
                        layers = { F_Cu, B_Cu, Edge_Cuts };

                    const LSEQ         commonLayers = { Edge_Cuts };
                    WX_STRING_REPORTER reporter;
                    PCB_PLOTTER        pcbPlotter( board, &reporter, plotOpts );
                    const bool         plotOk = pcbPlotter.Plot( outFileWx, layers, commonLayers, false, true );

                    std::error_code szEc;
                    const auto fsz = std::filesystem::exists( outPath, szEc )
                                             ? std::filesystem::file_size( outPath, szEc )
                                             : 0ULL;
                    reply["ok"]          = plotOk && ( fsz > 0 );
                    reply["output_file"] = outFileU8;
                    reply["page_count"]  = static_cast<int>( layers.size() );
                    reply["file_size"]   = static_cast<unsigned long long>( fsz );
                    reply["log"]         = toUtf8( reporter.GetMessages() );
                    if( !reply["ok"].get<bool>() )
                    {
                        reply["error"] = reply["log"].get<std::string>().empty()
                                                 ? std::string( "PCB 分层 PDF 导出失败" )
                                                 : reply["log"].get<std::string>();
                    }
                }
                else if( kind == "pcb_custom_composites_pdf" )
                {
                    const bool blackAndWhite = req.value( "black_and_white", false );
                    const bool plotFrame     = req.value( "plot_frame", true );
                    const bool fitPage       = req.value( "fit_page", true );

                    if( !req.contains( "pages" ) || !req["pages"].is_array() || req["pages"].empty() )
                    {
                        reply["error"] = "未提供任何 PCB 组合层页面配置";
                    }
                    else
                    {
                        auto parseLayerName = [&]( const std::string& aName ) -> PCB_LAYER_ID
                        {
                            if( aName == "F.Cu" || aName == "Top" )             return F_Cu;
                            if( aName == "B.Cu" || aName == "Bottom" )          return B_Cu;
                            if( aName == "F.SilkS" || aName == "F.Silkscreen" || aName == "F.Silk" ) return F_SilkS;
                            if( aName == "B.SilkS" || aName == "B.Silkscreen" || aName == "B.Silk" ) return B_SilkS;
                            if( aName == "F.Fab" )                              return F_Fab;
                            if( aName == "B.Fab" )                              return B_Fab;
                            if( aName == "F.Mask" )                             return F_Mask;
                            if( aName == "B.Mask" )                             return B_Mask;
                            if( aName == "F.Paste" )                            return F_Paste;
                            if( aName == "B.Paste" )                            return B_Paste;
                            if( aName == "Edge.Cuts" )                          return Edge_Cuts;
                            if( aName == "F.CrtYd" || aName == "F.Courtyard" )  return F_CrtYd;
                            if( aName == "B.CrtYd" || aName == "B.Courtyard" )  return B_CrtYd;
                            if( aName == "Dwgs.User" || aName == "User.Drawings" ) return Dwgs_User;

                            const wxString wxName = wxString::FromUTF8( aName );
                            for( PCB_LAYER_ID lay : board->GetEnabledLayers().UIOrder() )
                            {
                                if( LSET::Name( lay ) == wxName || board->GetLayerName( lay ) == wxName )
                                    return lay;
                            }
                            return UNDEFINED_LAYER;
                        };

                        std::unique_ptr<COLOR_SETTINGS> printCs  = makePrintColorSettings();
                        PCB_PLOT_PARAMS                 plotOpts = board->GetPlotOptions();
                        if( printCs )
                            plotOpts.SetColorSettings( printCs.get() );
                        plotOpts.SetFormat( PLOT_FORMAT::PDF );
                        plotOpts.SetBlackAndWhite( blackAndWhite );
                        plotOpts.SetPDFBackgroundColor( COLOR4D::UNSPECIFIED );
                        plotOpts.SetPlotFrameRef( plotFrame );
                        plotOpts.SetPlotFPText( true );
                        plotOpts.SetSubtractMaskFromSilk( false );
                        plotOpts.SetCrossoutDNPFPsOnFabLayers( true );
                        plotOpts.SetSketchPadsOnFabLayers( true );
                        plotOpts.SetAutoScale( fitPage );
                        if( !fitPage )
                            plotOpts.SetScale( 1.0 );

                        const int totalPages = static_cast<int>( req["pages"].size() );
                        PLOTTER*  plotter    = nullptr;
                        int       plotted    = 0;

                        for( int idx = 0; idx < totalPages; ++idx )
                        {
                            const auto& pg = req["pages"][ static_cast<size_t>( idx ) ];
                            if( !pg.is_object() )
                                continue;

                            const std::string titleU8   = pg.value( "title", std::string( "PCB Page" ) );
                            const bool        showRef   = pg.value( "show_ref", true );
                            const bool        showVal   = pg.value( "show_val", false );
                            const bool        mirror    = pg.value( "mirror", false );
                            const bool        showDrill = pg.value( "show_drill", true );

                            LSEQ seq;
                            if( pg.contains( "layers" ) && pg["layers"].is_array() )
                            {
                                for( const auto& layJson : pg["layers"] )
                                {
                                    PCB_LAYER_ID lid = UNDEFINED_LAYER;
                                    if( layJson.is_number_integer() )
                                        lid = static_cast<PCB_LAYER_ID>( layJson.get<int>() );
                                    else if( layJson.is_string() )
                                        lid = parseLayerName( layJson.get<std::string>() );
                                    if( lid >= 0 && lid < PCB_LAYER_ID_COUNT )
                                        seq.push_back( lid );
                                }
                            }
                            if( seq.empty() )
                                seq.push_back( Edge_Cuts );

                            struct ScopedRefVis
                            {
                                std::vector<FOOTPRINT*> restored;
                                ~ScopedRefVis()
                                {
                                    for( FOOTPRINT* fp : restored )
                                        if( fp ) fp->Reference().SetVisible( false );
                                }
                            } refGuard;

                            if( showRef )
                            {
                                for( FOOTPRINT* fp : board->Footprints() )
                                {
                                    if( fp && !fp->Reference().GetText().IsEmpty() && !fp->Reference().IsVisible() )
                                    {
                                        fp->Reference().SetVisible( true );
                                        refGuard.restored.push_back( fp );
                                    }
                                }
                            }

                            plotOpts.SetPlotReference( showRef );
                            plotOpts.SetPlotValue( showVal );
                            plotOpts.SetMirror( mirror );
                            plotOpts.SetDrillMarksType( showDrill ? DRILL_MARKS::SMALL_DRILL_SHAPE
                                                                  : DRILL_MARKS::NO_DRILL_SHAPE );

                            const wxString titleWx = wxString::FromUTF8( titleU8 );
                            const wxString numWx   = wxString::Format( wxS( "%d" ), plotted + 1 );
                            const wxString bmWx    = wxString::Format( wxS( "%d. %s" ), plotted + 1, titleWx );
                            const wxString pathWx  = wxString::Format( wxS( "/Page%d" ), plotted + 1 );

                            if( !plotter )
                            {
                                plotter = StartPlotBoard( board, &plotOpts, seq.front(),
                                                          titleWx, outFileWx, titleWx,
                                                          pathWx, bmWx, numWx, totalPages );
                                if( !plotter )
                                    break;
                            }
                            else
                            {
                                static_cast<PDF_PLOTTER*>( plotter )->ClosePage();
                                static_cast<PDF_PLOTTER*>( plotter )->StartPage( numWx, bmWx );
                                setupPlotterNewPDFPage( plotter, board, &plotOpts,
                                                        titleWx, titleWx, pathWx, numWx, totalPages );
                            }

                            PlotBoardLayers( board, plotter, seq, plotOpts );
                            ++plotted;
                        }

                        if( !plotter )
                        {
                            reply["error"] = "无法创建 PCB 组合层 PDF 文件";
                        }
                        else
                        {
                            plotter->EndPlot();
                            delete plotter->RenderSettings();
                            delete plotter;

                            std::error_code szEc;
                            const auto fsz = std::filesystem::exists( outPath, szEc )
                                                     ? std::filesystem::file_size( outPath, szEc )
                                                     : 0ULL;
                            reply["ok"]          = ( fsz > 0 );
                            reply["output_file"] = outFileU8;
                            reply["page_count"]  = plotted;
                            reply["file_size"]   = static_cast<unsigned long long>( fsz );
                        }
                    }
                }
                else if( kind == "board_dxf" )
                {
                    const bool includeFabOutlines = req.value( "include_fab_outlines", true );
                    PCB_PLOT_PARAMS plotOpts = board->GetPlotOptions();
                    plotOpts.SetFormat( PLOT_FORMAT::DXF );
                    plotOpts.SetDXFPlotUnits( DXF_UNITS::MM );
                    plotOpts.SetDXFPlotPolygonMode( false );
                    plotOpts.SetDXFMultiLayeredExportOption( true );
                    plotOpts.SetPlotFrameRef( false );
                    plotOpts.SetDrillMarksType( DRILL_MARKS::FULL_DRILL_SHAPE );

                    LSEQ dxfLayers = { Edge_Cuts };
                    if( includeFabOutlines )
                    {
                        dxfLayers.push_back( Dwgs_User );
                        dxfLayers.push_back( F_Fab );
                        dxfLayers.push_back( B_Fab );
                    }

                    WX_STRING_REPORTER reporter;
                    PCB_PLOTTER        pcbPlotter( board, &reporter, plotOpts );
                    const bool         plotOk = pcbPlotter.Plot( outFileWx, dxfLayers, {}, false, true );

                    std::error_code szEc;
                    const auto fsz = std::filesystem::exists( outPath, szEc )
                                             ? std::filesystem::file_size( outPath, szEc )
                                             : 0ULL;
                    reply["ok"]          = plotOk && ( fsz > 0 );
                    reply["output_file"] = outFileU8;
                    reply["file_size"]   = static_cast<unsigned long long>( fsz );
                    reply["log"]         = toUtf8( reporter.GetMessages() );
                    if( !reply["ok"].get<bool>() )
                    {
                        reply["error"] = reply["log"].get<std::string>().empty()
                                                 ? std::string( "整板 2D 结构 DXF 导出失败" )
                                                 : reply["log"].get<std::string>();
                    }
                }
                else if( kind == "board_3d" )
                {
                    SHAPE_POLY_SET outline;
                    if( !BuildBoardPolygonOutlines( board, outline, pcbIUScale.mmToIU( 0.05 ),
                                                    pcbIUScale.mmToIU( 0.01 ), false ) )
                    {
                        reply["ok"] = false;
                        reply["error"] =
                                "当前 PCB 缺少闭合的 Edge.Cuts 板框轮廓，无法生成 3D 板体/STEP 模型。请先闭合板框后再导出。";
                    }
                    else
                    {
                        std::string fmt = req.value( "format", std::string( "step" ) );
                        for( char& ch : fmt )
                            ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );

                        const bool exportComponents = req.value( "export_components", true );
                        const bool includeDnp       = req.value( "include_dnp", false );
                        const bool exportCopper     = req.value( "export_copper", false );

                        bool        cliAttempted  = false;
                        bool        cliFinishedOk = false;
                        bool        cliEnvBootErr = false;
                        std::string cliLogUtf8;

#ifdef __WXMSW__
                        {
                            wxFileName cliFn( wxStandardPaths::Get().GetExecutablePath() );
                            cliFn.SetFullName( wxS( "kicad-cli.exe" ) );
                            if( cliFn.FileExists() )
                            {
                                wxString              stagedInputPath;
                                std::vector<wxString> tempFiles;
                                wxString              stageErrDetail;
                                const wxString        boardDiskPath = board->GetFileName();
                                const bool            needStage     = IsContentModified()
                                                                      || boardDiskPath.IsEmpty()
                                                                      || !wxFileExists( boardDiskPath );
                                wxString stageErr;
                                if( !boardDiskPath.IsEmpty() )
                                {
                                    stageErr = DIALOG_EXPORT_STEP::StageBoardForExport(
                                            boardDiskPath, needStage, board,
                                            stagedInputPath, tempFiles, stageErrDetail );
                                }

                                auto cleanupTempFiles = [&]()
                                {
                                    for( const wxString& tf : tempFiles )
                                    {
                                        if( !tf.IsEmpty() && wxFileExists( tf ) )
                                            wxRemoveFile( tf );
                                    }
                                };

                                if( stageErr.IsEmpty() && !stagedInputPath.IsEmpty() && wxFileExists( stagedInputPath ) )
                                {
                                    cliAttempted = true;
                                    const wxString fmtSub = ( fmt == "glb" ) ? wxS( "glb" )
                                                                             : ( fmt == "stl" ) ? wxS( "stl" )
                                                                                                : wxS( "step" );
                                    wxString cmd;
                                    cmd << wxS( "\"" ) << cliFn.GetFullPath() << wxS( "\" pcb export " ) << fmtSub
                                        << wxS( " --subst-models -f" );
                                    if( !exportComponents )
                                        cmd << wxS( " --no-components" );
                                    if( !includeDnp )
                                        cmd << wxS( " --no-dnp" );
                                    if( exportCopper )
                                        cmd << wxS( " --include-tracks --include-pads --include-zones" );
                                    cmd << wxS( " -o \"" ) << outFileWx << wxS( "\" \"" ) << stagedInputPath << wxS( "\"" );

                                    SECURITY_ATTRIBUTES sa{};
                                    sa.nLength        = sizeof( sa );
                                    sa.bInheritHandle = TRUE;
                                    HANDLE hRead = nullptr, hWrite = nullptr;
                                    if( ::CreatePipe( &hRead, &hWrite, &sa, 0 ) )
                                    {
                                        ::SetHandleInformation( hRead, HANDLE_FLAG_INHERIT, 0 );
                                        HANDLE hNulIn = ::CreateFileW( L"NUL", GENERIC_READ,
                                                                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                                       &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr );
                                        STARTUPINFOW si{};
                                        si.cb          = sizeof( si );
                                        si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
                                        si.wShowWindow = SW_HIDE;
                                        si.hStdInput   = ( hNulIn != INVALID_HANDLE_VALUE ) ? hNulIn : nullptr;
                                        si.hStdOutput  = hWrite;
                                        si.hStdError   = hWrite;
                                        PROCESS_INFORMATION pi{};
                                        std::wstring        cmdMutable( cmd.wc_str() );

                                        const BOOL created = ::CreateProcessW(
                                                nullptr, cmdMutable.data(), nullptr, nullptr, TRUE,
                                                CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi );
                                        if( hNulIn != INVALID_HANDLE_VALUE )
                                            ::CloseHandle( hNulIn );

                                        if( created )
                                        {
                                            ::CloseHandle( hWrite );
                                            hWrite = nullptr;

                                            std::string rawOut;
                                            char        buf[4096];
                                            DWORD       avail = 0, readBytes = 0;
                                            while( true )
                                            {
                                                while( ::PeekNamedPipe( hRead, nullptr, 0, nullptr, &avail, nullptr ) && avail > 0 )
                                                {
                                                    const DWORD toRead = std::min<DWORD>( avail, sizeof( buf ) );
                                                    if( ::ReadFile( hRead, buf, toRead, &readBytes, nullptr ) && readBytes > 0 )
                                                        rawOut.append( buf, readBytes );
                                                    else
                                                        break;
                                                }
                                                const DWORD waitRc = ::WaitForSingleObject( pi.hProcess, 35 );
                                                if( waitRc == WAIT_OBJECT_0 )
                                                    break;
                                                wxYieldIfNeeded();
                                            }
                                            while( ::PeekNamedPipe( hRead, nullptr, 0, nullptr, &avail, nullptr ) && avail > 0 )
                                            {
                                                const DWORD toRead = std::min<DWORD>( avail, sizeof( buf ) );
                                                if( ::ReadFile( hRead, buf, toRead, &readBytes, nullptr ) && readBytes > 0 )
                                                    rawOut.append( buf, readBytes );
                                                else
                                                    break;
                                            }

                                            DWORD exitCode = 1;
                                            ::GetExitCodeProcess( pi.hProcess, &exitCode );
                                            ::CloseHandle( pi.hProcess );
                                            ::CloseHandle( pi.hThread );
                                            ::CloseHandle( hRead );

                                            // kicad-cli on Windows may emit UTF-16LE bytes (with NUL high bytes) on console pipes.
                                            std::string decodedOut = rawOut;
                                            if( rawOut.size() >= 4 )
                                            {
                                                size_t nulCount = 0;
                                                for( size_t i = 1; i < rawOut.size(); i += 2 )
                                                {
                                                    if( rawOut[i] == '\0' )
                                                        ++nulCount;
                                                }
                                                if( nulCount * 3 >= rawOut.size() )
                                                {
                                                    const size_t wlen = rawOut.size() / 2;
                                                    const wchar_t* wptr = reinterpret_cast<const wchar_t*>( rawOut.data() );
                                                    const int need = ::WideCharToMultiByte(
                                                            CP_UTF8, 0, wptr, static_cast<int>( wlen ),
                                                            nullptr, 0, nullptr, nullptr );
                                                    if( need > 0 )
                                                    {
                                                        decodedOut.assign( static_cast<size_t>( need ), '\0' );
                                                        ::WideCharToMultiByte(
                                                                CP_UTF8, 0, wptr, static_cast<int>( wlen ),
                                                                decodedOut.data(), need, nullptr, nullptr );
                                                    }
                                                }
                                            }

                                            cliLogUtf8 = decodedOut;
                                            std::error_code szEc;
                                            const auto      fsz = std::filesystem::exists( outPath, szEc )
                                                                          ? std::filesystem::file_size( outPath, szEc )
                                                                          : 0ULL;
                                            if( fsz > 0 && exitCode == 0 )
                                            {
                                                cliFinishedOk = true;
                                            }
                                            else if( decodedOut.find( "Failed to load kiface" ) != std::string::npos
                                                     || decodedOut.find( "PYTHONHOME" ) != std::string::npos
                                                     || decodedOut.find( "filesystem encoding" ) != std::string::npos
                                                     || decodedOut.find( "schema file" ) != std::string::npos
                                                     || ( fsz == 0 && decodedOut.empty() && exitCode != 0 ) )
                                            {
                                                cliEnvBootErr = true;
                                            }
                                        }
                                        else
                                        {
                                            ::CloseHandle( hWrite );
                                            ::CloseHandle( hRead );
                                            cliEnvBootErr = true;
                                        }
                                    }
                                    cleanupTempFiles();
                                }
                            }
                        }
#else
                        {
                            wxFileName cliFn( wxStandardPaths::Get().GetExecutablePath() );
                            cliFn.SetFullName( wxS( "kicad-cli" ) );
                            if( cliFn.FileExists() )
                            {
                                wxString              stagedInputPath;
                                std::vector<wxString> tempFiles;
                                wxString              stageErrDetail;
                                const wxString        boardDiskPath = board->GetFileName();
                                const bool            needStage     = IsContentModified()
                                                                      || boardDiskPath.IsEmpty()
                                                                      || !wxFileExists( boardDiskPath );
                                wxString stageErr;
                                if( !boardDiskPath.IsEmpty() )
                                {
                                    stageErr = DIALOG_EXPORT_STEP::StageBoardForExport(
                                            boardDiskPath, needStage, board,
                                            stagedInputPath, tempFiles, stageErrDetail );
                                }

                                auto cleanupTempFiles = [&]()
                                {
                                    for( const wxString& tf : tempFiles )
                                    {
                                        if( !tf.IsEmpty() && wxFileExists( tf ) )
                                            wxRemoveFile( tf );
                                    }
                                };

                                if( stageErr.IsEmpty() && !stagedInputPath.IsEmpty() && wxFileExists( stagedInputPath ) )
                                {
                                    cliAttempted = true;
                                    const std::string cliPathUtf8    = toUtf8( cliFn.GetFullPath() );
                                    const std::string stagedUtf8     = toUtf8( stagedInputPath );
                                    const std::string fmtSubUtf8     = ( fmt == "glb" ) ? "glb"
                                                                                        : ( fmt == "stl" ) ? "stl"
                                                                                                           : "step";
                                    std::vector<std::string> argStrs = {
                                        cliPathUtf8, "pcb", "export", fmtSubUtf8, "--subst-models", "-f"
                                    };
                                    if( !exportComponents )
                                        argStrs.emplace_back( "--no-components" );
                                    if( !includeDnp )
                                        argStrs.emplace_back( "--no-dnp" );
                                    if( exportCopper )
                                    {
                                        argStrs.emplace_back( "--include-tracks" );
                                        argStrs.emplace_back( "--include-pads" );
                                        argStrs.emplace_back( "--include-zones" );
                                    }
                                    argStrs.emplace_back( "-o" );
                                    argStrs.push_back( outFileU8 );
                                    argStrs.push_back( stagedUtf8 );

                                    std::vector<char*> cargv;
                                    cargv.reserve( argStrs.size() + 1 );
                                    for( std::string& a : argStrs )
                                        cargv.push_back( a.data() );
                                    cargv.push_back( nullptr );

                                    int pipefd[2] = { -1, -1 };
                                    if( ::pipe( pipefd ) == 0 )
                                    {
                                        const pid_t pid = ::fork();
                                        if( pid == 0 )
                                        {
                                            ::close( pipefd[0] );
                                            const int devNull = ::open( "/dev/null", O_RDONLY );
                                            if( devNull >= 0 )
                                            {
                                                ::dup2( devNull, STDIN_FILENO );
                                                if( devNull > STDERR_FILENO )
                                                    ::close( devNull );
                                            }
                                            ::dup2( pipefd[1], STDOUT_FILENO );
                                            ::dup2( pipefd[1], STDERR_FILENO );
                                            if( pipefd[1] > STDERR_FILENO )
                                                ::close( pipefd[1] );
                                            ::execv( cliPathUtf8.c_str(), cargv.data() );
                                            ::_exit( 127 );
                                        }
                                        else if( pid > 0 )
                                        {
                                            ::close( pipefd[1] );
                                            const int flags = ::fcntl( pipefd[0], F_GETFL, 0 );
                                            if( flags >= 0 )
                                                ::fcntl( pipefd[0], F_SETFL, flags | O_NONBLOCK );

                                            std::string rawOut;
                                            char        buf[4096];
                                            bool        pipeOpen = true;
                                            int         status   = 0;
                                            bool        reaped   = false;

                                            auto drainPipe = [&]()
                                            {
                                                while( pipeOpen )
                                                {
                                                    const ssize_t n = ::read( pipefd[0], buf, sizeof( buf ) );
                                                    if( n > 0 )
                                                    {
                                                        rawOut.append( buf, static_cast<size_t>( n ) );
                                                    }
                                                    else if( n == 0 )
                                                    {
                                                        ::close( pipefd[0] );
                                                        pipefd[0] = -1;
                                                        pipeOpen  = false;
                                                    }
                                                    else if( errno == EINTR )
                                                    {
                                                        continue;
                                                    }
                                                    else if( errno == EAGAIN || errno == EWOULDBLOCK )
                                                    {
                                                        break;
                                                    }
                                                    else
                                                    {
                                                        ::close( pipefd[0] );
                                                        pipefd[0] = -1;
                                                        pipeOpen  = false;
                                                    }
                                                }
                                            };

                                            while( true )
                                            {
                                                if( pipeOpen )
                                                {
                                                    struct pollfd pfd{};
                                                    pfd.fd     = pipefd[0];
                                                    pfd.events = POLLIN | POLLHUP;
                                                    const int pr = ::poll( &pfd, 1, 35 );
                                                    if( pr > 0 )
                                                        drainPipe();
                                                }
                                                else
                                                {
                                                    ::poll( nullptr, 0, 35 );
                                                }

                                                const pid_t w = ::waitpid( pid, &status, WNOHANG );
                                                if( w == pid )
                                                {
                                                    reaped = true;
                                                    break;
                                                }
                                                else if( w < 0 && errno != EINTR )
                                                {
                                                    break;
                                                }
                                                wxYieldIfNeeded();
                                            }

                                            if( !reaped )
                                            {
                                                while( ::waitpid( pid, &status, 0 ) < 0 && errno == EINTR )
                                                {
                                                }
                                            }
                                            if( pipeOpen )
                                            {
                                                drainPipe();
                                                if( pipefd[0] >= 0 )
                                                    ::close( pipefd[0] );
                                            }

                                            const bool crashedBySignal = WIFSIGNALED( status );
                                            int        exitCode        = 1;
                                            if( WIFEXITED( status ) )
                                                exitCode = WEXITSTATUS( status );
                                            else if( crashedBySignal )
                                                exitCode = 128 + WTERMSIG( status );

                                            if( crashedBySignal && rawOut.empty() )
                                            {
                                                rawOut = "3D 导出子进程收到信号 "
                                                         + std::to_string( WTERMSIG( status ) )
                                                         + " 异常终止（主程序已隔离保护）。";
                                            }

                                            cliLogUtf8 = rawOut;
                                            std::error_code szEc;
                                            const auto      fsz = std::filesystem::exists( outPath, szEc )
                                                                          ? std::filesystem::file_size( outPath, szEc )
                                                                          : 0ULL;
                                            if( fsz > 0 && exitCode == 0 )
                                            {
                                                cliFinishedOk = true;
                                            }
                                            else if( !crashedBySignal
                                                     && ( exitCode == 127
                                                          || rawOut.find( "Failed to load kiface" ) != std::string::npos
                                                          || rawOut.find( "PYTHONHOME" ) != std::string::npos
                                                          || rawOut.find( "filesystem encoding" ) != std::string::npos
                                                          || rawOut.find( "schema file" ) != std::string::npos
                                                          || rawOut.find( "Library not loaded" ) != std::string::npos
                                                          || ( fsz == 0 && rawOut.empty() && exitCode != 0 ) ) )
                                            {
                                                cliEnvBootErr = true;
                                            }
                                        }
                                        else
                                        {
                                            ::close( pipefd[0] );
                                            ::close( pipefd[1] );
                                            cliEnvBootErr = true;
                                        }
                                    }
                                    cleanupTempFiles();
                                }
                            }
                        }
#endif

                        if( cliFinishedOk )
                        {
                            std::error_code szEc;
                            const auto      fsz  = std::filesystem::exists( outPath, szEc )
                                                           ? std::filesystem::file_size( outPath, szEc )
                                                           : 0ULL;
                            reply["ok"]          = ( fsz > 0 );
                            reply["output_file"] = outFileU8;
                            reply["file_size"]   = static_cast<unsigned long long>( fsz );
                            reply["log"]         = cliLogUtf8;
                        }
                        else if( cliAttempted && !cliEnvBootErr )
                        {
                            reply["ok"]          = false;
                            reply["output_file"] = outFileU8;
                            reply["file_size"]   = 0ULL;
                            reply["log"]         = cliLogUtf8;
                            reply["error"]       = cliLogUtf8.empty()
                                                           ? std::string( "整板 3D 模型导出子进程异常退出，已安全保护主程序未受影响。" )
                                                           : ( std::string( "整板 3D 模型导出失败：\n" ) + cliLogUtf8 );
                        }
                        else
                        {
                            // Fallback for dev/test environments without standalone kicad-cli runtime
                            const wxString savedCwd = wxGetCwd();
                            struct CwdRestorer
                            {
                                wxString dir;
                                ~CwdRestorer()
                                {
                                    if( !dir.IsEmpty() )
                                        wxSetWorkingDirectory( dir );
                                }
                            } cwdGuard{ savedCwd };

                            EXPORTER_STEP_PARAMS params;
                            if( fmt == "glb" )
                                params.m_Format = EXPORTER_STEP_PARAMS::FORMAT::GLB;
                            else if( fmt == "stl" )
                                params.m_Format = EXPORTER_STEP_PARAMS::FORMAT::STL;
                            else
                                params.m_Format = EXPORTER_STEP_PARAMS::FORMAT::STEP;

                            params.m_Overwrite          = true;
                            params.m_ExportBoardBody    = true;
                            params.m_ExportComponents   = exportComponents;
                            params.m_IncludeUnspecified = true;
                            params.m_IncludeDNP         = includeDnp;
                            params.m_ExportTracksVias   = exportCopper;
                            params.m_OutputFile         = outFileWx;

                            WX_STRING_REPORTER reporter;
                            EXPORTER_STEP      stepExporter( board, params, &reporter );
                            stepExporter.m_outputFile = outFileWx;
                            const bool expOk          = stepExporter.Export();

                            std::error_code szEc;
                            const auto      fsz = std::filesystem::exists( outPath, szEc )
                                                          ? std::filesystem::file_size( outPath, szEc )
                                                          : 0ULL;
                            reply["ok"]          = expOk && ( fsz > 0 );
                            reply["output_file"] = outFileU8;
                            reply["file_size"]   = static_cast<unsigned long long>( fsz );
                            reply["log"]         = toUtf8( reporter.GetMessages() );
                            if( !reply["ok"].get<bool>() )
                            {
                                reply["error"] = reply["log"].get<std::string>().empty()
                                                         ? std::string( "整板 3D 模型导出失败" )
                                                         : reply["log"].get<std::string>();
                            }
                        }
                    }
                }
                else
                {
                    reply["error"] = "不支持的 PCB 文档导出类型: " + kind;
                }
            }
            catch( const std::exception& ex )
            {
                reply["ok"]    = false;
                reply["error"] = ex.what();
            }
            catch( ... )
            {
                reply["ok"]    = false;
                reply["error"] = "整板 3D 模型导出过程中发生底层异常，已安全拦截并防止软件崩溃。";
            }

            try
            {
                payload = reply.dump( -1, ' ', false, nlohmann::json::error_handler_t::replace );
            }
            catch( ... )
            {
                payload = R"({"ok":false,"error":"导出返回结果序列化失败"})";
            }
            break;
        }

        break;
    } while( false );
}
