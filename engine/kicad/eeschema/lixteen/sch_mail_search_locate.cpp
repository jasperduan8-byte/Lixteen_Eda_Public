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

void SCH_EDIT_FRAME::lixteenHandleSchSearchLocateMail( std::string& payload, bool& aHandled )
{
    do
    {
        if( payload == lixteen::contracts::kMailQueryLinkContext )
        {
            aHandled = true;
            EmitLixteenSchLinkContext( this );
            payload = "ok";
            break;
        }

        if( payload == lixteen::contracts::kMailQueryLinkContextShuttle )
        {
            aHandled = true;
            EmitLixteenSchLinkContext( this, "shuttle", {}, true );
            payload = "ok";
            break;
        }

        if( payload == lixteen::contracts::kMailEnsureInitialZoomFit )
        {
            aHandled = true;
            SCH_SCREEN*         scr = GetScreen();
            EDA_DRAW_PANEL_GAL* cvs = GetCanvas();
            if( scr && cvs && m_toolManager && cvs->GetClientSize().x > 32 && cvs->GetClientSize().y > 32
                && !lixteen::wb::LixteenIsTargetBeaconActive( this ) )
            {
                KIGFX::VIEW* view = cvs->GetView();
                const bool   atOrigin = view
                                        && ( std::abs( view->GetCenter().x ) < 1.0
                                             && std::abs( view->GetCenter().y ) < 1.0 );
                if( !scr->m_zoomInitialized || atOrigin )
                {
                    cvs->ResizeGal();
                    m_toolManager->RunAction( ACTIONS::zoomFitScreen );
                    scr->m_zoomInitialized = true;
                    if( view )
                    {
                        scr->m_LastZoomLevel = view->GetScale();
                        scr->m_ScrollCenter  = view->GetCenter();
                    }
                }
            }
            payload = "ok";
            break;
        }

        if( payload == "LIXTEEN_QUERY_PROJECT_NET_OCCURRENCES" )
        {
            aHandled = true;
            EnsureSchGraphReady( this );
            nlohmann::json out;
            nlohmann::json occArr   = nlohmann::json::array();
            nlohmann::json sheetArr = nlohmann::json::array();
            int            pinCount = 0;

            SCH_SHEET_LIST sortedSheets = m_schematic->BuildSheetListSortedByPageNumbers();

            for( SCH_SHEET_PATH& sp : sortedSheets )
            {
                SCH_SCREEN* scr = sp.LastScreen();

                if( !scr )
                    continue;

                const std::string spStr   = SchUtf8( sp.PathAsString() );
                std::string       spTitle = SchUtf8( sp.PathHumanReadable() );
                const int         pageNum = std::max( 1, sp.GetPageNumberAsInt() );
                const std::string fPath   = SchUtf8( scr->GetFileName() );
                const std::string fName   = SchUtf8( wxFileName( scr->GetFileName() ).GetFullName() );

                if( spTitle.empty() || spTitle == "/" )
                {
                    wxFileName fn( scr->GetFileName() );
                    spTitle = fn.GetName().IsEmpty() ? "Root" : SchUtf8( fn.GetName() );
                }

                nlohmann::json sMeta;
                sMeta["sheet_path"]  = spStr;
                sMeta["sheet_title"] = spTitle;
                sMeta["page_num"]    = pageNum;
                sMeta["file_path"]   = fPath;
                sMeta["file_name"]   = fName;
                sheetArr.push_back( std::move( sMeta ) );

                // Build symmetric extra adjacency for mid-wire labels on unsplit wire segments,
                // then assign exact per-sheet physical wire-island IDs via BFS over ConnectedItems.
                std::unordered_map<const SCH_ITEM*, std::vector<SCH_ITEM*>> extraAdj;
                for( SCH_ITEM* item : scr->Items() )
                {
                    if( !item )
                        continue;

                    const KICAD_T tp = item->Type();
                    if( tp != SCH_LABEL_T && tp != SCH_GLOBAL_LABEL_T && tp != SCH_HIER_LABEL_T )
                        continue;

                    SCH_CONNECTION* lblConn = item->Connection( &sp );
                    const wxString  lblNet  = lblConn ? lblConn->Name() : wxString();

                    for( SCH_LINE* wire : scr->GetBusesAndWires( item->GetPosition(), true ) )
                    {
                        if( !wire || wire->GetLayer() != LAYER_WIRE )
                            continue;

                        SCH_CONNECTION* wireConn = wire->Connection( &sp );
                        const wxString  wireNet  = wireConn ? wireConn->Name() : wxString();

                        if( lblNet.IsEmpty() || wireNet.IsEmpty() || lblNet == wireNet )
                        {
                            extraAdj[item].push_back( wire );
                            extraAdj[wire].push_back( item );
                        }
                    }
                }

                std::unordered_map<const SCH_ITEM*, int> islandOf;
                int                                      nextIslandId = 0;

                auto getIslandId = [&]( SCH_ITEM* aStart ) -> int
                {
                    if( !aStart )
                        return -1;

                    auto found = islandOf.find( aStart );
                    if( found != islandOf.end() )
                        return found->second;

                    const int              id = nextIslandId++;
                    std::vector<SCH_ITEM*> queue;
                    queue.reserve( 16 );
                    islandOf[aStart] = id;
                    queue.push_back( aStart );

                    auto tryVisit = [&]( SCH_ITEM* aNext )
                    {
                        if( !aNext || islandOf.count( aNext ) )
                            return;

                        if( aNext->GetLayer() == LAYER_BUS
                            || aNext->Type() == SCH_BUS_BUS_ENTRY_T )
                            return;

                        islandOf[aNext] = id;
                        queue.push_back( aNext );
                    };

                    for( size_t head = 0; head < queue.size(); ++head )
                    {
                        SCH_ITEM* cur = queue[head];

                        for( SCH_ITEM* nbr : cur->ConnectedItems( sp ) )
                            tryVisit( nbr );

                        auto exIt = extraAdj.find( cur );
                        if( exIt != extraAdj.end() )
                        {
                            for( SCH_ITEM* nbr : exIt->second )
                                tryVisit( nbr );
                        }
                    }

                    return id;
                };

                auto emitOcc = [&]( const std::string& netName, const std::string& kind,
                                    const std::string& detail, const std::string& uuidStr,
                                    const std::string& auxUuidStr, const VECTOR2I& pos,
                                    int wireIsland,
                                    const std::string& refStr = {}, const std::string& pinNum = {} )
                {
                    if( netName.empty() )
                        return;

                    nlohmann::json row;
                    row["net_name"]    = netName;
                    row["kind"]        = kind;
                    row["detail"]      = detail;
                    row["ref"]         = refStr;
                    row["pin_num"]     = pinNum;
                    row["sheet_path"]  = spStr;
                    row["sheet_title"] = spTitle;
                    row["file_path"]   = fPath;
                    row["file_name"]   = fName;
                    row["page_num"]    = pageNum;
                    row["uuid"]        = uuidStr;
                    row["aux_uuid"]    = auxUuidStr;
                    row["x_iu"]        = pos.x;
                    row["y_iu"]        = pos.y;
                    row["x_mm"]        = static_cast<double>( pos.x ) / 10000.0;
                    row["y_mm"]        = static_cast<double>( pos.y ) / 10000.0;
                    row["wire_island"] = wireIsland;
                    occArr.push_back( std::move( row ) );
                };

                for( SCH_ITEM* item : scr->Items() )
                {
                    if( !item )
                        continue;

                    const KICAD_T tp = item->Type();

                    if( tp == SCH_LABEL_T || tp == SCH_GLOBAL_LABEL_T || tp == SCH_HIER_LABEL_T )
                    {
                        SCH_LABEL*      lbl  = static_cast<SCH_LABEL*>( item );
                        SCH_CONNECTION* conn = item->Connection( &sp );
                        std::string     nStr = ( conn && !conn->Name().IsEmpty() )
                                                       ? SchUtf8( conn->Name() )
                                                       : SchUtf8( lbl->GetText() );
                        std::string kind   = "net_label";
                        std::string detail = "网络标号";

                        if( tp == SCH_GLOBAL_LABEL_T )
                        {
                            kind   = "global_label";
                            detail = "全局网络标签";
                        }
                        else if( tp == SCH_HIER_LABEL_T )
                        {
                            kind   = "hier_label";
                            detail = "层次端口标签";
                        }

                        emitOcc( nStr, kind, detail, SchUtf8( item->m_Uuid.AsString() ), "",
                                 lbl->GetPosition(), getIslandId( item ) );
                    }
                    else if( tp == SCH_SHEET_PIN_T )
                    {
                        SCH_CONNECTION* conn = item->Connection( &sp );
                        const std::string nStr = ( conn && !conn->Name().IsEmpty() )
                                                         ? SchUtf8( conn->Name() )
                                                         : std::string();

                        if( !nStr.empty() )
                        {
                            emitOcc( nStr, "sheet_pin", "子图端口 " + nStr,
                                     SchUtf8( item->m_Uuid.AsString() ), "", item->GetPosition(),
                                     getIslandId( item ) );
                        }
                    }
                    else if( tp == SCH_SYMBOL_T )
                    {
                        SCH_SYMBOL*    sym   = static_cast<SCH_SYMBOL*>( item );
                        const wxString refWx = sym->GetRef( &sp, false );
                        const bool     isPwr = sym->IsPower() || refWx.StartsWith( wxS( "#" ) );

                        if( isPwr )
                        {
                            for( SCH_PIN* pin : sym->GetPins( &sp ) )
                            {
                                if( !pin )
                                    continue;

                                SCH_CONNECTION* conn = pin->Connection( &sp );
                                const std::string pNet = ( conn && !conn->Name().IsEmpty() )
                                                                 ? SchUtf8( conn->Name() )
                                                                 : std::string();

                                if( !pNet.empty() )
                                {
                                    const std::string valStr =
                                            SchUtf8( sym->GetValue( true, &sp, false ) );
                                    emitOcc( pNet, "power_port",
                                             valStr.empty() ? "电源端口"
                                                            : ( "电源端口 " + valStr ),
                                             SchUtf8( sym->m_Uuid.AsString() ),
                                             SchUtf8( pin->m_Uuid.AsString() ), sym->GetPosition(),
                                             getIslandId( pin ) );
                                    break;
                                }
                            }
                        }
                        else
                        {
                            const std::string rStr = SchUtf8( refWx );

                            for( SCH_PIN* pin : sym->GetPins( &sp ) )
                            {
                                if( !pin || pinCount >= 6000 )
                                    continue;

                                SCH_CONNECTION* conn = pin->Connection( &sp );
                                const std::string pNet = ( conn && !conn->Name().IsEmpty() )
                                                                 ? SchUtf8( conn->Name() )
                                                                 : std::string();

                                if( pNet.empty() )
                                    continue;

                                const std::string pNum  = SchUtf8( pin->GetShownNumber() );
                                const std::string pName = SchUtf8( pin->GetShownName() );
                                std::string       det   = rStr + "." + pNum;

                                if( !pName.empty() && pName != "~" )
                                    det += " (" + pName + ")";

                                emitOcc( pNet, "pin", det, SchUtf8( pin->m_Uuid.AsString() ),
                                         SchUtf8( sym->m_Uuid.AsString() ), pin->GetPosition(),
                                         getIslandId( pin ), rStr, pNum );
                                ++pinCount;
                            }
                        }
                    }
                }
            }

            out["ok"]          = true;
            out["occurrences"] = std::move( occArr );
            out["sheets"]      = std::move( sheetArr );
            payload            = out.dump();
            break;
        }

        if( payload == "LIXTEEN_QUERY_SCH_SEARCH_INDEX" )
        {
            aHandled = true;
            EnsureSchGraphReady( this );
            nlohmann::json idx;
            nlohmann::json symArr   = nlohmann::json::array();
            nlohmann::json pinArr   = nlohmann::json::array();
            nlohmann::json netArr   = nlohmann::json::array();
            nlohmann::json sheetArr = nlohmann::json::array();

            struct NetAgg
            {
                std::string net_name;
                int         total_hits = 0;
            };
            std::map<std::string, NetAgg> netMap;

            SCH_SHEET_LIST sortedSheets = m_schematic->BuildSheetListSortedByPageNumbers();

            for( SCH_SHEET_PATH& sp : sortedSheets )
            {
                SCH_SCREEN* scr = sp.LastScreen();

                if( !scr )
                    continue;

                const std::string spStr   = SchUtf8( sp.PathAsString() );
                std::string       spTitle = SchUtf8( sp.PathHumanReadable() );
                const int         pageNum = std::max( 1, sp.GetPageNumberAsInt() );

                if( spTitle.empty() || spTitle == "/" )
                {
                    wxFileName fn( scr->GetFileName() );
                    spTitle = fn.GetName().IsEmpty() ? "Root" : SchUtf8( fn.GetName() );
                }

                nlohmann::json sMeta;
                sMeta["sheet_path"]  = spStr;
                sMeta["sheet_title"] = spTitle;
                sMeta["page_num"]    = pageNum;
                sMeta["file_name"]   = SchUtf8( wxFileName( scr->GetFileName() ).GetFullName() );
                sheetArr.push_back( std::move( sMeta ) );

                for( SCH_ITEM* item : scr->Items() )
                {
                    if( !item )
                        continue;

                    if( item->Type() == SCH_SYMBOL_T )
                    {
                        SCH_SYMBOL*    sym    = static_cast<SCH_SYMBOL*>( item );
                        const wxString refWx  = sym->GetRef( &sp, false );
                        const bool     isPwr  = sym->IsPower() || refWx.StartsWith( wxS( "#" ) );

                        if( !isPwr )
                        {
                            nlohmann::json sObj;
                            sObj["ref"]         = SchUtf8( refWx );
                            sObj["value"]       = SchUtf8( sym->GetValue( true, &sp, false ) );
                            sObj["footprint"]   = SchUtf8( sym->GetFootprintFieldText( true, &sp, false ) );
                            sObj["sheet_path"]  = spStr;
                            sObj["sheet_title"] = spTitle;
                            sObj["page_num"]    = pageNum;
                            sObj["uuid"]        = SchUtf8( sym->m_Uuid.AsString() );
                            const VECTOR2I pos  = sym->GetPosition();
                            sObj["x_iu"]        = pos.x;
                            sObj["y_iu"]        = pos.y;
                            symArr.push_back( std::move( sObj ) );
                        }

                        for( SCH_PIN* pin : sym->GetPins( &sp ) )
                        {
                            if( !pin )
                                continue;

                            SCH_CONNECTION* conn = pin->Connection( &sp );
                            const std::string pNet = ( conn && !conn->Name().IsEmpty() )
                                                             ? SchUtf8( conn->Name() )
                                                             : std::string();

                            if( !pNet.empty() )
                            {
                                NetAgg& agg = netMap[pNet];
                                agg.net_name = pNet;
                                ++agg.total_hits;
                            }

                            if( !isPwr && pinArr.size() < 1500 )
                            {
                                nlohmann::json pObj;
                                pObj["ref"]         = SchUtf8( refWx );
                                pObj["pin_num"]     = SchUtf8( pin->GetShownNumber() );
                                pObj["pin_name"]    = SchUtf8( pin->GetShownName() );
                                pObj["net_name"]    = pNet;
                                pObj["sheet_path"]  = spStr;
                                pObj["sheet_title"] = spTitle;
                                pObj["page_num"]    = pageNum;
                                pObj["uuid"]        = SchUtf8( pin->m_Uuid.AsString() );
                                pObj["x_iu"]        = pin->GetPosition().x;
                                pObj["y_iu"]        = pin->GetPosition().y;
                                pinArr.push_back( std::move( pObj ) );
                            }
                        }
                    }
                    else if( item->Type() == SCH_LINE_T || item->Type() == SCH_LABEL_T
                             || item->Type() == SCH_GLOBAL_LABEL_T || item->Type() == SCH_HIER_LABEL_T
                             || item->Type() == SCH_JUNCTION_T || item->Type() == SCH_SHEET_PIN_T )
                    {
                        if( SCH_CONNECTION* conn = item->Connection( &sp ) )
                        {
                            const std::string nStr = SchUtf8( conn->Name() );

                            if( !nStr.empty() )
                            {
                                NetAgg& agg = netMap[nStr];
                                agg.net_name = nStr;
                                ++agg.total_hits;
                            }
                        }
                    }
                }
            }

            if( CONNECTION_GRAPH* cg = m_schematic->ConnectionGraph() )
            {
                for( const auto& [key, sgs] : cg->GetNetMap() )
                {
                    for( const CONNECTION_SUBGRAPH* sg : sgs )
                    {
                        if( !sg )
                            continue;

                        const std::string nStr = SchUtf8( sg->GetNetName() );

                        if( !nStr.empty() )
                        {
                            NetAgg& agg = netMap[nStr];
                            agg.net_name = nStr;
                            if( agg.total_hits == 0 )
                                agg.total_hits = static_cast<int>( sg->GetItems().size() );
                        }
                    }
                }
            }

            for( const auto& [nKey, agg] : netMap )
            {
                const auto     hits = CollectSchNetSheetHits( this, wxString::FromUTF8( agg.net_name ) );
                nlohmann::json nObj;
                nObj["net_name"]   = agg.net_name;
                nObj["total_hits"] = agg.total_hits;
                nlohmann::json sh  = nlohmann::json::array();

                for( const auto& h : hits )
                {
                    nlohmann::json so;
                    so["sheet_path"]  = h.sheet_path_str;
                    so["sheet_title"] = h.sheet_title;
                    so["page_num"]    = h.page_num;
                    so["hit_count"]   = h.hit_count;
                    so["x_iu"]        = h.has_focus_box ? h.focus_box.Centre().x : 0;
                    so["y_iu"]        = h.has_focus_box ? h.focus_box.Centre().y : 0;
                    so["item_uuid"]   = h.sample_uuid;
                    sh.push_back( std::move( so ) );
                }

                nObj["sheet_count"] = static_cast<int>( sh.size() );
                nObj["sheets"]      = std::move( sh );
                netArr.push_back( std::move( nObj ) );
            }

            idx["ok"]      = true;
            idx["symbols"] = std::move( symArr );
            idx["pins"]    = std::move( pinArr );
            idx["nets"]    = std::move( netArr );
            idx["sheets"]  = std::move( sheetArr );
            payload = idx.dump();
            break;
        }

        if( payload.rfind( lixteen::contracts::kMailPrefixSchLocate, 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply;
            reply["ok"] = false;

            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( lixteen::contracts::kMailPrefixSchLocate.size() ) );
                const std::string kind       = req.value( "kind", "symbol" );
                const std::string uuidStr    = req.value( "uuid", "" );
                const std::string refStr     = req.value( "ref", "" );
                const std::string pinStr     = req.value( "pin", "" );
                const std::string netStr     = req.value( "net_name", "" );
                const std::string sheetReq   = req.value( "sheet_path", "" );
                const bool        crossProbe = req.value( "cross_probe", true );
                const bool        zoomFit    = req.value( "zoom_fit", true );

                EnsureSchGraphReady( this );
                SCH_SELECTION_TOOL* selTool = m_toolManager ? m_toolManager->GetTool<SCH_SELECTION_TOOL>() : nullptr;

                if( kind == "clear" )
                {
                    LixteenAutoHighlightedSchFrames().erase( this );
                    SetHighlightedConnection( wxEmptyString );

                    if( m_toolManager )
                        m_toolManager->RunAction( SCH_ACTIONS::updateNetHighlighting );

                    RefreshNetNavigator();

                    if( selTool )
                        selTool->ClearSelection( true );

                    lixteen::wb::LixteenStopTargetBeacon( this, false );

                    if( crossProbe )
                        SendCrossProbeClearHighlight();

                    EmitLixteenSchLinkContext( this );
                    reply["ok"] = true;
                }
                else if( kind == "net" && !netStr.empty() )
                {
                    const wxString wxNet = wxString::FromUTF8( netStr );
                    const auto     hits  = CollectSchNetSheetHits( this, wxNet );
                    const LixteenSchNetSheetHit* chosen = nullptr;

                    if( !sheetReq.empty() )
                    {
                        for( const auto& h : hits )
                        {
                            if( h.sheet_path_str == sheetReq )
                            {
                                chosen = &h;
                                break;
                            }
                        }
                    }

                    if( !chosen && !hits.empty() )
                    {
                        const std::string curPathStr = SchUtf8( GetCurrentSheet().PathAsString() );

                        for( const auto& h : hits )
                        {
                            if( h.sheet_path_str == curPathStr )
                            {
                                chosen = &h;
                                break;
                            }
                        }

                        if( !chosen )
                            chosen = &hits.front();
                    }

                    if( chosen )
                    {
                        SCH_SHEET_PATH targetSheet = chosen->sheet_path;

                        if( targetSheet != GetCurrentSheet() && m_toolManager )
                            m_toolManager->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &targetSheet );

                        wxString resolvedConnName = wxNet;

                        if( CONNECTION_SUBGRAPH* sg = Schematic().ConnectionGraph()->FindSubgraphByName(
                                    wxNet, GetCurrentSheet() ) )
                        {
                            if( !sg->GetNetName().IsEmpty() )
                                resolvedConnName = sg->GetNetName();
                        }

                        SetHighlightedConnection( resolvedConnName );

                        if( m_toolManager )
                            m_toolManager->RunAction( SCH_ACTIONS::updateNetHighlighting );

                        RefreshNetNavigator();

                        if( chosen->has_focus_box )
                        {
                            if( zoomFit && selTool )
                                selTool->ZoomFitCrossProbeBBox( PadSchZoomBox( chosen->focus_box ) );

                            FocusOnLocation( chosen->focus_box.Centre(), true );
                            lixteen::wb::LixteenTriggerTargetBeacon( this, chosen->focus_box );
                        }

                        if( GetCanvas() )
                            GetCanvas()->Refresh();

                        if( crossProbe )
                            SendCrossProbeNetName( resolvedConnName );

                        EmitLixteenSchLinkContext( this );
                        reply["ok"]         = true;
                        reply["net_name"]   = SchUtf8( resolvedConnName );
                        reply["sheet_path"] = SchUtf8( GetCurrentSheet().PathAsString() );
                    }
                }
                else
                {
                    SCH_SHEET_PATH targetSheet;
                    SCH_ITEM*      targetItem = nullptr;

                    if( !uuidStr.empty() )
                    {
                        const KIID targetId( uuidStr );

                        if( !sheetReq.empty() )
                        {
                            for( SCH_SHEET_PATH& sp : m_schematic->BuildSheetListSortedByPageNumbers() )
                            {
                                if( SchUtf8( sp.PathAsString() ) != sheetReq )
                                    continue;

                                SCH_SCREEN* scr = sp.LastScreen();

                                if( !scr )
                                    continue;

                                for( SCH_ITEM* it : scr->Items() )
                                {
                                    if( !it )
                                        continue;

                                    if( it->m_Uuid == targetId )
                                    {
                                        targetSheet = sp;
                                        targetItem  = it;
                                        break;
                                    }

                                    if( it->Type() == SCH_SYMBOL_T )
                                    {
                                        SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );

                                        for( SCH_PIN* p : sym->GetPins( &sp ) )
                                        {
                                            if( p && p->m_Uuid == targetId )
                                            {
                                                targetSheet = sp;
                                                targetItem  = p;
                                                break;
                                            }
                                        }

                                        if( targetItem )
                                            break;
                                    }
                                }

                                if( targetItem )
                                    break;
                            }
                        }

                        if( !targetItem )
                            targetItem = m_schematic->ResolveItem( targetId, &targetSheet, true );
                    }

                    if( !targetItem && !refStr.empty() )
                    {
                        const wxString wxRef = wxString::FromUTF8( refStr );
                        const wxString wxPin = wxString::FromUTF8( pinStr );

                        for( SCH_SHEET_PATH& sp : m_schematic->BuildSheetListSortedByPageNumbers() )
                        {
                            if( !sheetReq.empty() && SchUtf8( sp.PathAsString() ) != sheetReq )
                                continue;

                            SCH_SCREEN* scr = sp.LastScreen();

                            if( !scr )
                                continue;

                            for( SCH_ITEM* it : scr->Items() )
                            {
                                if( !it || it->Type() != SCH_SYMBOL_T )
                                    continue;

                                SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );

                                if( sym->GetRef( &sp, false ).IsSameAs( wxRef, false ) )
                                {
                                    targetSheet = sp;
                                    targetItem  = sym;

                                    if( !wxPin.IsEmpty() )
                                    {
                                        for( SCH_PIN* p : sym->GetPins( &sp ) )
                                        {
                                            if( p && p->GetShownNumber().IsSameAs( wxPin, false ) )
                                            {
                                                targetItem = p;
                                                break;
                                            }
                                        }
                                    }
                                    break;
                                }
                            }

                            if( targetItem )
                                break;
                        }
                    }

                    if( targetItem )
                    {
                        if( !targetSheet.empty() && targetSheet != GetCurrentSheet() && m_toolManager )
                            m_toolManager->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &targetSheet );

                        if( selTool )
                        {
                            selTool->ClearSelection( true );
                            selTool->AddItemToSel( targetItem, false );
                        }

                        const BOX2I focusBox = ( targetItem->Type() == SCH_SYMBOL_T )
                                                       ? static_cast<SCH_SYMBOL*>( targetItem )->GetBodyAndPinsBoundingBox()
                                                       : targetItem->GetBoundingBox();

                        if( zoomFit && selTool )
                            selTool->ZoomFitCrossProbeBBox( PadSchZoomBox( focusBox ) );

                        FocusOnItem( targetItem, true );
                        lixteen::wb::LixteenTriggerTargetBeacon( this, focusBox );

                        if( GetCanvas() )
                            GetCanvas()->Refresh();

                        if( crossProbe )
                            SendSelectItemsToPcb( { targetItem }, true );
                        else
                            EmitLixteenSchLinkContext( this );

                        reply["ok"]         = true;
                        reply["sheet_path"] = SchUtf8( GetCurrentSheet().PathAsString() );
                        reply["net_name"]   = netStr;
                    }
                    else if( req.contains( "x_iu" ) && req.contains( "y_iu" ) )
                    {
                        const int      xIu = req.value( "x_iu", 0 );
                        const int      yIu = req.value( "y_iu", 0 );
                        SCH_SHEET_PATH targetCoordSheet = GetCurrentSheet();

                        if( !sheetReq.empty() )
                        {
                            for( SCH_SHEET_PATH& sp : m_schematic->BuildSheetListSortedByPageNumbers() )
                            {
                                if( SchUtf8( sp.PathAsString() ) == sheetReq )
                                {
                                    targetCoordSheet = sp;
                                    break;
                                }
                            }
                        }

                        if( !targetCoordSheet.empty() && targetCoordSheet != GetCurrentSheet()
                            && m_toolManager )
                        {
                            m_toolManager->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet,
                                                                       &targetCoordSheet );
                        }

                        if( selTool )
                            selTool->ClearSelection( true );

                        const BOX2I focusBox( VECTOR2I( xIu - 50000, yIu - 50000 ),
                                              VECTOR2I( 100000, 100000 ) );

                        if( zoomFit && selTool )
                            selTool->ZoomFitCrossProbeBBox( PadSchZoomBox( focusBox ) );

                        FocusOnLocation( focusBox.Centre(), true );
                        lixteen::wb::LixteenTriggerTargetBeacon( this, focusBox );

                        if( GetCanvas() )
                            GetCanvas()->Refresh();

                        EmitLixteenSchLinkContext( this );
                        reply["ok"]         = true;
                        reply["sheet_path"] = SchUtf8( GetCurrentSheet().PathAsString() );
                        reply["net_name"]   = netStr;
                    }
                }
            }
            catch( const std::exception& ex )
            {
                reply["error"] = ex.what();
            }

            reply["beacon_active"] = lixteen::wb::LixteenIsTargetBeaconActive( this );
            payload = reply.dump();
            break;
        }

        if( payload == "M3_EXTRACT_EVIDENCE" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            lixteen::ai::DesignEvidenceSnapshot snap;

            if( !m_schematic )
            {
                payload = lixteen::ai::SerializeSchematicEvidenceJson( snap );
                break;
            }

            if( !m_schematic->ConnectionGraph()
                || m_schematic->ConnectionGraph()->GetNetMap().empty() )
            {
                RecalculateConnections( nullptr, NO_CLEANUP );
            }

            snap.schematic_present = true;
            snap.sch_file_path     = toUtf8( GetCurrentFileName() );
            snap.sheet_count       = static_cast<int>( m_schematic->Hierarchy().size() );

            std::map<std::string, lixteen::ai::SchNetEvidence> netMap;
            std::map<std::string, std::set<std::string>>       netSheets;

            for( const SCH_SHEET_PATH& sheet : m_schematic->Hierarchy() )
            {
                SCH_SCREEN* screen = sheet.LastScreen();

                if( !screen )
                    continue;

                const std::string sheetPathStr  = toUtf8( sheet.PathAsString() );
                const std::string sheetHumanStr = toUtf8( sheet.PathHumanReadable() );

                for( EDA_ITEM* item : screen->Items().OfType( SCH_SYMBOL_T ) )
                {
                    SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( item );
                    lixteen::ai::SchSymbolEvidence se;
                    se.uuid             = toUtf8( sym->m_Uuid.AsString() );
                    se.ref_des          = toUtf8( sym->GetRef( &sheet ) );
                    se.value            = toUtf8( sym->GetValue( false, &sheet, false ) );
                    se.lib_id           = toUtf8( sym->GetLibId().Format() );
                    se.footprint        = toUtf8( sym->GetFootprintFieldText( false, &sheet, false ) );
                    se.datasheet        = toUtf8( sym->GetDatasheet() );
                    se.sheet_path       = sheetPathStr;
                    se.sheet_human_path = sheetHumanStr;
                    se.is_power         = sym->IsPower();
                    se.is_dnp           = sym->GetDNP( &sheet );

                    static constexpr const char* kMpnFields[] = {
                        "MPN", "PartNumber", "Part Number", "Manufacturer_Part_Number", "LCSC"
                    };
                    for( const char* fname : kMpnFields )
                    {
                        if( const SCH_FIELD* fld =
                                    sym->FindFieldCaseInsensitive( wxString::FromUTF8( fname ) ) )
                        {
                            const std::string mpn = toUtf8( fld->GetText() );
                            if( !mpn.empty() )
                            {
                                se.mpn = mpn;
                                break;
                            }
                        }
                    }

                    const VECTOR2I symPos = sym->GetFocusPosition();
                    se.pos_x_iu           = symPos.x;
                    se.pos_y_iu           = symPos.y;
                    se.x_mm               = schIUScale.IUTomm( symPos.x );
                    se.y_mm               = schIUScale.IUTomm( symPos.y );

                    for( SCH_PIN* pin : sym->GetPins( &sheet ) )
                    {
                        if( !pin )
                            continue;

                        lixteen::ai::SchPinEvidence pe;
                        pe.pin_number      = toUtf8( pin->GetNumber() );
                        pe.pin_name        = toUtf8( pin->GetName() );
                        pe.electrical_type = toUtf8( pin->GetCanonicalElectricalTypeName() );
                        pe.dangling        = pin->IsDangling();

                        const VECTOR2I pinPos = pin->GetPosition();
                        pe.pos_x_iu           = pinPos.x;
                        pe.pos_y_iu           = pinPos.y;
                        pe.x_mm               = schIUScale.IUTomm( pinPos.x );
                        pe.y_mm               = schIUScale.IUTomm( pinPos.y );

                        SCH_CONNECTION* conn = pin->Connection( &sheet );
                        if( conn )
                        {
                            pe.net_name = toUtf8( conn->Name() );
                            if( !pe.net_name.empty() )
                            {
                                auto& netEntry    = netMap[pe.net_name];
                                netEntry.net_name = pe.net_name;
                                if( netEntry.net_code == 0 )
                                    netEntry.net_code = conn->NetCode();
                                if( se.is_power || pin->GetType() == ELECTRICAL_PINTYPE::PT_POWER_IN
                                    || pin->GetType() == ELECTRICAL_PINTYPE::PT_POWER_OUT )
                                {
                                    netEntry.is_power_rail = true;
                                }
                                ++netEntry.pin_count;
                                if( pin->GetType() == ELECTRICAL_PINTYPE::PT_OUTPUT
                                    || pin->GetType() == ELECTRICAL_PINTYPE::PT_POWER_OUT )
                                {
                                    ++netEntry.driver_count;
                                }
                                netSheets[pe.net_name].insert( sheetPathStr );

                                lixteen::ai::SchNetNode node;
                                node.ref_des         = se.ref_des;
                                node.pin_number      = pe.pin_number;
                                node.pin_name        = pe.pin_name;
                                node.electrical_type = pe.electrical_type;
                                node.symbol_uuid     = se.uuid;
                                node.sheet_path      = sheetPathStr;
                                node.pos_x_iu        = pe.pos_x_iu;
                                node.pos_y_iu        = pe.pos_y_iu;
                                node.x_mm            = pe.x_mm;
                                node.y_mm            = pe.y_mm;
                                netEntry.nodes.push_back( std::move( node ) );
                            }
                        }

                        se.pins.push_back( std::move( pe ) );
                    }

                    snap.sch_symbols.push_back( std::move( se ) );
                }

                for( SCH_ITEM* item : screen->Items() )
                {
                    if( item->Type() != SCH_LABEL_T && item->Type() != SCH_GLOBAL_LABEL_T
                        && item->Type() != SCH_HIER_LABEL_T )
                    {
                        continue;
                    }

                    SCH_LABEL_BASE* lbl = static_cast<SCH_LABEL_BASE*>( item );
                    auto addLabelNetName = [&]( const std::string& netName )
                    {
                        if( netName.empty() )
                            return;

                        auto& netEntry    = netMap[netName];
                        netEntry.net_name = netName;
                        netSheets[netName].insert( sheetPathStr );
                    };

                    addLabelNetName( toUtf8( lbl->GetText() ) );
                    if( SCH_CONNECTION* conn = lbl->Connection( &sheet ) )
                    {
                        addLabelNetName( toUtf8( conn->Name() ) );
                    }
                }
            }

            if( CONNECTION_GRAPH* cg = m_schematic->ConnectionGraph() )
            {
                for( const auto& [key, subgraphs] : cg->GetNetMap() )
                {
                    const std::string netName = toUtf8( key.Name );
                    if( netName.empty() )
                        continue;

                    auto& netEntry    = netMap[netName];
                    netEntry.net_name = netName;
                    if( netEntry.net_code == 0 )
                        netEntry.net_code = key.Netcode;
                    (void) subgraphs;
                }
            }

            for( auto& [name, netEntry] : netMap )
            {
                const auto sit = netSheets.find( name );
                if( sit != netSheets.end() )
                {
                    netEntry.sheets.assign( sit->second.begin(), sit->second.end() );
                }
                snap.sch_nets.push_back( std::move( netEntry ) );
            }

            payload = lixteen::ai::SerializeSchematicEvidenceJson( snap );
            break;
        }

        if( payload == "LIXTEEN_LIST_SCH_COMPONENTS" )
        {
            aHandled = true;
            EnsureSchGraphReady( this );
            nlohmann::json listArr = nlohmann::json::array();
            std::set<std::string> seenKeys;

            if( m_schematic )
            {
                for( const SCH_SHEET_PATH& sheetPath : m_schematic->BuildSheetListSortedByPageNumbers() )
                {
                    SCH_SCREEN* screen = sheetPath.LastScreen();
                    if( !screen )
                        continue;

                    std::string sheetName = SchUtf8( sheetPath.Last()->GetName() );
                    if( sheetName.empty() )
                        sheetName = "Root";
                    const std::string sheetPathStr = SchUtf8( sheetPath.PathAsString() );

                    for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );
                        const wxString refW = sym->GetRef( &sheetPath, false );
                        if( sym->IsPower() || refW.StartsWith( wxS( "#" ) ) )
                            continue;

                        const std::string refStr  = SchUtf8( refW );
                        const std::string uuidStr = SchUtf8( sym->m_Uuid.AsString() );
                        const std::string dedupKey =
                                ( !refStr.empty() && refStr.find( '?' ) == std::string::npos )
                                        ? refStr
                                        : ( "uuid:" + uuidStr );
                        if( !seenKeys.insert( dedupKey ).second )
                            continue;

                        std::string lcscPart;
                        std::string mpnStr;
                        std::string mfrStr;
                        std::string pkgCode;
                        std::string specsStr;
                        std::string partIdStr;
                        for( const SCH_FIELD& fld : sym->GetFields() )
                        {
                            if( fld.IsMandatory() )
                                continue;
                            std::string fName = SchUtf8( fld.GetName( false ) );
                            for( char& ch : fName )
                                ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );
                            const std::string fVal = SchUtf8( fld.GetText( &sheetPath ) );
                            if( fVal.empty() )
                                continue;

                            if( lcscPart.empty() &&
                                ( fName == "lcsc" || fName == "lcsc part" || fName == "lcsc part #" ||
                                  fName == "lcsc_part" || fName == "jlc" || fName == "jlc_part" ) )
                                lcscPart = fVal;
                            else if( mpnStr.empty() &&
                                     ( fName == "mpn" || fName == "partnumber" || fName == "part number" ||
                                       fName == "manufacturer_part_number" || fName == "manufacturer part" ||
                                       fName == "mfr_part" ) )
                                mpnStr = fVal;
                            else if( mfrStr.empty() &&
                                     ( fName == "manufacturer" || fName == "mfr" || fName == "brand" ||
                                       fName == "品牌" || fName == "厂商" ) )
                                mfrStr = fVal;
                            else if( pkgCode.empty() && ( fName == "package" || fName == "pkg" ) )
                                pkgCode = fVal;
                            else if( specsStr.empty() &&
                                     ( fName == "specs" || fName == "specification" ||
                                       fName == "规格" || fName == "参数" ) )
                                specsStr = fVal;
                            else if( partIdStr.empty() &&
                                     ( fName == "partid" || fName == "part_id" || fName == "lixteenpartid" ) )
                                partIdStr = fVal;
                        }

                        listArr.push_back( {
                            { "uuid", uuidStr },
                            { "ref", refStr },
                            { "sheet_name", sheetName },
                            { "sheet_path", sheetPathStr },
                            { "lib_id", SchUtf8( sym->GetLibId().Format() ) },
                            { "pin_count", static_cast<int>( sym->GetLibPins().size() ) },
                            { "is_selected", sym->IsSelected() },
                            { "value", SchUtf8( sym->GetValue( true, &sheetPath, false ) ) },
                            { "footprint", SchUtf8( sym->GetFootprintFieldText( true, &sheetPath, false ) ) },
                            { "lcsc_part", lcscPart },
                            { "mpn", mpnStr },
                            { "manufacturer", mfrStr },
                            { "package_code", pkgCode },
                            { "specs", specsStr },
                            { "part_id", partIdStr },
                            { "dnp", sym->GetDNP( &sheetPath ) },
                            { "exclude_from_bom", sym->GetExcludedFromBOM( &sheetPath ) },
                            { "exclude_from_board", sym->GetExcludedFromBoard( &sheetPath ) },
                        } );
                    }
                }
            }

            const nlohmann::json out = { { "ok", true }, { "components", std::move( listArr ) } };
            payload = out.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_UPDATE_SCH_COMPONENTS:", 0 ) == 0 )
        {
            aHandled = true;
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 30 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false }, { "updated_count", 0 } };

            if( m_schematic && req.is_object() && req.contains( "updates" ) && req["updates"].is_array() )
            {
                EnsureSchGraphReady( this );
                std::map<std::string, nlohmann::json> byUuid;
                std::map<std::string, nlohmann::json> byRef;
                for( const auto& u : req["updates"] )
                {
                    if( !u.is_object() )
                        continue;
                    const std::string uid = u.value( "uuid", std::string() );
                    const std::string r   = u.value( "ref", std::string() );
                    if( !uid.empty() )
                        byUuid[uid] = u;
                    if( !r.empty() )
                        byRef[r] = u;
                }

                SCH_COMMIT commit( this );
                int updatedCount = 0;
                for( const SCH_SHEET_PATH& sheetPath : m_schematic->BuildSheetListSortedByPageNumbers() )
                {
                    SCH_SCREEN* screen = sheetPath.LastScreen();
                    if( !screen )
                        continue;

                    for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );
                        if( sym->IsPower() )
                            continue;

                        const std::string uuidStr = SchUtf8( sym->m_Uuid.AsString() );
                        const std::string refStr  = SchUtf8( sym->GetRef( &sheetPath, false ) );

                        const nlohmann::json* uPtr = nullptr;
                        if( auto itU = byUuid.find( uuidStr ); itU != byUuid.end() )
                            uPtr = &itU->second;
                        else if( !refStr.empty() )
                        {
                            if( auto itR = byRef.find( refStr ); itR != byRef.end() )
                                uPtr = &itR->second;
                        }
                        if( !uPtr )
                            continue;

                        const nlohmann::json& u = *uPtr;
                        commit.Modify( sym, screen );

                        if( u.contains( "value" ) && u["value"].is_string() )
                        {
                            const std::string vStr = u["value"].get<std::string>();
                            if( !vStr.empty() )
                                sym->SetValueFieldText( wxString::FromUTF8( vStr ), &sheetPath );
                        }
                        if( u.contains( "footprint" ) && u["footprint"].is_string() )
                        {
                            sym->SetFootprintFieldText( wxString::FromUTF8( u["footprint"].get<std::string>() ) );
                        }
                        if( u.contains( "lcsc_part" ) && u["lcsc_part"].is_string() )
                        {
                            UpsertSymbolHiddenUserField( sym, wxS( "LCSC" ),
                                                         wxString::FromUTF8( u["lcsc_part"].get<std::string>() ),
                                                         true );
                        }
                        if( u.contains( "mpn" ) && u["mpn"].is_string() )
                        {
                            UpsertSymbolHiddenUserField( sym, wxS( "MPN" ),
                                                         wxString::FromUTF8( u["mpn"].get<std::string>() ), true );
                        }
                        if( u.contains( "manufacturer" ) && u["manufacturer"].is_string() )
                        {
                            UpsertSymbolHiddenUserField( sym, wxS( "Manufacturer" ),
                                                         wxString::FromUTF8( u["manufacturer"].get<std::string>() ),
                                                         true );
                        }
                        if( u.contains( "package_code" ) && u["package_code"].is_string() )
                        {
                            UpsertSymbolHiddenUserField( sym, wxS( "Package" ),
                                                         wxString::FromUTF8( u["package_code"].get<std::string>() ),
                                                         true );
                        }
                        if( u.contains( "specs" ) && u["specs"].is_string() )
                        {
                            UpsertSymbolHiddenUserField( sym, wxS( "Specs" ),
                                                         wxString::FromUTF8( u["specs"].get<std::string>() ), true );
                        }
                        if( u.contains( "part_id" ) && u["part_id"].is_string() )
                        {
                            UpsertSymbolHiddenUserField( sym, wxS( "PartID" ),
                                                         wxString::FromUTF8( u["part_id"].get<std::string>() ),
                                                         true );
                        }
                        if( u.contains( "datasheet" ) && u["datasheet"].is_string() )
                        {
                            const std::string dsStr = u["datasheet"].get<std::string>();
                            if( !dsStr.empty() )
                            {
                                if( SCH_FIELD* df = sym->GetField( FIELD_T::DATASHEET ) )
                                    df->SetText( wxString::FromUTF8( dsStr ) );
                            }
                        }
                        if( u.contains( "dnp" ) && u["dnp"].is_boolean() )
                        {
                            sym->SetDNP( u["dnp"].get<bool>(), &sheetPath );
                        }
                        if( u.contains( "exclude_from_bom" ) && u["exclude_from_bom"].is_boolean() )
                        {
                            sym->SetExcludedFromBOM( u["exclude_from_bom"].get<bool>(), &sheetPath );
                        }
                        ++updatedCount;
                    }
                }

                if( !commit.Empty() )
                {
                    std::string msg = req.value( "commit_label", std::string() );
                    if( msg.empty() )
                        msg = req.value( "commit_message", std::string( "Lixteen 批量更新原理图器件参数与封装" ) );
                    commit.Push( wxString::FromUTF8( msg ) );
                    OnModify();
                    RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        GetCanvas()->GetView()->UpdateAllItems( KIGFX::ALL );
                        GetCanvas()->GetView()->RecacheAllItems();
                        GetCanvas()->Refresh();
                    }
                    UpdateProperties();
                }

                reply["ok"]            = true;
                reply["updated_count"] = updatedCount;
            }

            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_LOCATE_SCH_COMPONENT:", 0 ) == 0 )
        {
            aHandled = true;
            const std::string target = payload.substr( 29 );
            nlohmann::json    reply  = { { "ok", false } };
            if( m_schematic && !target.empty() )
            {
                EnsureSchGraphReady( this );
                for( const SCH_SHEET_PATH& sheetPath : m_schematic->BuildSheetListSortedByPageNumbers() )
                {
                    SCH_SCREEN* screen = sheetPath.LastScreen();
                    if( !screen )
                        continue;
                    for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );
                        const std::string uid = SchUtf8( sym->m_Uuid.AsString() );
                        const std::string ref = SchUtf8( sym->GetRef( &sheetPath, false ) );
                        if( uid == target || ref == target )
                        {
                            if( GetCurrentSheet() != sheetPath )
                            {
                                SetCurrentSheet( sheetPath );
                                DisplayCurrentSheet();
                            }
                            if( m_toolManager )
                            {
                                m_toolManager->RunAction( ACTIONS::selectionClear, true );
                                EDA_ITEMS selItems;
                                selItems.push_back( sym );
                                m_toolManager->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selItems );
                            }
                            FocusOnItem( sym, true );
                            lixteen::wb::LixteenTriggerTargetBeacon( this, sym->GetBodyAndPinsBoundingBox() );
                            reply["ok"]  = true;
                            reply["ref"] = ref;
                            break;
                        }
                    }
                    if( reply.value( "ok", false ) )
                        break;
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_GET_SELECTED_FOOTPRINT" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            nlohmann::json reply = {
                { "ok", true },
                { "has_selection", false },
                { "ref", "" },
                { "value", "" },
                { "footprint", "" },
                { "part_id", "" },
                { "lib_id", "" },
                { "unit", 1 },
                { "unit_count", 1 },
            };

            if( SCH_SELECTION_TOOL* selTool =
                        m_toolManager ? m_toolManager->GetTool<SCH_SELECTION_TOOL>() : nullptr )
            {
                const SCH_SELECTION& sel = selTool->GetSelection();
                const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                for( EDA_ITEM* item : sel )
                {
                    SCH_SYMBOL* sym = nullptr;
                    if( item && item->Type() == SCH_SYMBOL_T )
                        sym = static_cast<SCH_SYMBOL*>( item );
                    else if( item && item->GetParent() && item->GetParent()->Type() == SCH_SYMBOL_T )
                        sym = static_cast<SCH_SYMBOL*>( item->GetParent() );
                    if( !sym )
                        continue;

                    reply["has_selection"] = true;
                    reply["ref"]           = toUtf8( sym->GetRef( &curSheet, true ) );
                    if( const SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE ) )
                        reply["value"] = toUtf8( vf->GetText() );
                    if( const SCH_FIELD* ff = sym->GetField( FIELD_T::FOOTPRINT ) )
                        reply["footprint"] = toUtf8( ff->GetText() );
                    reply["lib_id"]        = toUtf8( sym->GetLibId().Format() );
                    reply["unit"]          = sym->GetUnit();
                    reply["unit_count"]    = std::max( 1, sym->GetUnitCount() );
                    if( const SCH_FIELD* pidFld = sym->GetField( wxS( "PartID" ) ) )
                        reply["part_id"] = toUtf8( pidFld->GetText() );
                    break;
                }
            }
            payload = reply.dump();
            break;
        }

        break;
    } while( false );
}
