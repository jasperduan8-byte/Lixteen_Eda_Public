#include "sch_mail_shared.h"
#include <sch_edit_frame.h>
#include <wx/tokenzr.h>
#include <chrono>
#include <fmt.h>
#include <kiface_base.h>
#include <kiway.h>
#include <kiway_mail.h>
#include <eda_dde.h>
#include <connection_graph.h>
#include <sch_sheet.h>
#include <sch_symbol.h>
#include <sch_reference_list.h>
#include <string_utils.h>
#include <netlist_exporters/netlist_exporter_kicad.h>
#include <project/project_file.h>
#include <project/net_settings.h>
#include <project_sch.h>
#include <richio.h>
#include <tools/sch_actions.h>
#include <tools/sch_editor_control.h>
#include <tool/tool_event.h>
#include <view/view_controls.h>
#include <sch_junction.h>
#include <sch_label.h>
#include <sch_line.h>
#include <advanced_config.h>

#include <pgm_base.h>
#include <libraries/symbol_library_adapter.h>
#include <widgets/sch_design_block_pane.h>
#include <widgets/kistatusbar.h>
#include <wx/filefn.h>
#include <wx/log.h>
#include <trace_helpers.h>
#include <base_units.h>
#include <class_draw_panel_gal.h>
#include <progress_reporter.h>
#include <sch_marker.h>
#include <sch_screen.h>
#include <sch_plotter.h>
#include <erc/erc.h>
#include <erc/erc_item.h>
#include <erc/erc_settings.h>
#include <tools/sch_selection_tool.h>
#include <sch_draw_panel.h>
#include <sch_view.h>
#include <sch_no_connect.h>
#include <sch_pin.h>
#include <sch_sheet_pin.h>
#include <sch_commit.h>
#include <preview_items/ruler_item.h>
#include <wx/bitmap.h>
#include <wx/dcmemory.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <lixteen/agent/agent_core.h>
#include <lixteen/agent/sch_synthesis.h>
#include <lixteen/cad/efficiency_ops.h>
#include <lixteen/ai/design_evidence.h>
#include <lixteen/kicad_wb_gal_beacon.h>
#include <lixteen/contracts/cross_probe_contract.h>
#include <lixteen/workbench/messages_model.h>

#include <eeschema_settings.h>
#include <font/font.h>
#include <gal/color4d.h>
#include <gal/graphics_abstraction_layer.h>
#include <lib_symbol.h>
#include <sch_painter.h>
#include <sch_shape.h>
#include <settings/color_settings.h>
#include <settings/settings_manager.h>
#include <sch_io/sch_io_mgr.h>
#include <symb_transforms_utils.h>
#include <dialog_shim.h>
#include <kiplatform/ui.h>
#include <lixteen_theme_bridge.h>
#include <tool/action_menu.h>
#include <tool/tool_menu.h>
#include <widgets/search_handlers.h>
#include <json_common.h>
#include <dialogs/panel_setup_severities.h>
#include "../dialogs/dialog_schematic_setup.h"
#include <wx/timer.h>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace lixteen::sch_mail;

void SCH_EDIT_FRAME::lixteenHandleSchDocsExportMail( std::string& payload, bool& aHandled )
{
    do
    {
        if( payload == "LIXTEEN_LIST_SCH_SHEETS" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            nlohmann::json reply = { { "ok", false }, { "sheets", nlohmann::json::array() } };
            if( m_schematic )
            {
                SCH_SHEET_LIST sheetList;
                sheetList.BuildSheetList( &m_schematic->Root(), true );
                sheetList.SortByHierarchicalPageNumbers();
                const std::string curPathStr = m_schematic->CurrentSheet().PathAsString().ToStdString();

                for( size_t i = 0; i < sheetList.size(); ++i )
                {
                    const SCH_SHEET_PATH& sp = sheetList[ i ];
                    SCH_SCREEN*           scr = sp.LastScreen();
                    wxString              pageNum = sp.GetPageNumber();
                    if( pageNum.IsEmpty() )
                        pageNum = wxString::Format( wxS( "%zu" ), i + 1 );

                    wxString sheetName;
                    if( sp.size() <= 1 )
                    {
                        sheetName = scr ? wxFileName( scr->GetFileName() ).GetName() : wxString::FromUTF8( "顶层原理图" );
                    }
                    else
                    {
                        sheetName = sp.Last()->GetName();
                    }

                    wxString fileName = scr ? wxFileName( scr->GetFileName() ).GetFullName() : wxString();
                    wxString paperSize = wxS( "A4" );
                    if( scr )
                    {
                        const PAGE_INFO& pi = scr->GetPageSettings();
                        paperSize = pi.GetTypeAsString() + ( pi.IsPortrait() ? wxString::FromUTF8( " 竖" )
                                                                             : wxString::FromUTF8( " 横" ) );
                    }

                    reply["sheets"].push_back( {
                            { "page_number", toUtf8( pageNum ) },
                            { "sheet_name", toUtf8( sheetName ) },
                            { "file_name", toUtf8( fileName ) },
                            { "human_path", toUtf8( sp.PathHumanReadable() ) },
                            { "paper_size", toUtf8( paperSize ) },
                            { "is_current", sp.PathAsString().ToStdString() == curPathStr },
                    } );
                }
                reply["ok"] = true;
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_EXPORT_SCH_PDF:", 0 ) == 0 )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            const nlohmann::json req = nlohmann::json::parse(
                    payload.substr( sizeof( "LIXTEEN_EXPORT_SCH_PDF:" ) - 1 ), nullptr, false );
            nlohmann::json reply = { { "ok", false } };

            const std::string outFileU8 =
                    req.is_object() ? req.value( "output_file", std::string() ) : std::string();
            const bool blackAndWhite =
                    req.is_object() ? req.value( "black_and_white", false ) : false;
            const bool plotAll =
                    req.is_object() ? req.value( "plot_all", true ) : true;
            const bool plotDrawingSheet =
                    req.is_object() ? req.value( "plot_drawing_sheet", true ) : true;
            std::vector<wxString> requestedPages;
            if( req.is_object() && req.contains( "page_numbers" ) && req["page_numbers"].is_array() )
            {
                for( const auto& p : req["page_numbers"] )
                {
                    if( p.is_string() )
                    {
                        const std::string ps = p.get<std::string>();
                        if( !ps.empty() )
                            requestedPages.push_back( wxString::FromUTF8( ps ) );
                    }
                }
            }

            if( outFileU8.empty() || !m_schematic )
            {
                reply["error"] = "原理图未就绪或输出 PDF 路径为空";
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

            const SCH_SHEET_PATH origSheet = m_schematic->CurrentSheet();
            int                  pageCount = 0;

            try
            {
                SCH_SHEET_LIST sheetList;
                if( plotAll || !requestedPages.empty() )
                {
                    sheetList.BuildSheetList( &m_schematic->Root(), true );
                    sheetList.SortByHierarchicalPageNumbers();
                    if( !plotAll && !requestedPages.empty() )
                        sheetList.TrimToPageNumbers( requestedPages );
                }
                else
                {
                    sheetList.push_back( origSheet );
                }
                pageCount = static_cast<int>( sheetList.size() );

                SCH_RENDER_SETTINGS printRs;
                if( const SCH_RENDER_SETTINGS* curRs = GetRenderSettings() )
                    printRs = *curRs;

                COLOR_SETTINGS* printCs = ::GetColorSettings( COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT );
                if( !printCs )
                    printCs = ::GetColorSettings( COLOR_SETTINGS::COLOR_BUILTIN_DEFAULT );
                if( printCs )
                    printRs.LoadColors( printCs );

                printRs.m_ShowHiddenPins   = false;
                printRs.m_ShowHiddenFields = false;
                printRs.m_ShowPinAltIcons  = false;
                printRs.SetDefaultPenWidth( m_schematic->Settings().m_DefaultLineWidth );
                printRs.m_LabelSizeRatio   = m_schematic->Settings().m_LabelSizeRatio;
                printRs.m_TextOffsetRatio  = m_schematic->Settings().m_TextOffsetRatio;
                printRs.m_PinSymbolSize    = m_schematic->Settings().m_PinSymbolSize;

                SCH_PLOT_OPTS plotOpts;
                plotOpts.m_plotAll             = plotAll;
                if( !plotAll && !requestedPages.empty() )
                    plotOpts.m_plotPages = requestedPages;
                plotOpts.m_plotDrawingSheet    = plotDrawingSheet;
                plotOpts.m_blackAndWhite       = blackAndWhite;
                plotOpts.m_useBackgroundColor  = false;
                plotOpts.m_pageSizeSelect      = PAGE_SIZE_AUTO;
                plotOpts.m_PDFPropertyPopups   = true;
                plotOpts.m_PDFHierarchicalLinks = true;
                plotOpts.m_PDFMetadata         = true;
                plotOpts.m_plotHopOver         = m_schematic->Settings().GetHopOverScale() > 0.0;
                plotOpts.m_outputFile          = outFileWx;

                SCH_PLOTTER        schPlotter( this );
                WX_STRING_REPORTER reporter;
                schPlotter.Plot( PLOT_FORMAT::PDF, plotOpts, &printRs, &reporter );

                if( !origSheet.empty() )
                {
                    m_schematic->SetCurrentSheet( origSheet );
                    m_schematic->CurrentSheet().UpdateAllScreenReferences();
                    m_schematic->SetSheetNumberAndCount();
                }

                std::error_code szEc;
                const auto fsz = std::filesystem::exists( outPath, szEc )
                                         ? std::filesystem::file_size( outPath, szEc )
                                         : 0ULL;
                const bool hasPdf = ( fsz > 0 );
                reply["ok"]          = hasPdf;
                reply["output_file"] = outFileU8;
                reply["page_count"]  = pageCount;
                reply["file_size"]   = static_cast<unsigned long long>( fsz );
                reply["log"]         = toUtf8( reporter.GetMessages() );
                if( !hasPdf )
                {
                    reply["error"] = reply["log"].get<std::string>().empty()
                                             ? std::string( "原理图 PDF 生成为空或写入失败" )
                                             : reply["log"].get<std::string>();
                }
            }
            catch( const std::exception& ex )
            {
                if( !origSheet.empty() )
                    m_schematic->SetCurrentSheet( origSheet );
                reply["ok"]    = false;
                reply["error"] = ex.what();
            }

            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_LIST_MODIFIED_DOCS" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            nlohmann::json docs = nlohmann::json::array();
            if( m_schematic && m_schematic->IsValid() )
            {
                SCH_SCREENS screens( Schematic().Root() );
                std::set<std::string> seen;
                for( size_t i = 0; i < screens.GetCount(); ++i )
                {
                    SCH_SCREEN* sc = screens.GetScreen( i );
                    if( !sc || !sc->IsContentModified() )
                        continue;
                    const wxString fullPath = sc->GetFileName();
                    const std::string pathUtf8 = toUtf8( fullPath );
                    if( !seen.insert( pathUtf8 ).second )
                        continue;
                    wxFileName fn( fullPath );
                    docs.push_back( {
                        { "id", pathUtf8 },
                        { "name", toUtf8( fn.GetFullName() ) },
                        { "path", pathUtf8 },
                        { "category", "原理图文档" },
                    } );
                }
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

            bool allOk = true;
            if( m_schematic && m_schematic->IsValid() )
            {
                SCH_SCREENS screens( Schematic().Root() );
                for( size_t i = 0; i < screens.GetCount(); ++i )
                {
                    SCH_SCREEN* sc = screens.GetScreen( i );
                    if( !sc || !sc->IsContentModified() )
                        continue;
                    const wxString fullPath = sc->GetFileName();
                    const std::string pathUtf8 = toUtf8( fullPath );
                    if( savePaths.count( pathUtf8 ) > 0 )
                    {
                        if( !saveSchematicFile( screens.GetSheet( i ), fullPath ) )
                            allOk = false;
                    }
                    else
                    {
                        sc->SetContentModified( false );
                        LixteenClearSessionStageRedirect( fullPath, true );
                    }
                }
                if( allOk )
                {
                    m_autoSavePending  = false;
                    m_autoSaveRequired = false;
                }
                updateTitle();
            }
            payload = nlohmann::json{ { "ok", allOk } }.dump();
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
            bool           allOk      = true;

            if( !stageDirUtf8.empty() && m_schematic && m_schematic->IsValid() )
            {
                std::error_code ec;
                const std::filesystem::path stageDir(
                        std::u8string( reinterpret_cast<const char8_t*>( stageDirUtf8.data() ),
                                       stageDirUtf8.size() ) );
                std::filesystem::create_directories( stageDir, ec );

                IO_RELEASER<SCH_IO> pi( SCH_IO_MGR::FindPlugin( SCH_IO_MGR::SCH_KICAD ) );
                SCH_SCREENS         screens( Schematic().Root() );
                std::set<std::string> seen;

                for( size_t i = 0; i < screens.GetCount(); ++i )
                {
                    SCH_SCREEN* sc = screens.GetScreen( i );
                    if( !sc )
                        continue;

                    const wxString    fullPath = sc->GetFileName();
                    const std::string pathUtf8 = toUtf8( fullPath );
                    if( pathUtf8.empty() || !seen.insert( pathUtf8 ).second )
                        continue;

                    if( !sc->IsContentModified() )
                    {
                        LixteenClearSessionStageRedirect( fullPath, true );
                        cleanPaths.push_back( pathUtf8 );
                        continue;
                    }

                    std::string normKey = pathUtf8;
                    for( char& ch : normKey )
                    {
                        if( ch == '/' ) ch = '\\';
                        ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );
                    }
                    const std::size_t h = std::hash<std::string>{}( normKey );
                    char              hexBuf[32];
                    std::snprintf( hexBuf, sizeof( hexBuf ), "sch_%016llx.kicad_sch",
                                   static_cast<unsigned long long>( h ) );
                    const std::filesystem::path stagedFs = stageDir / hexBuf;
                    const auto                  u8s      = stagedFs.u8string();
                    const std::string           stagedUtf8(
                            reinterpret_cast<const char*>( u8s.data() ), u8s.size() );
                    const wxString stagedWx = wxString::FromUTF8( stagedUtf8.data(), stagedUtf8.size() );

                    try
                    {
                        if( pi )
                        {
                            pi->SaveSchematicFile( stagedWx, screens.GetSheet( i ), &Schematic() );
                            LixteenSetSessionStageRedirect( fullPath, stagedWx );
                            if( clearDirty )
                                sc->SetContentModified( false );

                            wxFileName fn( fullPath );
                            stagedDocs.push_back( {
                                { "name", toUtf8( fn.GetFullName() ) },
                                { "path", pathUtf8 },
                                { "staged_path", stagedUtf8 },
                                { "category", "原理图文档" },
                            } );
                        }
                        else
                        {
                            allOk = false;
                        }
                    }
                    catch( ... )
                    {
                        allOk = false;
                    }
                }

                if( allOk && clearDirty )
                {
                    m_autoSavePending  = false;
                    m_autoSaveRequired = false;
                }
            }

            payload = nlohmann::json{
                { "ok", allOk },
                { "staged", std::move( stagedDocs ) },
                { "clean_paths", std::move( cleanPaths ) },
            }.dump();
            break;
        }

        break;
    } while( false );
}
