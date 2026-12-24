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
#endif

using namespace lixteen::pcb_mail;

void PCB_EDIT_FRAME::lixteenHandlePcbSearchLocateMail( std::string& payload, bool& aHandled )
{
    BOARD* board = GetBoard();
    (void)board;
    do
    {
        if( payload == lixteen::contracts::kMailQueryLinkContext ||
            payload == lixteen::contracts::kMailQueryLinkContextShuttle )
        {
            aHandled = true;
            EmitLixteenPcbLinkContext(
                    this, payload == lixteen::contracts::kMailQueryLinkContextShuttle ? "shuttle" : "" );
            payload = "ok";
            break;
        }

        if( payload == lixteen::contracts::kMailEnsureInitialZoomFit )
        {
            aHandled = true;
            EDA_DRAW_PANEL_GAL* cvs = GetCanvas();
            if( board && cvs && m_toolManager && cvs->GetClientSize().x > 32 && cvs->GetClientSize().y > 32
                && !lixteen::wb::LixteenIsTargetBeaconActive( this ) && NeedsInitialZoomFit() )
            {
                cvs->ResizeGal();
                m_toolManager->RunAction( ACTIONS::zoomFitScreen );
                ClearNeedsInitialZoomFit();
            }
            payload = "ok";
            break;
        }

        if( payload == lixteen::contracts::kMailSuspend3DIfOverlapping )
        {
            aHandled = true;
            if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame(); v3d && !v3d->IsSuspended() && v3d->IsShown() )
            {
                wxWindow* mainTop = wxGetTopLevelParent( this );
                const bool overlaps = !mainTop || mainTop == v3d
                                      || v3d->GetScreenRect().Intersects( mainTop->GetScreenRect() );
                if( overlaps )
                    v3d->SuspendForBackground();
            }
            payload = "ok";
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
            };

            if( PCB_SELECTION_TOOL* selTool =
                        m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr )
            {
                const PCB_SELECTION& sel = selTool->GetSelection();
                for( EDA_ITEM* item : sel )
                {
                    FOOTPRINT* fp = nullptr;
                    if( item && item->Type() == PCB_FOOTPRINT_T )
                        fp = static_cast<FOOTPRINT*>( item );
                    else if( item && item->GetParent() && item->GetParent()->Type() == PCB_FOOTPRINT_T )
                        fp = static_cast<FOOTPRINT*>( item->GetParent() );
                    if( !fp )
                        continue;

                    reply["has_selection"] = true;
                    reply["ref"]           = toUtf8( fp->GetReference() );
                    reply["value"]         = toUtf8( fp->GetValue() );
                    reply["footprint"]     = toUtf8( fp->GetFPID().Format() );
                    if( const PCB_FIELD* pidFld = fp->GetField( wxS( "PartID" ) ) )
                        reply["part_id"] = toUtf8( pidFld->GetText() );
                    break;
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_QUERY_PCB_SEARCH_INDEX" )
        {
            aHandled = true;
            nlohmann::json idx;
            nlohmann::json fpArr  = nlohmann::json::array();
            nlohmann::json netArr = nlohmann::json::array();
            nlohmann::json padArr = nlohmann::json::array();

            if( board )
            {
                std::unordered_map<int, std::pair<int, BOX2I>> netStats;

                for( PCB_TRACK* track : board->Tracks() )
                {
                    if( !track || track->GetNetCode() <= 0 )
                        continue;

                    auto& st = netStats[track->GetNetCode()];
                    if( st.first == 0 )
                        st.second = track->GetBoundingBox();
                    else
                        st.second.Merge( track->GetBoundingBox() );
                    ++st.first;
                }

                for( FOOTPRINT* fp : board->Footprints() )
                {
                    if( !fp )
                        continue;

                    nlohmann::json fObj;
                    fObj["ref"]   = PcbUtf8( fp->GetReference() );
                    fObj["value"] = PcbUtf8( fp->GetValue() );
                    fObj["fp_id"] = fp->GetFPID().Format();
                    fObj["layer"] = PcbUtf8( board->GetLayerName( fp->GetLayer() ) );
                    fObj["uuid"]  = PcbUtf8( fp->m_Uuid.AsString() );
                    fObj["x_iu"]  = fp->GetPosition().x;
                    fObj["y_iu"]  = fp->GetPosition().y;
                    fpArr.push_back( std::move( fObj ) );

                    for( PAD* pad : fp->Pads() )
                    {
                        if( !pad )
                            continue;

                        if( pad->GetNetCode() > 0 )
                        {
                            auto& st = netStats[pad->GetNetCode()];
                            if( st.first == 0 && st.second.GetWidth() == 0 && st.second.GetHeight() == 0 )
                                st.second = pad->GetBoundingBox();
                            else
                                st.second.Merge( pad->GetBoundingBox() );
                        }

                        if( padArr.size() < 1500 )
                        {
                            nlohmann::json pObj;
                            pObj["ref"]      = PcbUtf8( fp->GetReference() );
                            pObj["pad_num"]  = PcbUtf8( pad->GetNumber() );
                            pObj["net_name"] = PcbUtf8( pad->GetNetname() );
                            pObj["uuid"]     = PcbUtf8( pad->m_Uuid.AsString() );
                            pObj["x_iu"]     = pad->GetPosition().x;
                            pObj["y_iu"]     = pad->GetPosition().y;
                            padArr.push_back( std::move( pObj ) );
                        }
                    }
                }

                for( NETINFO_ITEM* ni : board->GetNetInfo() )
                {
                    if( !ni || ni->GetNetCode() <= 0 || ni->GetNetname().IsEmpty() )
                        continue;

                    const auto     stIt = netStats.find( ni->GetNetCode() );
                    const int      trk  = ( stIt != netStats.end() ) ? stIt->second.first : 0;
                    const VECTOR2I c    = ( stIt != netStats.end() ) ? stIt->second.second.Centre() : VECTOR2I( 0, 0 );

                    nlohmann::json nObj;
                    nObj["net_name"]    = PcbUtf8( ni->GetNetname() );
                    nObj["short_name"]  = PcbUtf8( ni->GetShortNetname() );
                    nObj["net_code"]    = ni->GetNetCode();
                    nObj["track_count"] = trk;
                    nObj["x_iu"]        = c.x;
                    nObj["y_iu"]        = c.y;
                    netArr.push_back( std::move( nObj ) );
                }
            }

            idx["ok"]         = ( board != nullptr );
            idx["footprints"] = std::move( fpArr );
            idx["nets"]       = std::move( netArr );
            idx["pads"]       = std::move( padArr );
            payload = idx.dump();
            break;
        }

        if( payload.rfind( lixteen::contracts::kMailPrefixPcbLocate, 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply;
            reply["ok"] = false;

            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( lixteen::contracts::kMailPrefixPcbLocate.size() ) );
                const std::string kind       = req.value( "kind", "footprint" );
                const std::string uuidStr    = req.value( "uuid", "" );
                const std::string refStr     = req.value( "ref", "" );
                const std::string padStr     = req.value( "pad", "" );
                const std::string netStr     = req.value( "net_name", "" );
                const bool        crossProbe = req.value( "cross_probe", true );
                const bool        zoomFit    = req.value( "zoom_fit", true );

                KIGFX::VIEW*            view = ( GetCanvas() ) ? GetCanvas()->GetView() : nullptr;
                KIGFX::RENDER_SETTINGS* renderSettings = ( view && view->GetPainter() )
                                                                 ? view->GetPainter()->GetSettings()
                                                                 : nullptr;
                PCB_SELECTION_TOOL* selTool = m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr;

                if( kind == "clear" )
                {
                    LixteenAutoHighlightedPcbFrames().erase( this );

                    if( renderSettings )
                        renderSettings->SetHighlight( false );

                    if( board )
                    {
                        board->ResetNetHighLight();
                        SetMsgPanel( board );
                    }

                    if( selTool )
                        selTool->ClearSelection( true );

                    if( view )
                        view->UpdateAllLayersColor();

                    lixteen::wb::LixteenStopTargetBeacon( this, false );

                    if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
                        v3d->ClearCrossProbeHighlight();

                    if( GetCanvas() )
                        GetCanvas()->Refresh();

                    if( crossProbe )
                        SendCrossProbeNetName( wxEmptyString );

                    EmitLixteenPcbLinkContext( this );
                    reply["ok"] = true;
                }
                else if( kind == "net" && !netStr.empty() && board )
                {
                    NETINFO_ITEM* netinfo = FindPcbNetFlexible( board, wxString::FromUTF8( netStr ) );

                    if( netinfo )
                    {
                        const int netcode = netinfo->GetNetCode();

                        if( renderSettings )
                            renderSettings->SetHighlight( true, netcode );

                        board->SetHighLightNet( netcode );
                        board->HighLightON();

                        std::vector<MSG_PANEL_ITEM> msgItems;
                        netinfo->GetMsgPanelInfo( this, msgItems );
                        SetMsgPanel( msgItems );

                        BOX2I                    focusBox;
                        bool                     hasBox = false;
                        std::vector<BOARD_ITEM*> netItems;
                        auto  collectNetItem = [&]( BOARD_CONNECTED_ITEM* aItem )
                        {
                            if( aItem && aItem->GetNetCode() == netcode )
                            {
                                EnsurePcbItemLayersVisible( this, aItem );
                                netItems.push_back( aItem );
                                const BOX2I b = aItem->GetBoundingBox();
                                if( !hasBox )
                                {
                                    focusBox = b;
                                    hasBox   = true;
                                }
                                else
                                {
                                    focusBox.Merge( b );
                                }
                            }
                        };

                        for( ZONE* zone : board->Zones() )
                            collectNetItem( zone );

                        for( PCB_TRACK* track : board->Tracks() )
                            collectNetItem( track );

                        for( FOOTPRINT* fp : board->Footprints() )
                        {
                            for( PAD* pad : fp->Pads() )
                                collectNetItem( pad );
                        }

                        ActivatePcbLayerForJump( this, ResolvePreferredPcbActiveLayer( board, netItems ) );

                        if( view )
                            view->UpdateAllLayersColor();

                        if( hasBox )
                        {
                            ClearNeedsInitialZoomFit();
                            if( zoomFit && selTool )
                                selTool->ZoomFitCrossProbeBBox( PadPcbZoomBox( focusBox ) );

                            FocusOnLocation( focusBox.Centre(), true );
                            lixteen::wb::LixteenTriggerTargetBeacon( this, focusBox );
                        }

                        Sync3DViewerFromPcbItems( this, netItems, { netcode }, true );

                        if( GetCanvas() )
                            GetCanvas()->Refresh();

                        if( crossProbe )
                            SendCrossProbeNetName( netinfo->GetNetname() );

                        EmitLixteenPcbLinkContext( this );
                        reply["ok"]       = true;
                        reply["net_name"] = PcbUtf8( netinfo->GetNetname() );
                    }
                }
                else if( board )
                {
                    BOARD_ITEM* targetItem = nullptr;

                    if( !uuidStr.empty() )
                        targetItem = board->ResolveItem( KIID( uuidStr ), true );

                    if( !targetItem && !refStr.empty() )
                    {
                        const wxString wxRef = wxString::FromUTF8( refStr );
                        const wxString wxPad = wxString::FromUTF8( padStr );

                        for( FOOTPRINT* fp : board->Footprints() )
                        {
                            if( fp && fp->GetReference().IsSameAs( wxRef, false ) )
                            {
                                targetItem = fp;

                                if( !wxPad.IsEmpty() )
                                {
                                    for( PAD* pad : fp->Pads() )
                                    {
                                        if( pad && pad->GetNumber().IsSameAs( wxPad, false ) )
                                        {
                                            targetItem = pad;
                                            break;
                                        }
                                    }
                                }
                                break;
                            }
                        }
                    }

                    if( targetItem )
                    {
                        EnsurePcbItemLayersVisible( this, targetItem );

                        const PCB_LAYER_ID prefLayer =
                                ResolvePreferredPcbActiveLayer( board, { targetItem } );
                        ActivatePcbLayerForJump( this, prefLayer );

                        if( selTool )
                        {
                            selTool->ClearSelection( true );
                            selTool->AddItemToSel( targetItem, false );
                        }

                        ClearNeedsInitialZoomFit();
                        const BOX2I focusBox = ComputePcbTightFocusBBox( targetItem );

                        if( zoomFit && selTool )
                            selTool->ZoomFitCrossProbeBBox( PadPcbZoomBox( focusBox ) );

                        PCB_LAYER_ID layer = IsCopperLayer( prefLayer )
                                                     ? prefLayer
                                                     : targetItem->GetLayer();
                        FocusOnItem( targetItem, layer, true );
                        lixteen::wb::LixteenTriggerTargetBeacon( this, focusBox );
                        Sync3DViewerFromPcbItems( this, { targetItem }, {}, true );

                        if( GetCanvas() )
                            GetCanvas()->Refresh();

                        if( crossProbe )
                        {
                            std::deque<EDA_ITEM*> selQueue{ targetItem };
                            SendSelectItemsToSch( selQueue, targetItem, true );
                        }
                        else
                        {
                            EmitLixteenPcbLinkContext( this );
                        }

                        reply["ok"]       = true;
                        reply["net_name"] = netStr;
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

        if( payload == "LIXTEEN_GET_STAGE_COUNTS" )
        {
            aHandled = true;
            nlohmann::json counts = {
                { "fp", board ? static_cast<int>( board->Footprints().size() ) : 0 },
                { "tracks", board ? static_cast<int>( board->Tracks().size() ) : 0 },
                { "zones", board ? static_cast<int>( board->Zones().size() ) : 0 },
            };
            payload = counts.dump();
            break;
        }

        if( payload == "LIXTEEN_CLEAR_PCB_DRC" )
        {
            aHandled = true;
            if( board )
            {
                if( GetCanvas() && GetCanvas()->GetView() )
                {
                    for( PCB_MARKER* marker : board->Markers() )
                    {
                        if( marker->GetSeverity() != RPT_SEVERITY_EXCLUSION )
                            GetCanvas()->GetView()->Remove( marker );
                    }
                }
                // Clearing transient results must preserve both saved exclusions
                // and the document's pre-existing dirty state.
                board->DeleteMARKERs( true, false );
                if( GetCanvas() )
                    GetCanvas()->Refresh();
            }
            payload = "OK";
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

            if( !board )
            {
                payload = lixteen::ai::SerializePcbEvidenceJson( snap );
                break;
            }

            board->BuildConnectivity();

            const BOARD_DESIGN_SETTINGS& bds = board->GetDesignSettings();
            snap.pcb_present                 = true;
            snap.pcb_file_path               = toUtf8( GetCurrentFileName() );
            snap.copper_layer_count          = board->GetCopperLayerCount();
            snap.board_min_track_width_mm    = pcbIUScale.IUTomm( bds.m_TrackMinWidth );
            snap.board_min_clearance_mm      = pcbIUScale.IUTomm( bds.m_MinClearance );
            snap.board_min_via_dia_mm        = pcbIUScale.IUTomm( bds.m_ViasMinSize );
            snap.board_min_through_drill_mm  = pcbIUScale.IUTomm( bds.m_MinThroughDrill );

            {
                double bMinX = 1e9, bMinY = 1e9, bMaxX = -1e9, bMaxY = -1e9;
                int    edgeItems = 0;
                for( const BOARD_ITEM* item : board->Drawings() )
                {
                    if( !item || item->GetLayer() != Edge_Cuts || item->Type() != PCB_SHAPE_T )
                        continue;
                    const BOX2I ebb = item->GetBoundingBox();
                    bMinX = std::min( bMinX, pcbIUScale.IUTomm( ebb.GetLeft() ) );
                    bMinY = std::min( bMinY, pcbIUScale.IUTomm( ebb.GetTop() ) );
                    bMaxX = std::max( bMaxX, pcbIUScale.IUTomm( ebb.GetRight() ) );
                    bMaxY = std::max( bMaxY, pcbIUScale.IUTomm( ebb.GetBottom() ) );
                    ++edgeItems;
                }
                if( edgeItems > 0 && bMaxX > bMinX && bMaxY > bMinY )
                {
                    snap.board_min_x_mm  = bMinX;
                    snap.board_min_y_mm  = bMinY;
                    snap.board_max_x_mm  = bMaxX;
                    snap.board_max_y_mm  = bMaxY;
                    snap.board_width_mm  = bMaxX - bMinX;
                    snap.board_height_mm = bMaxY - bMinY;
                }
            }

            std::map<std::string, lixteen::ai::PcbNetGeometryEvidence> netMap;
            std::map<std::string, std::set<std::string>>               netLayers;
            std::map<std::string, double>                              minSampleWidth;

            for( const FOOTPRINT* fp : board->Footprints() )
            {
                if( !fp )
                    continue;

                lixteen::ai::PcbFootprintEvidence fe;
                fe.uuid       = toUtf8( fp->m_Uuid.AsString() );
                fe.ref_des    = toUtf8( fp->GetReference() );
                fe.value      = toUtf8( fp->GetValue() );
                fe.fpid       = toUtf8( fp->GetFPIDAsString() );
                fe.layer_id   = static_cast<int>( fp->GetLayer() );
                fe.layer_name = toUtf8( board->GetLayerName( fp->GetLayer() ) );
                fe.is_dnp     = fp->IsDNP();

                const VECTOR2I fpPos = fp->GetPosition();
                fe.pos_x_iu          = fpPos.x;
                fe.pos_y_iu          = fpPos.y;
                fe.x_mm              = pcbIUScale.IUTomm( fpPos.x );
                fe.y_mm              = pcbIUScale.IUTomm( fpPos.y );
                fe.angle_deg         = fp->GetOrientationDegrees();

                double fMinX = 1e9, fMinY = 1e9, fMaxX = -1e9, fMaxY = -1e9;
                const SHAPE_POLY_SET& cy = fp->GetCourtyard( fp->GetLayer() );
                if( cy.OutlineCount() > 0 )
                {
                    const BOX2I cyBox = cy.BBox();
                    fMinX = pcbIUScale.IUTomm( cyBox.GetLeft() );
                    fMinY = pcbIUScale.IUTomm( cyBox.GetTop() );
                    fMaxX = pcbIUScale.IUTomm( cyBox.GetRight() );
                    fMaxY = pcbIUScale.IUTomm( cyBox.GetBottom() );
                }

                for( const PAD* pad : fp->Pads() )
                {
                    if( !pad )
                        continue;

                    const BOX2I pbb = pad->GetBoundingBox();
                    fMinX = std::min( fMinX, pcbIUScale.IUTomm( pbb.GetLeft() ) );
                    fMinY = std::min( fMinY, pcbIUScale.IUTomm( pbb.GetTop() ) );
                    fMaxX = std::max( fMaxX, pcbIUScale.IUTomm( pbb.GetRight() ) );
                    fMaxY = std::max( fMaxY, pcbIUScale.IUTomm( pbb.GetBottom() ) );

                    lixteen::ai::PcbPadEvidence pe;
                    pe.uuid         = toUtf8( pad->m_Uuid.AsString() );
                    pe.pad_number   = toUtf8( pad->GetNumber() );
                    pe.net_name     = toUtf8( pad->GetNetname() );
                    pe.is_thru_hole = pad->HasHole();
                    pe.drill_mm     = pcbIUScale.IUTomm( pad->GetDrillSizeX() );
                    pe.size_x_mm    = pcbIUScale.IUTomm( pad->GetSizeX() );
                    pe.size_y_mm    = pcbIUScale.IUTomm( pad->GetSizeY() );

                    const VECTOR2I padPos = pad->GetPosition();
                    pe.pos_x_iu           = padPos.x;
                    pe.pos_y_iu           = padPos.y;
                    pe.x_mm               = pcbIUScale.IUTomm( padPos.x );
                    pe.y_mm               = pcbIUScale.IUTomm( padPos.y );

                    if( !pe.net_name.empty() )
                    {
                        auto& netEntry    = netMap[pe.net_name];
                        netEntry.net_name = pe.net_name;
                        if( netEntry.net_code == 0 )
                            netEntry.net_code = pad->GetNetCode();
                        ++netEntry.pad_count;
                        if( netEntry.sample_item_uuid.empty() )
                        {
                            netEntry.sample_item_uuid = pe.uuid;
                            netEntry.sample_layer_id  = fe.layer_id;
                            netEntry.sample_pos_x_iu  = pe.pos_x_iu;
                            netEntry.sample_pos_y_iu  = pe.pos_y_iu;
                            netEntry.sample_x_mm      = pe.x_mm;
                            netEntry.sample_y_mm      = pe.y_mm;
                        }
                    }

                    fe.pads.push_back( std::move( pe ) );
                }

                if( fMaxX >= fMinX && fMaxY >= fMinY )
                {
                    fe.bbox_width_mm  = fMaxX - fMinX;
                    fe.bbox_height_mm = fMaxY - fMinY;
                }

                snap.pcb_footprints.push_back( std::move( fe ) );
            }

            for( const PCB_TRACK* trk : board->Tracks() )
            {
                if( !trk )
                    continue;

                const std::string netName = toUtf8( trk->GetNetname() );
                if( netName.empty() )
                    continue;

                auto& netEntry    = netMap[netName];
                netEntry.net_name = netName;
                if( netEntry.net_code == 0 )
                    netEntry.net_code = trk->GetNetCode();

                if( trk->Type() == PCB_VIA_T )
                {
                    const PCB_VIA* via = static_cast<const PCB_VIA*>( trk );
                    ++netEntry.via_count;
                    const double drillMm = pcbIUScale.IUTomm( via->GetDrillValue() );
                    if( drillMm > 0.0
                        && ( netEntry.min_via_drill_mm <= 0.0 || drillMm < netEntry.min_via_drill_mm ) )
                    {
                        netEntry.min_via_drill_mm = drillMm;
                    }
                    continue;
                }

                ++netEntry.track_segment_count;
                netEntry.total_track_length_mm += pcbIUScale.IUTomm( trk->GetLength() );
                const double widthMm = pcbIUScale.IUTomm( trk->GetWidth() );
                if( widthMm > 0.0 )
                {
                    if( netEntry.min_track_width_mm <= 0.0 || widthMm < netEntry.min_track_width_mm )
                        netEntry.min_track_width_mm = widthMm;
                    if( widthMm > netEntry.max_track_width_mm )
                        netEntry.max_track_width_mm = widthMm;
                }
                netLayers[netName].insert( toUtf8( board->GetLayerName( trk->GetLayer() ) ) );

                auto wIt = minSampleWidth.find( netName );
                if( wIt == minSampleWidth.end() || ( widthMm > 0.0 && widthMm < wIt->second ) )
                {
                    if( widthMm > 0.0 )
                        minSampleWidth[netName] = widthMm;
                    const VECTOR2I fpos       = trk->GetFocusPosition();
                    netEntry.sample_item_uuid = toUtf8( trk->m_Uuid.AsString() );
                    netEntry.sample_layer_id  = static_cast<int>( trk->GetLayer() );
                    netEntry.sample_pos_x_iu  = fpos.x;
                    netEntry.sample_pos_y_iu  = fpos.y;
                    netEntry.sample_x_mm      = pcbIUScale.IUTomm( fpos.x );
                    netEntry.sample_y_mm      = pcbIUScale.IUTomm( fpos.y );
                }
            }

            for( const ZONE* zone : board->Zones() )
            {
                if( !zone || zone->GetIsRuleArea() )
                    continue;

                ++snap.pcb_zone_count;
                if( !zone->IsFilled() )
                    ++snap.pcb_unfilled_zone_count;

                const std::string netName = toUtf8( zone->GetNetname() );
                if( netName.empty() )
                    continue;

                auto& netEntry    = netMap[netName];
                netEntry.net_name = netName;
                if( netEntry.net_code == 0 )
                    netEntry.net_code = zone->GetNetCode();
                ++netEntry.zone_count;
            }

            for( auto& [name, netEntry] : netMap )
            {
                const auto lit = netLayers.find( name );
                if( lit != netLayers.end() )
                {
                    netEntry.layers.assign( lit->second.begin(), lit->second.end() );
                }
                snap.pcb_nets.push_back( std::move( netEntry ) );
            }

            payload = lixteen::ai::SerializePcbEvidenceJson( snap );
            break;
        }

        break;
    } while( false );
}
