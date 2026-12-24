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
#include <lixteen_ui_fonts.h>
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

void PCB_EDIT_FRAME::lixteenHandlePcbEditAiMail( std::string& payload, bool& aHandled )
{
    BOARD* board = GetBoard();
    (void)board;
    do
    {
        if( payload.rfind( "LIXTEEN_QUICK_PLACE_FOOTPRINT:", 0 ) == 0 )
        {
            aHandled = true;
            const std::string body = payload.substr( std::strlen( "LIXTEEN_QUICK_PLACE_FOOTPRINT:" ) );
            nlohmann::json req = nlohmann::json::parse( body, nullptr, false );
            nlohmann::json reply = { { "ok", false }, { "error", "" } };
            KIGFX::VIEW_CONTROLS* viewControls = GetCanvas() ? GetCanvas()->GetViewControls() : nullptr;
            BOARD_EDITOR_CONTROL* bec = m_toolManager ? m_toolManager->GetTool<BOARD_EDITOR_CONTROL>() : nullptr;
            if( !req.is_object() || !board || !m_toolManager || !viewControls )
            {
                reply["error"] = "invalid_request_or_no_board";
                payload = reply.dump();
                break;
            }
            if( bec && bec->PlacingFootprint() )
            {
                reply["error"] = "placement_in_progress";
                payload = reply.dump();
                break;
            }

            auto safeJsonStr = [&]( const char* key ) -> std::string
            {
                return ( req.contains( key ) && req[key].is_string() ) ? req[key].get<std::string>()
                                                                       : std::string();
            };
            const std::string fpidStr = safeJsonStr( "fpid" );
            const std::string valStr  = safeJsonStr( "value" );
            const std::string partId  = safeJsonStr( "part_id" );
            const std::string lcscStr = safeJsonStr( "lcsc_part" );
            const std::string mpnStr  = safeJsonStr( "mpn" );
            const std::string mfrStr  = safeJsonStr( "manufacturer" );

            LIB_ID libId;
            if( fpidStr.empty() || libId.Parse( UTF8( fpidStr ) ) >= 0 )
            {
                reply["error"] = "invalid_fpid";
                payload = reply.dump();
                break;
            }

            FOOTPRINT_LIBRARY_ADAPTER* adapter = PROJECT_PCB::FootprintLibAdapter( &Prj() );
            if( !adapter )
            {
                reply["error"] = "no_footprint_adapter";
                payload = reply.dump();
                break;
            }

            const wxString wxLib = libId.GetUniStringLibNickname();
            adapter->ReloadLibraryEntry( wxLib, LIBRARY_TABLE_SCOPE::BOTH );
            (void) adapter->LoadLibraryEntry( wxLib );

            FOOTPRINT* newFootprint = adapter->LoadFootprint( libId, false );
            if( !newFootprint )
            {
                reply["error"] = "footprint_not_found:" + fpidStr;
                payload = reply.dump();
                break;
            }

            if( !valStr.empty() )
                newFootprint->SetValue( wxString::FromUTF8( valStr ) );

            auto setCustomField = [&]( const wxString& name, const std::string& val )
            {
                if( val.empty() )
                    return;
                PCB_FIELD* fld = newFootprint->GetField( name );
                if( !fld )
                {
                    fld = new PCB_FIELD( newFootprint, FIELD_T::USER, name );
                    fld->SetVisible( false );
                    newFootprint->Add( fld );
                }
                fld->SetText( wxString::FromUTF8( val ) );
            };
            setCustomField( wxS( "PartID" ), partId );
            setCustomField( wxS( "LCSC" ), lcscStr );
            setCustomField( wxS( "MPN" ), mpnStr );
            setCustomField( wxS( "Manufacturer" ), mfrStr );

            PCBNEW_SETTINGS* cfg = dynamic_cast<PCBNEW_SETTINGS*>( config() );
            newFootprint->SetLink( niluuid );
            for( PAD* pad : newFootprint->Pads() )
            {
                if( cfg )
                    pad->SetLocalRatsnestVisible( cfg->m_Display.m_ShowGlobalRatsnest );
                pad->SetNetCode( 0 );
            }
            if( cfg && newFootprint->IsFlipped() )
                newFootprint->Flip( newFootprint->GetPosition(), cfg->m_FlipDirection );

            BOARD_COMMIT commit( this );
            commit.Add( newFootprint );
            PlaceFootprint( newFootprint, true, VECTOR2I( 0, 0 ) );
            commit.Push( _( "Insert Footprint" ) );

            Raise();
            m_toolManager->PostAction( PCB_ACTIONS::placeFootprint, newFootprint );

            reply["ok"] = true;
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "M5_PCB_CMD:", 0 ) == 0 )
        {
            aHandled = true;
            lixteen::agent::PcbMutationCommand  cmd;
            lixteen::agent::EditorMutationReply reply;

            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            if( m_toolManager && cmd.action != "query_board_geometry" &&
                cmd.action != "export_preview_png" && cmd.action != "save" )
            {
                m_toolManager->DeactivateTool();
            }

            const int undoBefore = GetUndoCommandCount();

            auto syncPcbView = [&]()
            {
                board->BuildConnectivity();
                if( GetCanvas() )
                {
                    GetCanvas()->GetView()->UpdateItems();
                    GetCanvas()->Refresh();
                }
            };

            auto stripLeadingSlash = []( const std::string& n ) -> std::string
            {
                return ( !n.empty() && n[0] == '/' ) ? n.substr( 1 ) : n;
            };

            auto netMatchesList = [&]( const std::string& boardNet, const std::vector<std::string>& targets ) -> bool
            {
                const std::string bn = stripLeadingSlash( boardNet );
                for( const auto& t : targets )
                {
                    if( t == boardNet || ( !bn.empty() && stripLeadingSlash( t ) == bn ) )
                        return true;
                }
                return false;
            };

            auto findBoardNet = [&]( const std::string& name ) -> NETINFO_ITEM*
            {
                if( name.empty() )
                    return nullptr;
                if( NETINFO_ITEM* exact = board->FindNet( wxString::FromUTF8( name ) ) )
                    return exact;
                const std::string target = stripLeadingSlash( name );
                for( NETINFO_ITEM* ni : board->GetNetInfo() )
                {
                    if( ni && stripLeadingSlash( toUtf8( ni->GetNetname() ) ) == target )
                        return ni;
                }
                return nullptr;
            };

            auto reinitDrcEngine = [&]()
            {
                BOARD_DESIGN_SETTINGS& curBds = board->GetDesignSettings();
                if( curBds.m_DRCEngine )
                {
                    try
                    {
                        curBds.m_DRCEngine->InitEngine( GetDesignRulesPath() );
                    }
                    catch( const PARSE_ERROR& )
                    {
                    }
                }
            };

            auto populateBoardGeometry = [&]( lixteen::agent::EditorMutationReply& out )
            {
                out.has_pcb_geometry = true;

                // 1. Extract Edge.Cuts outline & board_only mounting holes
                int    edgeSegCount  = 0;
                int    edgeArcCount  = 0;
                double arcRadiusMm   = 0.0;
                double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
                for( BOARD_ITEM* item : board->Drawings() )
                {
                    if( !item || item->GetLayer() != Edge_Cuts || item->Type() != PCB_SHAPE_T )
                        continue;

                    PCB_SHAPE* shape = static_cast<PCB_SHAPE*>( item );
                    if( shape->GetShape() == SHAPE_T::ARC )
                    {
                        ++edgeArcCount;
                        if( arcRadiusMm <= 0.0 )
                            arcRadiusMm = pcbIUScale.IUTomm( shape->GetRadius() );
                    }
                    else if( shape->GetShape() == SHAPE_T::SEGMENT || shape->GetShape() == SHAPE_T::RECTANGLE )
                    {
                        ++edgeSegCount;
                    }
                    else
                    {
                        ++edgeSegCount;
                    }

                    BOX2I bb = shape->GetBoundingBox();
                    minX = std::min( minX, pcbIUScale.IUTomm( bb.GetLeft() ) );
                    minY = std::min( minY, pcbIUScale.IUTomm( bb.GetTop() ) );
                    maxX = std::max( maxX, pcbIUScale.IUTomm( bb.GetRight() ) );
                    maxY = std::max( maxY, pcbIUScale.IUTomm( bb.GetBottom() ) );
                }

                if( ( edgeSegCount + edgeArcCount ) > 0 && maxX > minX && maxY > minY )
                {
                    out.pcb_outline.has_outline = true;
                    out.pcb_outline.x_mm        = minX;
                    out.pcb_outline.y_mm        = minY;
                    out.pcb_outline.width_mm    = maxX - minX;
                    out.pcb_outline.height_mm   = maxY - minY;

                    if( edgeArcCount == 4 && edgeSegCount <= 4 )
                    {
                        out.pcb_outline.shape            = "rounded_rect";
                        out.pcb_outline.corner_radius_mm = arcRadiusMm;
                    }
                    else if( edgeArcCount == 0 && edgeSegCount <= 4 )
                    {
                        out.pcb_outline.shape = "rect";
                    }
                    else
                    {
                        SHAPE_POLY_SET poly;
                        if( board->GetBoardPolygonOutlines( poly, false, nullptr, false, false ) &&
                            poly.OutlineCount() > 0 )
                        {
                            out.pcb_outline.shape = "polygon";
                            const SHAPE_LINE_CHAIN& chain = poly.COutline( 0 );
                            for( int vi = 0; vi < chain.PointCount(); ++vi )
                            {
                                const VECTOR2I& pt = chain.CPoint( vi );
                                out.pcb_outline.points.push_back( {
                                    pcbIUScale.IUTomm( pt.x ),
                                    pcbIUScale.IUTomm( pt.y ),
                                } );
                            }
                        }
                        else
                        {
                            out.pcb_outline.shape = "rect";
                        }
                    }
                }

                // 2. Design rules & NetClasses
                BOARD_DESIGN_SETTINGS& bds = board->GetDesignSettings();
                out.pcb_rules.copper_layers            = board->GetCopperLayerCount();
                out.pcb_rules.copper_layer_names.clear();
                {
                    const LSET cuEnabled = board->GetEnabledLayers() & LSET::AllCuMask();
                    for( PCB_LAYER_ID lid : cuEnabled.CuStack() )
                        out.pcb_rules.copper_layer_names.push_back( toUtf8( BOARD::GetStandardLayerName( lid ) ) );
                }
                out.pcb_rules.board_thickness_mm       = pcbIUScale.IUTomm( bds.GetBoardThickness() );
                out.pcb_rules.min_track_width_mm       = pcbIUScale.IUTomm( bds.m_TrackMinWidth );
                out.pcb_rules.min_via_diameter_mm      = pcbIUScale.IUTomm( bds.m_ViasMinSize );
                out.pcb_rules.min_via_drill_mm         = pcbIUScale.IUTomm( bds.m_MinThroughDrill );
                out.pcb_rules.copper_edge_clearance_mm = pcbIUScale.IUTomm( bds.m_CopperEdgeClearance );
                out.pcb_rules.hole_clearance_mm        = pcbIUScale.IUTomm( bds.m_HoleClearance );
                out.pcb_rules.hole_to_hole_mm          = pcbIUScale.IUTomm( bds.m_HoleToHoleMin );
                out.pcb_rules.min_microvia_diameter_mm = pcbIUScale.IUTomm( bds.m_MicroViasMinSize );
                out.pcb_rules.min_microvia_drill_mm    = pcbIUScale.IUTomm( bds.m_MicroViasMinDrill );
                if( bds.m_NetSettings )
                {
                    if( auto defNc = bds.m_NetSettings->GetDefaultNetclass() )
                    {
                        out.pcb_rules.track_width_mm  = pcbIUScale.IUTomm( defNc->GetTrackWidth() );
                        out.pcb_rules.clearance_mm    = pcbIUScale.IUTomm( defNc->GetClearance() );
                        out.pcb_rules.via_diameter_mm = pcbIUScale.IUTomm( defNc->GetViaDiameter() );
                        out.pcb_rules.via_drill_mm    = pcbIUScale.IUTomm( defNc->GetViaDrill() );
                    }
                    for( NETINFO_ITEM* netItem : board->GetNetInfo() )
                    {
                        if( !netItem || netItem->GetNetCode() <= 0 || netItem->GetNetname().IsEmpty() )
                            continue;
                        if( auto nc = bds.m_NetSettings->GetEffectiveNetClass( netItem->GetNetname() ) )
                        {
                            out.pcb_net_rules.push_back( {
                                toUtf8( netItem->GetNetname() ),
                                pcbIUScale.IUTomm( nc->GetTrackWidth() ),
                                pcbIUScale.IUTomm( nc->GetClearance() ),
                                pcbIUScale.IUTomm( nc->GetViaDiameter() ),
                                pcbIUScale.IUTomm( nc->GetViaDrill() ),
                            } );
                        }
                    }
                }

                // 3. Footprints & canonical unrotated courtyard + pads
                for( FOOTPRINT* fp : board->Footprints() )
                {
                    if( !fp ) continue;

                    lixteen::agent::PcbLiveFootprintInfo finfo;
                    finfo.uuid          = toUtf8( fp->m_Uuid.AsString() );
                    finfo.ref           = toUtf8( fp->GetReference() );
                    finfo.fpid          = fp->GetFPID().Format();
                    finfo.value         = toUtf8( fp->GetValue() );
                    finfo.x_mm          = pcbIUScale.IUTomm( fp->GetPosition().x );
                    finfo.y_mm          = pcbIUScale.IUTomm( fp->GetPosition().y );
                    finfo.angle_deg     = fp->GetOrientationDegrees();
                    finfo.layer         = ( fp->GetLayer() == B_Cu ) ? "B.Cu" : "F.Cu";
                    finfo.locked        = fp->IsLocked();
                    finfo.is_board_only = ( fp->GetAttributes() & FP_BOARD_ONLY ) != 0;

                    std::map<std::pair<std::string, size_t>, std::pair<double, double>> localPadCoords;
                    {
                        std::unique_ptr<EDA_ITEM> cloneBase( fp->Clone() );
                        FOOTPRINT* canon = static_cast<FOOTPRINT*>( cloneBase.get() );
                        if( canon )
                        {
                            if( canon->GetLayer() == B_Cu )
                                canon->Flip( canon->GetPosition(), FLIP_DIRECTION::LEFT_RIGHT );
                            canon->SetOrientationDegrees( 0.0 );
                            canon->SetPosition( VECTOR2I( 0, 0 ) );
                            canon->BuildCourtyardCaches();
                            const SHAPE_POLY_SET& cy = canon->GetCourtyard( F_Cu );
                            if( cy.OutlineCount() > 0 )
                            {
                                BOX2I cyBox = cy.BBox();
                                finfo.local_crtyd_min_x_mm = pcbIUScale.IUTomm( cyBox.GetLeft() );
                                finfo.local_crtyd_min_y_mm = pcbIUScale.IUTomm( cyBox.GetTop() );
                                finfo.local_crtyd_max_x_mm = pcbIUScale.IUTomm( cyBox.GetRight() );
                                finfo.local_crtyd_max_y_mm = pcbIUScale.IUTomm( cyBox.GetBottom() );
                            }
                            size_t cIdx = 0;
                            for( PAD* cp : canon->Pads() )
                            {
                                if( cp )
                                {
                                    localPadCoords[{ toUtf8( cp->GetNumber() ), cIdx }] = {
                                        pcbIUScale.IUTomm( cp->GetPosition().x ),
                                        pcbIUScale.IUTomm( cp->GetPosition().y ),
                                    };
                                }
                                ++cIdx;
                            }
                        }
                    }

                    size_t pIdx = 0;
                    for( PAD* pad : fp->Pads() )
                    {
                        if( !pad )
                        {
                            ++pIdx;
                            continue;
                        }
                        lixteen::agent::PcbLivePadInfo pinfo;
                        pinfo.pad_number = toUtf8( pad->GetNumber() );
                        pinfo.world_x_mm = pcbIUScale.IUTomm( pad->GetPosition().x );
                        pinfo.world_y_mm = pcbIUScale.IUTomm( pad->GetPosition().y );
                        const auto lpIt = localPadCoords.find( { pinfo.pad_number, pIdx } );
                        if( lpIt != localPadCoords.end() )
                        {
                            pinfo.local_x_mm = lpIt->second.first;
                            pinfo.local_y_mm = lpIt->second.second;
                        }
                        const LSET lset = pad->GetLayerSet() & LSET::AllCuMask();
                        BOX2I padBox = !lset.CuStack().empty()
                                           ? pad->GetBoundingBox( lset.CuStack().front() )
                                           : pad->GetBoundingBox();
                        pinfo.size_x_mm = std::max( 0.1, pcbIUScale.IUTomm( padBox.GetWidth() ) );
                        pinfo.size_y_mm = std::max( 0.1, pcbIUScale.IUTomm( padBox.GetHeight() ) );
                        pinfo.drill_mm  = pcbIUScale.IUTomm( std::max( pad->GetDrillSizeX(), pad->GetDrillSizeY() ) );
                        pinfo.is_tht    = ( pad->GetAttribute() == PAD_ATTRIB::PTH );
                        pinfo.is_npth   = ( pad->GetAttribute() == PAD_ATTRIB::NPTH );
                        pinfo.net_name  = toUtf8( pad->GetNetname() );

                        for( PCB_LAYER_ID lid : lset.CuStack() )
                            pinfo.copper_layers.push_back( toUtf8( BOARD::GetStandardLayerName( lid ) ) );

                        if( finfo.is_board_only && pinfo.is_npth )
                        {
                            out.pcb_outline.mounting_holes.push_back( {
                                pinfo.world_x_mm,
                                pinfo.world_y_mm,
                                pinfo.drill_mm > 0.0 ? pinfo.drill_mm : 2.7,
                                std::max( pinfo.size_x_mm, pinfo.size_y_mm ),
                                false,
                                finfo.ref,
                            } );
                        }
                        finfo.pads.push_back( std::move( pinfo ) );
                        ++pIdx;
                    }
                    out.pcb_footprints.push_back( std::move( finfo ) );
                }

                // 4. Existing tracks & vias
                for( PCB_TRACK* tr : board->Tracks() )
                {
                    if( !tr ) continue;
                    if( tr->Type() == PCB_VIA_T )
                    {
                        PCB_VIA* via = static_cast<PCB_VIA*>( tr );
                        PCB_LAYER_ID vTop = F_Cu;
                        PCB_LAYER_ID vBot = B_Cu;
                        via->LayerPair( &vTop, &vBot );
                        std::string vType = "through";
                        switch( via->GetViaType() )
                        {
                        case VIATYPE::MICROVIA: vType = "microvia"; break;
                        case VIATYPE::BLIND:    vType = "blind";    break;
                        case VIATYPE::BURIED:   vType = "buried";   break;
                        default:                vType = "through";  break;
                        }
                        std::string bdMode = "none";
                        switch( via->GetBackdrillMode() )
                        {
                        case BACKDRILL_MODE::BACKDRILL_TOP:    bdMode = "top";    break;
                        case BACKDRILL_MODE::BACKDRILL_BOTTOM: bdMode = "bottom"; break;
                        case BACKDRILL_MODE::BACKDRILL_BOTH:   bdMode = "both";   break;
                        default:                               bdMode = "none";   break;
                        }
                        const PCB_LAYER_ID bdTop = via->GetTopBackdrillLayer();
                        const PCB_LAYER_ID bdBot = via->GetBottomBackdrillLayer();
                        out.pcb_vias.push_back( {
                            pcbIUScale.IUTomm( via->GetPosition().x ),
                            pcbIUScale.IUTomm( via->GetPosition().y ),
                            pcbIUScale.IUTomm( via->GetWidth() ),
                            pcbIUScale.IUTomm( via->GetDrillValue() ),
                            toUtf8( BOARD::GetStandardLayerName( vTop ) ),
                            toUtf8( BOARD::GetStandardLayerName( vBot ) ),
                            toUtf8( via->GetNetname() ),
                            vType,
                            bdMode,
                            IsCopperLayer( bdTop ) ? toUtf8( BOARD::GetStandardLayerName( bdTop ) ) : std::string(),
                            IsCopperLayer( bdBot ) ? toUtf8( BOARD::GetStandardLayerName( bdBot ) ) : std::string(),
                        } );
                    }
                    else
                    {
                        out.pcb_tracks.push_back( {
                            pcbIUScale.IUTomm( tr->GetStart().x ),
                            pcbIUScale.IUTomm( tr->GetStart().y ),
                            pcbIUScale.IUTomm( tr->GetEnd().x ),
                            pcbIUScale.IUTomm( tr->GetEnd().y ),
                            pcbIUScale.IUTomm( tr->GetWidth() ),
                            toUtf8( BOARD::GetStandardLayerName( tr->GetLayer() ) ),
                            toUtf8( tr->GetNetname() ),
                        } );
                    }
                }

                // 5. Existing zones
                for( ZONE* zn : board->Zones() )
                {
                    if( !zn ) continue;
                    lixteen::agent::PcbLiveZoneInfo zinfo;
                    zinfo.uuid             = toUtf8( zn->m_Uuid.AsString() );
                    zinfo.net_name         = toUtf8( zn->GetNetname() );
                    zinfo.is_filled        = zn->IsFilled();
                    zinfo.outline_area_mm2 = zn->Outline() ? ( zn->Outline()->Area() / 1e12 ) : 0.0;
                    if( zn->Outline() && zn->Outline()->OutlineCount() > 0 )
                    {
                        const BOX2I zbb = zn->Outline()->BBox();
                        zinfo.min_x_mm  = pcbIUScale.IUTomm( zbb.GetLeft() );
                        zinfo.min_y_mm  = pcbIUScale.IUTomm( zbb.GetTop() );
                        zinfo.max_x_mm  = pcbIUScale.IUTomm( zbb.GetRight() );
                        zinfo.max_y_mm  = pcbIUScale.IUTomm( zbb.GetBottom() );
                    }
                    const LSET zlset       = zn->GetLayerSet() & LSET::AllCuMask();
                    for( PCB_LAYER_ID lid : zlset.CuStack() )
                        zinfo.layers.push_back( toUtf8( BOARD::GetStandardLayerName( lid ) ) );
                    out.pcb_zones.push_back( std::move( zinfo ) );
                }
            };

            if( !lixteen::agent::ParsePcbMutationCommandJson( payload.substr( 11 ), cmd ) )
            {
                reply.error = "无效的 PCB 工具命令 JSON";
            }
            else if( !board )
            {
                reply.error = "当前未打开 PCB 板文件";
            }
            else if( cmd.action == "save" )
            {
                reply.ok               = SavePcbFile( Prj().AbsolutePath( board->GetFileName() ), false, false );
                reply.undo_stack_depth = GetUndoCommandCount();
                if( !reply.ok )
                    reply.error = "保存 PCB 文件失败";
            }
            else if( cmd.action == "query_board_geometry" )
            {
                populateBoardGeometry( reply );
                reply.ok               = true;
                reply.undo_stack_depth = GetUndoCommandCount();
            }
            else if( cmd.action == "sync_from_schematic" )
            {
                LIBRARY_MANAGER& manager = Pgm().GetLibraryManager();
                manager.AbortAsyncLoads();
                const wxString projDir = Prj().GetProjectDirectory();
                if( !projDir.IsEmpty() )
                    manager.LoadProjectTables( projDir, { LIBRARY_TABLE_TYPE::FOOTPRINT } );
                else
                    manager.LoadProjectTables( { LIBRARY_TABLE_TYPE::FOOTPRINT } );

                if( FOOTPRINT_LIBRARY_ADAPTER* adapter = PROJECT_PCB::FootprintLibAdapter( &Prj() ) )
                {
                    if( auto projTblOpt = adapter->ProjectTable(); projTblOpt && *projTblOpt )
                    {
                        for( const LIBRARY_TABLE_ROW& row : ( *projTblOpt )->Rows() )
                        {
                            const wxString nick = row.Nickname();
                            manager.ReloadLibraryEntry( LIBRARY_TABLE_TYPE::FOOTPRINT, nick,
                                                          LIBRARY_TABLE_SCOPE::PROJECT );
                            manager.LoadLibraryEntry( LIBRARY_TABLE_TYPE::FOOTPRINT, nick );
                            try
                            {
                                adapter->RefreshLibraryIfChanged( nick );
                            }
                            catch( const IO_ERROR& )
                            {
                            }
                        }
                    }
                }

                NETLIST     netlist;
                std::string netlistPayload;
                bool        fetched = false;
                wxString    fetchErr;

                Kiway().ExpressMail( FRAME_SCH, MAIL_SCH_GET_NETLIST, netlistPayload, this );
                if( netlistPayload.empty() )
                {
                    fetchErr = wxS( "原理图网表提取为空，请确认原理图已打开且包含有效器件" );
                }
                else
                {
                    try
                    {
                        auto* lineReader = new STRING_LINE_READER( netlistPayload, wxS( "Eeschema netlist" ) );
                        KICAD_NETLIST_READER netlistReader( lineReader, &netlist );
                        netlistReader.LoadNetlist();
                        netlist.SortByReference();
                        netlist.SetFindByTimeStamp( cmd.update_footprint_links );
                        netlist.SetReplaceFootprints( cmd.replace_footprints );
                        fetched = true;
                    }
                    catch( const IO_ERROR& ioe )
                    {
                        fetchErr = ioe.Problem() + wxS( " : " ) + ioe.What();
                    }
                }

                // Use the native updater with the exact same matching options. In dry run
                // missing libraries, footprints and pad mismatches are reported before a commit.
                if( fetched )
                {
                    WX_STRING_REPORTER preview;
                    BOARD_NETLIST_UPDATER preflight( this, board );
                    preflight.SetReporter( &preview );
                    preflight.SetIsDryRun( true );
                    preflight.SetLookupByTimestamp( cmd.update_footprint_links );
                    preflight.SetDeleteUnusedFootprints( cmd.delete_unused_footprints );
                    preflight.SetReplaceFootprints( cmd.replace_footprints );
                    if( !preflight.UpdateNetlist( netlist ) ||
                        preview.HasMessageOfSeverity( RPT_SEVERITY_ERROR ) )
                    {
                        fetched = false;
                        reply.report_text = toUtf8( preview.GetMessages() );
                        fetchErr = wxS( "同步预检失败，未提交更改。" ) + preview.GetMessages();
                        reply.undo_stack_depth = GetUndoCommandCount();
                    }
                }
                if( !fetched )
                {
                    reply.error = fetchErr.IsEmpty() ? "从原理图提取网表失败" : toUtf8( fetchErr );
                }
                else
                {
                    if( m_toolManager )
                    {
                        m_toolManager->DeactivateTool();
                        m_toolManager->RunAction( ACTIONS::selectionClear );
                    }

                    WX_STRING_REPORTER    reporter;
                    BOARD_NETLIST_UPDATER updater( this, board );
                    updater.SetReporter( &reporter );
                    updater.SetIsDryRun( false );
                    updater.SetLookupByTimestamp( cmd.update_footprint_links );
                    updater.SetDeleteUnusedFootprints( cmd.delete_unused_footprints );
                    updater.SetReplaceFootprints( cmd.replace_footprints );

                    const bool updated = updater.UpdateNetlist( netlist );
                    bool       runDrag = false;
                    OnNetlistChanged( updater, &runDrag );

                    if( m_toolManager )
                        m_toolManager->RunAction( ACTIONS::selectionClear );

                    for( FOOTPRINT* fp : board->Footprints() )
                    {
                        if( fp )
                            fp->SetAttributes( fp->GetAttributes() & ~FP_JUST_ADDED );
                    }

                    board->SynchronizeNetsAndNetClasses( false );
                    syncPcbView();

                    const bool hasErr      = reporter.HasMessageOfSeverity( RPT_SEVERITY_ERROR );
                    reply.report_text      = toUtf8( reporter.GetMessages() );
                    reply.ok               = updated && !hasErr;
                    reply.modified_count   = static_cast<int>( board->Footprints().size() );
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 0, reply.undo_stack_depth - undoBefore );
                    if( !reply.ok && reply.error.empty() )
                        reply.error = reply.report_text.empty() ? "同步原理图网表失败" : reply.report_text;
                }
            }
            else if( cmd.action == "set_board_outline" )
            {
                lixteen::agent::PcbOutlineSpec ospec;
                ospec.shape            = cmd.has_outline_shape ? cmd.outline_shape : "rect";
                ospec.x_mm             = cmd.outline_rect.x_mm;
                ospec.y_mm             = cmd.outline_rect.y_mm;
                ospec.width_mm         = cmd.outline_rect.width_mm;
                ospec.height_mm        = cmd.outline_rect.height_mm;
                ospec.corner_radius_mm = cmd.outline_corner_radius_mm;
                ospec.stroke_mm        = cmd.outline_rect.stroke_mm > 0.0 ? cmd.outline_rect.stroke_mm : 0.1;
                for( const auto& pt : cmd.outline_points )
                    ospec.points_mm.push_back( { pt.x_mm, pt.y_mm } );

                const lixteen::agent::PcbOutlineGeometryResult ogeom =
                    lixteen::agent::BuildPcbOutlinePrimitives( ospec );

                if( ogeom.segments.empty() && ogeom.arcs.empty() && cmd.mounting_holes.empty() )
                {
                    reply.error = "板框几何图元为空";
                }
                else
                {
                    BOARD_COMMIT commit( this );

                    if( cmd.replace_existing_outline && ( !ogeom.segments.empty() || !ogeom.arcs.empty() ) )
                    {
                        std::vector<BOARD_ITEM*> oldEdges;
                        for( BOARD_ITEM* item : board->Drawings() )
                        {
                            if( item && item->GetLayer() == Edge_Cuts )
                                oldEdges.push_back( item );
                        }
                        for( BOARD_ITEM* item : oldEdges )
                        {
                            commit.Remove( item );
                            ++reply.deleted_count;
                        }
                    }

                    if( cmd.replace_existing_outline && !cmd.mounting_holes.empty() )
                    {
                        std::vector<FOOTPRINT*> oldHoles;
                        for( FOOTPRINT* fp : board->Footprints() )
                        {
                            if( fp && ( fp->GetAttributes() & FP_BOARD_ONLY ) != 0 &&
                                std::string( fp->GetFPID().Format().c_str() ).find( "MountingHole" ) != std::string::npos )
                            {
                                oldHoles.push_back( fp );
                            }
                        }
                        for( FOOTPRINT* fp : oldHoles )
                        {
                            commit.Remove( fp );
                            ++reply.deleted_count;
                        }
                    }

                    const int sw = pcbIUScale.mmToIU( ospec.stroke_mm > 0.0 ? ospec.stroke_mm : 0.1 );
                    for( const auto& segSpec : ogeom.segments )
                    {
                        PCB_SHAPE* seg = new PCB_SHAPE( board, SHAPE_T::SEGMENT );
                        seg->SetLayer( Edge_Cuts );
                        seg->SetStroke( STROKE_PARAMS( sw, LINE_STYLE::SOLID ) );
                        seg->SetStart( VECTOR2I( pcbIUScale.mmToIU( segSpec.x1_mm ), pcbIUScale.mmToIU( segSpec.y1_mm ) ) );
                        seg->SetEnd( VECTOR2I( pcbIUScale.mmToIU( segSpec.x2_mm ), pcbIUScale.mmToIU( segSpec.y2_mm ) ) );
                        commit.Add( seg );
                        reply.created_uuids.push_back( toUtf8( seg->m_Uuid.AsString() ) );
                    }
                    for( const auto& arcSpec : ogeom.arcs )
                    {
                        PCB_SHAPE* arc = new PCB_SHAPE( board, SHAPE_T::ARC );
                        arc->SetLayer( Edge_Cuts );
                        arc->SetStroke( STROKE_PARAMS( sw, LINE_STYLE::SOLID ) );
                        arc->SetArcGeometry(
                            VECTOR2I( pcbIUScale.mmToIU( arcSpec.start_x_mm ), pcbIUScale.mmToIU( arcSpec.start_y_mm ) ),
                            VECTOR2I( pcbIUScale.mmToIU( arcSpec.mid_x_mm ), pcbIUScale.mmToIU( arcSpec.mid_y_mm ) ),
                            VECTOR2I( pcbIUScale.mmToIU( arcSpec.end_x_mm ), pcbIUScale.mmToIU( arcSpec.end_y_mm ) ) );
                        commit.Add( arc );
                        reply.created_uuids.push_back( toUtf8( arc->m_Uuid.AsString() ) );
                    }

                    if( !cmd.mounting_holes.empty() )
                    {
                        IO_RELEASER<PCB_IO> kio( PCB_IO_MGR::FindPlugin( PCB_IO_MGR::KICAD_SEXP ) );
                        wxFileName pcbFn = board->GetFileName();
                        wxString   projDir = pcbFn.GetPath().IsEmpty() ? Prj().GetProjectPath() : pcbFn.GetPath();
                        wxString   projBase = pcbFn.GetName().IsEmpty() ? wxString( wxS( "lixteen" ) ) : pcbFn.GetName();
                        std::string nick = toUtf8( projBase ) + "_agent";
                        wxFileName  prettyFn( projDir, wxString::FromUTF8( nick + ".pretty" ) );
                        std::string prettyDir = toUtf8( prettyFn.GetFullPath() );

                        int holeIdx = 1;
                        for( const auto& mh : cmd.mounting_holes )
                        {
                            lixteen::agent::SynthFootprintSpec fpSpec;
                            const double drill = mh.drill_mm > 0.2 ? mh.drill_mm : 2.7;
                            fpSpec.name            = "MountingHole_" + std::to_string( static_cast<int>( std::round( drill * 10.0 ) ) ) + "mm";
                            fpSpec.package_type    = "mounting_hole";
                            fpSpec.drill_mm        = drill;
                            fpSpec.pad_diameter_mm = mh.pad_diameter_mm > drill ? mh.pad_diameter_mm : ( mh.plated ? drill + 1.8 : drill );
                            fpSpec.plated          = mh.plated;
                            fpSpec.is_board_only   = true;

                            std::string modErr;
                            if( kio && lixteen::agent::WriteFootprintModFile( std::filesystem::path( prettyDir ), fpSpec, &modErr ) )
                            {
                                FOOTPRINT* hfp = kio->FootprintLoad( wxString::FromUTF8( prettyDir ),
                                                                     wxString::FromUTF8( fpSpec.name ),
                                                                     false );
                                if( hfp )
                                {
                                    const std::string refStr = mh.ref.empty() ? ( "H" + std::to_string( holeIdx ) ) : mh.ref;
                                    hfp->SetParent( board );
                                    hfp->SetFPID( LIB_ID( UTF8( nick ), UTF8( fpSpec.name ) ) );
                                    hfp->SetReference( wxString::FromUTF8( refStr ) );
                                    hfp->Reference().SetVisible( false );
                                    hfp->Value().SetVisible( false );
                                    hfp->SetAttributes( hfp->GetAttributes() | FP_BOARD_ONLY
                                                        | FP_EXCLUDE_FROM_BOM | FP_EXCLUDE_FROM_POS_FILES );
                                    hfp->SetPosition( VECTOR2I( pcbIUScale.mmToIU( mh.x_mm ),
                                                                pcbIUScale.mmToIU( mh.y_mm ) ) );
                                    hfp->BuildCourtyardCaches();
                                    commit.Add( hfp );
                                    reply.created_uuids.push_back( toUtf8( hfp->m_Uuid.AsString() ) );
                                }
                            }
                            ++holeIdx;
                        }
                    }

                    const wxString labelStr = wxString::FromUTF8(
                        cmd.commit_label.empty() ? "Lixteen AI 设置板框" : cmd.commit_label );
                    commit.Push( labelStr );
                    syncPcbView();

                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 1, reply.undo_stack_depth - undoBefore );
                }
            }
            else if( cmd.action == "configure_design_rules" )
            {
                const auto&            dr  = cmd.design_rules;
                BOARD_DESIGN_SETTINGS& bds = board->GetDesignSettings();

                const lixteen::pcb::JlcpcbStackupPreset* preset = nullptr;
                if( !dr.stackup_preset_id.empty() )
                {
                    preset = lixteen::pcb::FindJlcpcbPresetById( dr.stackup_preset_id );
                }

                const int requestedLay = std::clamp( ( ( std::max( 2, dr.copper_layers ) + 1 ) / 2 ) * 2, 2, 32 );
                const int lay          = preset ? std::clamp( preset->copper_layers, 2, 32 ) : requestedLay;

                lixteen::pcb::JlcpcbStackupPreset fallbackPresetCopy;
                if( !preset && lay >= 4 )
                {
                    auto cands = lixteen::pcb::FilterJlcpcbPresets( lay, dr.board_thickness_mm );
                    if( cands.empty() )
                        cands = lixteen::pcb::FilterJlcpcbPresets( lay );
                    if( !cands.empty() )
                    {
                        fallbackPresetCopy = cands.front();
                        preset             = &fallbackPresetCopy;
                    }
                }

                lixteen::pcb::StackupSnapshot activeStackup;
                if( preset )
                {
                    activeStackup = preset->stackup;
                    activeStackup.NormalizeDefaultIfEmpty( lay );
                }
                else
                {
                    activeStackup.copper_layer_count = lay;
                    activeStackup.NormalizeDefaultIfEmpty( lay );
                }

                board->SetCopperLayerCount( lay );
                bds.SetBoardThickness( pcbIUScale.mmToIU( std::clamp( dr.board_thickness_mm, 0.4, 6.0 ) ) );

                // Synchronize physical BOARD_STACKUP descriptor across full KiCad kernel 2..32 copper layers
                {
                    BOARD_STACKUP& stackup = bds.GetStackupDescriptor();
                    stackup.RemoveAll();
                    stackup.BuildDefaultStackupList( &bds );

                    for( BOARD_STACKUP_ITEM* item : stackup.GetList() )
                    {
                        if( !item )
                            continue;
                        if( item->GetType() == BS_ITEM_TYPE_SOLDERMASK )
                        {
                            const double smMm = ( item->GetBrdLayerId() == B_Mask )
                                                    ? activeStackup.bottom_soldermask_mm
                                                    : activeStackup.top_soldermask_mm;
                            item->SetThickness( pcbIUScale.mmToIU( smMm ), 0 );
                            item->SetEpsilonR( activeStackup.soldermask_er, 0 );
                        }
                        else if( item->GetType() == BS_ITEM_TYPE_COPPER )
                        {
                            const PCB_LAYER_ID lid   = item->GetBrdLayerId();
                            int                cuIdx = -1;
                            if( lid == F_Cu )
                                cuIdx = 0;
                            else if( lid == B_Cu )
                                cuIdx = lay - 1;
                            else if( IsCopperLayer( lid ) && lid >= In1_Cu && lid <= In30_Cu )
                                cuIdx = 1 + ( lid - In1_Cu ) / 2;

                            if( cuIdx >= 0 && cuIdx < static_cast<int>( activeStackup.copper_layers.size() ) )
                            {
                                const auto& srcCu = activeStackup.copper_layers[static_cast<size_t>( cuIdx )];
                                item->SetThickness( pcbIUScale.mmToIU( srcCu.thickness_mm ), 0 );
                                item->SetMaterial( wxT( "Copper" ), 0 );
                            }
                        }
                        else if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
                        {
                            const int dIdx = item->GetDielectricLayerId() - 1;
                            if( dIdx >= 0 && dIdx < static_cast<int>( activeStackup.dielectrics.size() ) )
                            {
                                while( item->GetSublayersCount() > 1 )
                                    item->RemoveDielectricPrms( item->GetSublayersCount() - 1 );

                                const auto& srcD = activeStackup.dielectrics[static_cast<size_t>( dIdx )];
                                item->SetTypeName( srcD.type_name == "core" ? KEY_CORE : KEY_PREPREG );
                                item->SetMaterial( wxString::FromUTF8( srcD.material ), 0 );
                                item->SetThickness( pcbIUScale.mmToIU( srcD.thickness_mm ), 0 );
                                item->SetEpsilonR( srcD.epsilon_r, 0 );
                                item->SetLossTangent( srcD.loss_tangent, 0 );
                                item->SetThicknessLocked( srcD.type_name != "core", 0 );
                            }
                        }
                    }
                    stackup.m_HasDielectricConstrains = true;
                    bds.m_HasStackup                  = true;
                    const int computedThick           = stackup.BuildBoardThicknessFromStackup();
                    if( computedThick > 0 )
                        bds.SetBoardThickness( computedThick );

                    if( preset && !Prj().IsNullProject() )
                    {
                        const std::filesystem::path cfgPath =
                            LixteenResolveProjectImpedanceJsonPath( Prj().GetProjectFullName() );
                        if( !cfgPath.empty() )
                        {
                            lixteen::pcb::ProjectImpedanceConfig cfg;
                            (void)lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, cfg );
                            cfg.active_stackup_preset_id = preset->id;
                            (void)lixteen::pcb::SaveProjectImpedanceConfig( cfgPath, cfg );
                        }
                    }
                }

                const bool hdiActive = dr.allow_microvias || dr.allow_blind_buried_vias ||
                                       ( !dr.hdi_mode.empty() && dr.hdi_mode != "none" && dr.hdi_mode != "standard" ) ||
                                       ( preset && !preset->hdi_tier.empty() && preset->hdi_tier != "standard" );
                const double minTrackFloor = hdiActive ? 0.065 : 0.10;
                const double minClrFloor   = hdiActive ? 0.065 : 0.10;
                const double minViaFloor   = hdiActive ? 0.25  : 0.30;
                const double minDrillFloor = hdiActive ? 0.12  : 0.15;

                double effMinViaDia   = std::min( dr.min_via_diameter_mm, dr.via_diameter_mm );
                double effMinViaDrill = std::min( dr.min_via_drill_mm, dr.via_drill_mm );
                double effMinMicroDia   = dr.min_microvia_diameter_mm;
                double effMinMicroDrill = dr.min_microvia_drill_mm;
                if( hdiActive )
                {
                    const std::string effHdi = ( !dr.hdi_mode.empty() && dr.hdi_mode != "none" )
                                                   ? dr.hdi_mode
                                                   : ( preset ? preset->hdi_tier : std::string( "1_n_1" ) );
                    const auto spans = ( preset && !preset->via_spans.empty() )
                                           ? preset->via_spans
                                           : lixteen::pcb::BuildDefaultHdiViaSpans( lay, effHdi );
                    for( const auto& sp : spans )
                    {
                        if( sp.via_type == "microvia" )
                        {
                            effMinMicroDia   = std::min( effMinMicroDia, sp.diameter_mm );
                            effMinMicroDrill = std::min( effMinMicroDrill, sp.drill_mm );
                        }
                        else if( sp.via_type == "blind" || sp.via_type == "buried" )
                        {
                            effMinViaDia   = std::min( effMinViaDia, sp.diameter_mm );
                            effMinViaDrill = std::min( effMinViaDrill, sp.drill_mm );
                        }
                    }
                }

                bds.m_TrackMinWidth       = pcbIUScale.mmToIU( std::clamp( std::min( dr.min_track_width_mm, dr.track_width_mm ), minTrackFloor, 2.0 ) );
                bds.m_MinClearance        = pcbIUScale.mmToIU( std::clamp( std::min( hdiActive ? 0.10 : 0.125, dr.clearance_mm ), minClrFloor, 1.0 ) );
                bds.m_ViasMinSize         = pcbIUScale.mmToIU( std::clamp( effMinViaDia, minViaFloor, 2.0 ) );
                bds.m_MinThroughDrill     = pcbIUScale.mmToIU( std::clamp( effMinViaDrill, minDrillFloor, 1.5 ) );
                bds.m_MicroViasMinSize    = pcbIUScale.mmToIU( std::clamp( effMinMicroDia, 0.15, 0.60 ) );
                bds.m_MicroViasMinDrill   = pcbIUScale.mmToIU( std::clamp( effMinMicroDrill, 0.075, 0.30 ) );
                bds.m_ViasMinAnnularWidth = pcbIUScale.mmToIU( hdiActive ? 0.05 : 0.10 );
                bds.m_CopperEdgeClearance = pcbIUScale.mmToIU( std::clamp( dr.copper_edge_clearance_mm, 0.2, 5.0 ) );
                bds.m_HoleClearance       = pcbIUScale.mmToIU( std::clamp( dr.hole_clearance_mm, 0.10, 3.0 ) );
                bds.m_HoleToHoleMin       = pcbIUScale.mmToIU( std::clamp( dr.hole_to_hole_mm, 0.10, 3.0 ) );

                if( bds.m_NetSettings )
                {
                    if( auto defNc = bds.m_NetSettings->GetDefaultNetclass() )
                    {
                        defNc->SetTrackWidth( pcbIUScale.mmToIU( std::max( 0.12, dr.track_width_mm ) ) );
                        defNc->SetClearance( pcbIUScale.mmToIU( std::max( 0.12, dr.clearance_mm ) ) );
                        defNc->SetViaDiameter( pcbIUScale.mmToIU( std::max( 0.40, dr.via_diameter_mm ) ) );
                        defNc->SetViaDrill( pcbIUScale.mmToIU( std::max( 0.20, dr.via_drill_mm ) ) );
                        defNc->SetuViaDiameter( bds.m_MicroViasMinSize );
                        defNc->SetuViaDrill( bds.m_MicroViasMinDrill );
                    }
                    for( const auto& ncSpec : dr.net_classes )
                    {
                        if( ncSpec.name.empty() ) continue;
                        wxString                   ncName = wxString::FromUTF8( ncSpec.name );
                        std::shared_ptr<NETCLASS>  nc     = std::make_shared<NETCLASS>( ncName, true );
                        nc->SetTrackWidth( pcbIUScale.mmToIU( std::max( 0.12, ncSpec.track_width_mm ) ) );
                        nc->SetClearance( pcbIUScale.mmToIU( std::max( 0.12, ncSpec.clearance_mm ) ) );
                        nc->SetViaDiameter( pcbIUScale.mmToIU( std::max( 0.40, ncSpec.via_diameter_mm ) ) );
                        nc->SetViaDrill( pcbIUScale.mmToIU( std::max( 0.20, ncSpec.via_drill_mm ) ) );
                        nc->SetuViaDiameter( bds.m_MicroViasMinSize );
                        nc->SetuViaDrill( bds.m_MicroViasMinDrill );
                        if( ncSpec.diff_pair_width_mm > 0.05 )
                            nc->SetDiffPairWidth( pcbIUScale.mmToIU( std::max( 0.10, ncSpec.diff_pair_width_mm ) ) );
                        if( ncSpec.diff_pair_gap_mm > 0.05 )
                            nc->SetDiffPairGap( pcbIUScale.mmToIU( std::max( 0.10, ncSpec.diff_pair_gap_mm ) ) );
                        bds.m_NetSettings->SetNetclass( ncName, nc );
                        for( const auto& nn : ncSpec.nets )
                        {
                            if( !nn.empty() )
                            {
                                bds.m_NetSettings->SetNetclassLabelAssignment( wxString::FromUTF8( nn ), { ncName } );
                                if( NETINFO_ITEM* resolved = findBoardNet( nn ) )
                                {
                                    bds.m_NetSettings->SetNetclassLabelAssignment( resolved->GetNetname(), { ncName } );
                                }
                            }
                        }
                    }
                    bds.m_NetSettings->ClearAllCaches();
                }

                board->SynchronizeNetsAndNetClasses( true );
                if( preset )
                    (void)LixteenApplyProjectAutoImpedanceRules( board, Prj(), true, nullptr );
                reinitDrcEngine();
                syncPcbView();
                OnModify();
                reply.ok               = true;
                reply.modified_count   = static_cast<int>( dr.net_classes.size() ) + 1;
                reply.undo_stack_depth = GetUndoCommandCount();
            }
            else if( cmd.action == "place_footprints" )
            {
                std::map<std::string, FOOTPRINT*> fpMap;
                for( FOOTPRINT* fp : board->Footprints() )
                {
                    if( fp )
                        fpMap[toUtf8( fp->GetReference() )] = fp;
                }

                BOARD_COMMIT commit( this );
                for( const auto& pl : cmd.placements )
                {
                    auto it = fpMap.find( pl.ref );
                    if( it == fpMap.end() || !it->second ) continue;
                    FOOTPRINT* fp = it->second;
                    commit.Modify( fp );

                    if( !pl.layer.empty() )
                    {
                        const bool wantBack = ( pl.layer == "B.Cu" );
                        const bool isBack   = ( fp->GetLayer() == B_Cu );
                        if( wantBack != isBack )
                            fp->Flip( fp->GetPosition(), FLIP_DIRECTION::LEFT_RIGHT );
                    }
                    if( pl.has_angle )
                        fp->SetOrientationDegrees( pl.angle_deg );
                    if( pl.has_pos )
                        fp->SetPosition( VECTOR2I( pcbIUScale.mmToIU( pl.x_mm ),
                                                   pcbIUScale.mmToIU( pl.y_mm ) ) );
                    fp->SetAttributes( fp->GetAttributes() & ~FP_JUST_ADDED );
                    fp->BuildCourtyardCaches();
                    ++reply.modified_count;
                }

                if( cmd.adjust_silkscreen )
                {
                    // Collect board bounds & pad keepouts to place silkscreen references DRC-cleanly
                    double bMinX = -1e9, bMinY = -1e9, bMaxX = 1e9, bMaxY = 1e9;
                    {
                        BOX2I ebb;
                        bool  hasEdge = false;
                        for( BOARD_ITEM* item : board->Drawings() )
                        {
                            if( item && item->GetLayer() == Edge_Cuts )
                            {
                                if( !hasEdge ) { ebb = item->GetBoundingBox(); hasEdge = true; }
                                else ebb.Merge( item->GetBoundingBox() );
                            }
                        }
                        if( hasEdge )
                        {
                            bMinX = pcbIUScale.IUTomm( ebb.GetLeft() ) + 0.85;
                            bMinY = pcbIUScale.IUTomm( ebb.GetTop() ) + 0.85;
                            bMaxX = pcbIUScale.IUTomm( ebb.GetRight() ) - 0.85;
                            bMaxY = pcbIUScale.IUTomm( ebb.GetBottom() ) - 0.85;
                        }
                    }

                    std::vector<BOX2I> padObstacles;
                    for( FOOTPRINT* fp : board->Footprints() )
                    {
                        if( !fp ) continue;
                        for( PAD* pad : fp->Pads() )
                        {
                            if( !pad ) continue;
                            BOX2I pbb = pad->GetBoundingBox();
                            pbb.Inflate( pcbIUScale.mmToIU( 0.35 ) );
                            padObstacles.push_back( pbb );
                        }
                    }

                    std::vector<BOX2I> placedSilkBoxes;
                    for( FOOTPRINT* fp : board->Footprints() )
                    {
                        if( !fp ) continue;
                        // Hide bulky Value text across ALL layers (F.Fab/B.Fab/F.SilkS/B.SilkS) to keep PCB crisp
                        if( fp->Value().IsVisible() )
                        {
                            commit.Modify( fp );
                            fp->Value().SetVisible( false );
                        }
                        if( ( fp->GetAttributes() & FP_BOARD_ONLY ) != 0 )
                        {
                            commit.Modify( fp );
                            fp->Reference().SetVisible( false );
                            continue;
                        }

                        PCB_FIELD& refField = fp->Reference();
                        commit.Modify( fp );
                        refField.SetFont( nullptr );
                        refField.SetTextAngle( ANGLE_0 );
                        refField.SetTextSize( VECTOR2I( pcbIUScale.mmToIU( 0.8 ), pcbIUScale.mmToIU( 0.8 ) ) );
                        refField.SetTextThickness( pcbIUScale.mmToIU( 0.15 ) );
                        refField.SetVisible( true );

                        const double fx = pcbIUScale.IUTomm( fp->GetPosition().x );
                        const double fy = pcbIUScale.IUTomm( fp->GetPosition().y );
                        double cMinY = fy - 1.8, cMaxY = fy + 1.8, cMinX = fx - 2.0, cMaxX = fx + 2.0;
                        const SHAPE_POLY_SET& cy = fp->GetCourtyard( fp->GetLayer() );
                        if( cy.OutlineCount() > 0 )
                        {
                            BOX2I cyb = cy.BBox();
                            cMinX = pcbIUScale.IUTomm( cyb.GetLeft() );
                            cMinY = pcbIUScale.IUTomm( cyb.GetTop() );
                            cMaxX = pcbIUScale.IUTomm( cyb.GetRight() );
                            cMaxY = pcbIUScale.IUTomm( cyb.GetBottom() );
                        }

                        const double cands[10][2] = {
                            { fx, cMinY - 0.85 },
                            { fx, cMaxY + 0.85 },
                            { cMinX - 1.45, fy },
                            { cMaxX + 1.45, fy },
                            { fx, cMinY - 1.65 },
                            { fx, cMaxY + 1.65 },
                            { cMinX - 1.25, cMinY - 0.85 },
                            { cMaxX + 1.25, cMinY - 0.85 },
                            { cMinX - 1.25, cMaxY + 0.85 },
                            { cMaxX + 1.25, cMaxY + 0.85 },
                        };

                        bool foundSpot = false;
                        for( int ci = 0; ci < 10; ++ci )
                        {
                            refField.SetPosition( VECTOR2I( pcbIUScale.mmToIU( cands[ci][0] ),
                                                            pcbIUScale.mmToIU( cands[ci][1] ) ) );
                            BOX2I tbb = refField.GetBoundingBox();
                            tbb.Inflate( pcbIUScale.mmToIU( 0.15 ) );
                            const double tL = pcbIUScale.IUTomm( tbb.GetLeft() );
                            const double tT = pcbIUScale.IUTomm( tbb.GetTop() );
                            const double tR = pcbIUScale.IUTomm( tbb.GetRight() );
                            const double tB = pcbIUScale.IUTomm( tbb.GetBottom() );
                            if( tL < bMinX || tR > bMaxX || tT < bMinY || tB > bMaxY )
                                continue;

                            bool hit = false;
                            for( const BOX2I& pb : padObstacles )
                            {
                                if( tbb.Intersects( pb ) ) { hit = true; break; }
                            }
                            if( !hit )
                            {
                                for( const BOX2I& sb : placedSilkBoxes )
                                {
                                    if( tbb.Intersects( sb ) ) { hit = true; break; }
                                }
                            }
                            if( !hit )
                            {
                                placedSilkBoxes.push_back( tbb );
                                foundSpot = true;
                                break;
                            }
                        }
                        if( !foundSpot )
                        {
                            refField.SetVisible( false );
                        }
                    }
                }

                const wxString labelStr = wxString::FromUTF8(
                    cmd.commit_label.empty() ? "Lixteen AI PCB 布局" : cmd.commit_label );
                if( !commit.Empty() )
                    commit.Push( labelStr );
                syncPcbView();

                reply.ok               = true;
                reply.undo_stack_depth = GetUndoCommandCount();
                reply.committed_steps  = std::max( 0, reply.undo_stack_depth - undoBefore );
            }
            else if( cmd.action == "undo" )
            {
                int undone = 0;

                for( int step = 0; step < cmd.undo_steps && GetUndoCommandCount() > 0; ++step )
                {
                    wxCommandEvent dummy;
                    RestoreCopyFromUndoList( dummy );
                    ++undone;
                }

                if( undone > 0 )
                    syncPcbView();

                reply.ok               = ( undone > 0 );
                reply.undone_steps     = undone;
                reply.undo_stack_depth = GetUndoCommandCount();

                if( !reply.ok )
                    reply.error = "PCB 撤销栈为空";
            }
            else if( cmd.action == "ripup_tracks" )
            {
                BOARD_COMMIT commit( this );

                std::vector<BOARD_ITEM*> toDel;
                for( PCB_TRACK* tr : board->Tracks() )
                {
                    if( !tr ) continue;
                    if( tr->Type() == PCB_VIA_T && !cmd.include_vias ) continue;
                    const std::string tnet = toUtf8( tr->GetNetname() );
                    if( cmd.ripup_all || netMatchesList( tnet, cmd.ripup_nets ) )
                        toDel.push_back( tr );
                }
                if( cmd.include_zones )
                {
                    for( ZONE* zn : board->Zones() )
                    {
                        if( !zn ) continue;
                        const std::string znet = toUtf8( zn->GetNetname() );
                        if( cmd.ripup_all || netMatchesList( znet, cmd.ripup_nets ) )
                            toDel.push_back( zn );
                    }
                }
                for( BOARD_ITEM* item : toDel )
                {
                    commit.Remove( item );
                    ++reply.deleted_count;
                }

                if( !commit.Empty() )
                {
                    const wxString labelStr = wxString::FromUTF8(
                        cmd.commit_label.empty() ? "Lixteen AI 拆线" : cmd.commit_label );
                    commit.Push( labelStr );
                    syncPcbView();
                }

                reply.ok               = true;
                reply.undo_stack_depth = GetUndoCommandCount();
                reply.committed_steps  = std::max( 0, reply.undo_stack_depth - undoBefore );
            }
            else if( cmd.action == "add_items" )
            {
                if( cmd.tracks.empty() && cmd.vias.empty() && !cmd.has_outline_rect && cmd.ripup_nets.empty() )
                {
                    reply.error = "tracks、vias 与 outline_rect 不能同时为空";
                }
                else
                {
                    BOARD_COMMIT commit( this );

                    if( !cmd.ripup_nets.empty() )
                    {
                        std::vector<BOARD_ITEM*> oldItems;
                        for( PCB_TRACK* tr : board->Tracks() )
                        {
                            if( tr && netMatchesList( toUtf8( tr->GetNetname() ), cmd.ripup_nets ) )
                                oldItems.push_back( tr );
                        }
                        for( BOARD_ITEM* it : oldItems )
                        {
                            commit.Remove( it );
                            ++reply.deleted_count;
                        }
                    }

                    for( const auto& t : cmd.tracks )
                    {
                        PCB_TRACK* track = new PCB_TRACK( board );
                        PCB_LAYER_ID trLayer = board->GetLayerID( wxString::FromUTF8( t.layer ) );
                        if( !IsCopperLayer( trLayer ) || !board->IsLayerEnabled( trLayer ) )
                            trLayer = ( t.layer == "B.Cu" ) ? B_Cu : F_Cu;
                        track->SetLayer( trLayer );
                        track->SetWidth( pcbIUScale.mmToIU( t.width_mm > 0.0 ? t.width_mm : 0.25 ) );
                        track->SetStart( VECTOR2I( pcbIUScale.mmToIU( t.x1_mm ),
                                                   pcbIUScale.mmToIU( t.y1_mm ) ) );
                        track->SetEnd( VECTOR2I( pcbIUScale.mmToIU( t.x2_mm ),
                                                 pcbIUScale.mmToIU( t.y2_mm ) ) );

                        if( !t.net_name.empty() )
                        {
                            if( NETINFO_ITEM* net = findBoardNet( t.net_name ) )
                                track->SetNet( net );
                        }

                        commit.Add( track );
                        reply.created_uuids.push_back( toUtf8( track->m_Uuid.AsString() ) );
                    }

                    auto parseCopperLayer = [&]( const std::string& lname, PCB_LAYER_ID fallback ) -> PCB_LAYER_ID
                    {
                        if( lname.empty() )
                            return fallback;
                        if( lname == "F.Cu" || lname == "Top" )
                            return F_Cu;
                        if( lname == "B.Cu" || lname == "Bottom" )
                            return B_Cu;
                        if( lname.size() > 5 && lname.rfind( "In", 0 ) == 0 && lname.substr( lname.size() - 3 ) == ".Cu" )
                        {
                            try
                            {
                                const int idx = std::stoi( lname.substr( 2, lname.size() - 5 ) );
                                if( idx >= 1 && idx <= 30 )
                                    return static_cast<PCB_LAYER_ID>( In1_Cu + 2 * ( idx - 1 ) );
                            }
                            catch( ... )
                            {
                            }
                        }
                        const PCB_LAYER_ID byBoard = board->GetLayerID( wxString::FromUTF8( lname ) );
                        return IsCopperLayer( byBoard ) ? byBoard : fallback;
                    };

                    for( const auto& v : cmd.vias )
                    {
                        PCB_VIA* via = new PCB_VIA( board );
                        PCB_LAYER_ID topLid = parseCopperLayer( v.top_layer, F_Cu );
                        PCB_LAYER_ID botLid = parseCopperLayer( v.bot_layer, B_Cu );
                        if( topLid == botLid )
                        {
                            topLid = F_Cu;
                            botLid = B_Cu;
                        }
                        if( !IsCopperLayerLowerThan( botLid, topLid ) )
                            std::swap( topLid, botLid );

                        VIATYPE vt = VIATYPE::THROUGH;
                        if( v.via_type == "microvia" || v.via_type == "micro" )
                        {
                            vt = VIATYPE::MICROVIA;
                        }
                        else if( v.via_type == "blind" )
                        {
                            vt = VIATYPE::BLIND;
                        }
                        else if( v.via_type == "buried" )
                        {
                            vt = VIATYPE::BURIED;
                        }
                        else if( v.via_type != "through" && ( topLid != F_Cu || botLid != B_Cu ) )
                        {
                            vt = ( topLid == F_Cu || botLid == B_Cu ) ? VIATYPE::BLIND : VIATYPE::BURIED;
                        }
                        else if( v.via_type == "through" && ( topLid != F_Cu || botLid != B_Cu ) )
                        {
                            // Infer blind/buried if explicit inner layer span was provided
                            vt = ( topLid == F_Cu || botLid == B_Cu ) ? VIATYPE::BLIND : VIATYPE::BURIED;
                        }

                        via->SetViaType( vt );
                        if( vt != VIATYPE::THROUGH )
                            via->SetLayerPair( topLid, botLid );
                        else
                            via->SetLayerPair( F_Cu, B_Cu );

                        via->SetPosition( VECTOR2I( pcbIUScale.mmToIU( v.x_mm ),
                                                    pcbIUScale.mmToIU( v.y_mm ) ) );
                        const double minDia   = ( vt == VIATYPE::MICROVIA ) ? 0.15 : 0.25;
                        const double minDrill = ( vt == VIATYPE::MICROVIA ) ? 0.075 : 0.12;
                        const double defDia   = ( vt == VIATYPE::MICROVIA ) ? 0.20 : 0.55;
                        const double defDrill = ( vt == VIATYPE::MICROVIA ) ? 0.10 : 0.25;
                        via->SetWidth( pcbIUScale.mmToIU( v.diameter_mm >= minDia ? v.diameter_mm : defDia ) );
                        via->SetDrill( pcbIUScale.mmToIU( v.drill_mm >= minDrill ? v.drill_mm : defDrill ) );

                        if( vt == VIATYPE::THROUGH && !v.backdrill_mode.empty() && v.backdrill_mode != "none" )
                        {
                            if( v.backdrill_mode == "top" )
                            {
                                via->SetBackdrillMode( BACKDRILL_MODE::BACKDRILL_TOP );
                                if( !v.top_backdrill_layer.empty() )
                                    via->SetTopBackdrillLayer( parseCopperLayer( v.top_backdrill_layer, In1_Cu ) );
                            }
                            else if( v.backdrill_mode == "bottom" )
                            {
                                via->SetBackdrillMode( BACKDRILL_MODE::BACKDRILL_BOTTOM );
                                if( !v.bot_backdrill_layer.empty() )
                                    via->SetBottomBackdrillLayer( parseCopperLayer( v.bot_backdrill_layer, In1_Cu ) );
                            }
                            else if( v.backdrill_mode == "both" )
                            {
                                via->SetBackdrillMode( BACKDRILL_MODE::BACKDRILL_BOTH );
                                if( !v.top_backdrill_layer.empty() )
                                    via->SetTopBackdrillLayer( parseCopperLayer( v.top_backdrill_layer, In1_Cu ) );
                                if( !v.bot_backdrill_layer.empty() )
                                    via->SetBottomBackdrillLayer( parseCopperLayer( v.bot_backdrill_layer, In1_Cu ) );
                            }
                        }

                        if( !v.net_name.empty() )
                        {
                            if( NETINFO_ITEM* net = findBoardNet( v.net_name ) )
                                via->SetNet( net );
                        }
                        commit.Add( via );
                        reply.created_uuids.push_back( toUtf8( via->m_Uuid.AsString() ) );
                    }

                    if( cmd.has_outline_rect && cmd.outline_rect.width_mm > 0.0
                        && cmd.outline_rect.height_mm > 0.0 )
                    {
                        const double x0 = cmd.outline_rect.x_mm;
                        const double y0 = cmd.outline_rect.y_mm;
                        const double x1 = x0 + cmd.outline_rect.width_mm;
                        const double y1 = y0 + cmd.outline_rect.height_mm;
                        const int    sw = pcbIUScale.mmToIU(
                                cmd.outline_rect.stroke_mm > 0.0 ? cmd.outline_rect.stroke_mm : 0.1 );

                        const VECTOR2I c[4] = {
                            VECTOR2I( pcbIUScale.mmToIU( x0 ), pcbIUScale.mmToIU( y0 ) ),
                            VECTOR2I( pcbIUScale.mmToIU( x1 ), pcbIUScale.mmToIU( y0 ) ),
                            VECTOR2I( pcbIUScale.mmToIU( x1 ), pcbIUScale.mmToIU( y1 ) ),
                            VECTOR2I( pcbIUScale.mmToIU( x0 ), pcbIUScale.mmToIU( y1 ) ),
                        };

                        for( int i = 0; i < 4; ++i )
                        {
                            PCB_SHAPE* seg = new PCB_SHAPE( board, SHAPE_T::SEGMENT );
                            seg->SetLayer( Edge_Cuts );
                            seg->SetStroke( STROKE_PARAMS( sw, LINE_STYLE::SOLID ) );
                            seg->SetStart( c[i] );
                            seg->SetEnd( c[( i + 1 ) % 4] );
                            commit.Add( seg );
                            reply.created_uuids.push_back( toUtf8( seg->m_Uuid.AsString() ) );
                        }
                    }

                    const wxString labelStr = wxString::FromUTF8(
                            cmd.commit_label.empty() ? "Lixteen AI Agent" : cmd.commit_label );
                    commit.Push( labelStr );
                    syncPcbView();

                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 1, reply.undo_stack_depth - undoBefore );
                }
            }
            else if( cmd.action == "manage_copper_zones" )
            {
                const std::string& zop = cmd.zone.op;
                BOARD_COMMIT       commit( this );

                if( zop == "delete_zones" )
                {
                    std::vector<ZONE*> toDel;
                    for( ZONE* zn : board->Zones() )
                    {
                        if( zn && ( cmd.zone.net_name.empty() ||
                                    stripLeadingSlash( toUtf8( zn->GetNetname() ) ) == stripLeadingSlash( cmd.zone.net_name ) ) )
                            toDel.push_back( zn );
                    }
                    for( ZONE* zn : toDel )
                    {
                        commit.Remove( zn );
                        ++reply.deleted_count;
                    }
                    if( !commit.Empty() )
                    {
                        commit.Push( wxS( "Lixteen AI 删除铜箔区域" ) );
                        syncPcbView();
                    }
                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 0, reply.undo_stack_depth - undoBefore );
                }
                else if( zop == "clear_fill" )
                {
                    for( ZONE* zn : board->Zones() )
                    {
                        if( zn )
                        {
                            commit.Modify( zn );
                            zn->UnFill();
                            ++reply.modified_count;
                        }
                    }
                    if( !commit.Empty() )
                    {
                        commit.Push( wxS( "Lixteen AI 清空铺铜填充" ) );
                        syncPcbView();
                    }
                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 0, reply.undo_stack_depth - undoBefore );
                }
                else if( zop == "refill_all" )
                {
                    std::vector<ZONE*> allZones( board->Zones().begin(), board->Zones().end() );
                    if( !allZones.empty() )
                    {
                        reinitDrcEngine();
                        LIXTEEN_PCB_SILENT_PROGRESS_REPORTER reporter;
                        ZONE_FILLER                          filler( board, &commit );
                        filler.SetProgressReporter( &reporter );
                        filler.Fill( allZones, false, nullptr );
                        reply.modified_count = static_cast<int>( allZones.size() );
                        commit.Push( wxS( "Lixteen AI 重灌铜箔" ) );
                        syncPcbView();
                    }
                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 0, reply.undo_stack_depth - undoBefore );
                }
                else
                {
                    // add_and_fill
                    SHAPE_POLY_SET polySet;
                    bool           polyOk = false;

                    if( !cmd.zone.use_board_outline && cmd.zone.points.size() >= 3 )
                    {
                        polySet.NewOutline();
                        for( const auto& pt : cmd.zone.points )
                            polySet.Append( pcbIUScale.mmToIU( pt.x_mm ), pcbIUScale.mmToIU( pt.y_mm ) );
                        polyOk = true;
                    }
                    else
                    {
                        if( board->GetBoardPolygonOutlines( polySet, false, nullptr, false, false ) &&
                            polySet.OutlineCount() > 0 )
                        {
                            const int insetIU = pcbIUScale.mmToIU( std::max( 0.25, cmd.zone.edge_inset_mm ) );
                            polySet.Deflate( insetIU, CORNER_STRATEGY::ALLOW_ACUTE_CORNERS,
                                             pcbIUScale.mmToIU( 0.02 ) );
                            polyOk = ( polySet.OutlineCount() > 0 && polySet.COutline( 0 ).PointCount() >= 3 );
                        }
                    }

                    if( !polyOk )
                    {
                        reply.error = "无法从当前板框生成有效内缩铺铜轮廓（请先绘制闭合 Edge.Cuts 板框）";
                    }
                    else
                    {
                        NETINFO_ITEM* net = cmd.zone.net_name.empty()
                                                ? nullptr
                                                : findBoardNet( cmd.zone.net_name );
                        std::vector<PCB_LAYER_ID> targetLayers;
                        std::set<PCB_LAYER_ID>    seenLayers;
                        for( const auto& lname : cmd.zone.layers )
                        {
                            PCB_LAYER_ID lid = board->GetLayerID( wxString::FromUTF8( lname ) );
                            if( !IsCopperLayer( lid ) )
                                lid = ( lname == "F.Cu" ) ? F_Cu : B_Cu;
                            if( !board->IsLayerEnabled( lid ) )
                                continue;
                            if( seenLayers.insert( lid ).second )
                                targetLayers.push_back( lid );
                        }
                        if( targetLayers.empty() )
                            targetLayers.push_back( B_Cu );

                        // Remove any duplicate pre-existing zone on same (net, layer)
                        for( PCB_LAYER_ID lid : targetLayers )
                        {
                            std::vector<ZONE*> dupes;
                            for( ZONE* ez : board->Zones() )
                            {
                                if( ez && ez->GetLayerSet().test( lid ) &&
                                    stripLeadingSlash( toUtf8( ez->GetNetname() ) ) == stripLeadingSlash( cmd.zone.net_name ) )
                                {
                                    dupes.push_back( ez );
                                }
                            }
                            for( ZONE* dz : dupes )
                            {
                                commit.Remove( dz );
                                ++reply.deleted_count;
                            }
                        }

                        std::vector<ZONE*> createdZones;
                        for( PCB_LAYER_ID lid : targetLayers )
                        {
                            ZONE* z = new ZONE( board );
                            z->SetLayer( lid );
                            z->SetLayerSet( LSET( { lid } ) );
                            if( net )
                                z->SetNet( net );
                            z->SetFillMode( ZONE_FILL_MODE::POLYGONS );
                            const int holeFloorIU = board->GetDesignSettings().m_HoleClearance + pcbIUScale.mmToIU( 0.02 );
                            const int effClrIU = std::max( pcbIUScale.mmToIU( std::max( 0.12, cmd.zone.clearance_mm ) ),
                                                           holeFloorIU );
                            z->SetLocalClearance( effClrIU );
                            z->SetMinThickness( pcbIUScale.mmToIU( std::max( 0.12, cmd.zone.min_thickness_mm ) ) );
                            ZONE_CONNECTION padConn = ZONE_CONNECTION::THERMAL;
                            if( cmd.zone.pad_connection == "solid" )
                                padConn = ZONE_CONNECTION::FULL;
                            else if( cmd.zone.pad_connection == "tht_thermal" )
                                padConn = ZONE_CONNECTION::THT_THERMAL;
                            z->SetPadConnection( padConn );
                            z->SetThermalReliefGap( pcbIUScale.mmToIU( std::max( 0.15, cmd.zone.thermal_gap_mm ) ) );
                            z->SetThermalReliefSpokeWidth( pcbIUScale.mmToIU( std::max( 0.20, cmd.zone.thermal_bridge_mm ) ) );
                            z->SetIslandRemovalMode( cmd.zone.remove_islands == "never"
                                                         ? ISLAND_REMOVAL_MODE::NEVER
                                                         : ISLAND_REMOVAL_MODE::ALWAYS );
                            z->SetAssignedPriority( static_cast<unsigned>( std::max( 0, cmd.zone.priority ) ) );

                            const SHAPE_LINE_CHAIN& chain = polySet.COutline( 0 );
                            z->Outline()->NewOutline();
                            for( int vi = 0; vi < chain.PointCount(); ++vi )
                                z->Outline()->Append( chain.CPoint( vi ) );

                            commit.Add( z );
                            createdZones.push_back( z );
                            reply.created_uuids.push_back( toUtf8( z->m_Uuid.AsString() ) );
                        }

                        const wxString labelStr = wxString::FromUTF8(
                            cmd.commit_label.empty() ? "Lixteen AI 自动铺铜" : cmd.commit_label );
                        commit.Push( labelStr );

                        // Fill synchronously via ZONE_FILLER in a clean commit after zone items reside on board
                        std::vector<ZONE*> nowZones( board->Zones().begin(), board->Zones().end() );
                        if( !nowZones.empty() )
                        {
                            reinitDrcEngine();
                            BOARD_COMMIT                         fillCommit( this );
                            LIXTEEN_PCB_SILENT_PROGRESS_REPORTER reporter;
                            ZONE_FILLER                          filler( board, &fillCommit );
                            filler.SetProgressReporter( &reporter );
                            filler.Fill( nowZones, false, nullptr );
                            fillCommit.Push( labelStr + wxS( "（填充）" ) );
                        }
                        syncPcbView();

                        reply.ok               = true;
                        reply.modified_count   = static_cast<int>( createdZones.size() );
                        reply.undo_stack_depth = GetUndoCommandCount();
                        reply.committed_steps  = std::max( 1, reply.undo_stack_depth - undoBefore );
                    }
                }
            }
            else if( cmd.action == "export_preview_png" )
            {
                const int imgW = std::clamp( cmd.image_width_px, 400, 3200 );
                const int imgH = std::clamp( cmd.image_height_px, 300, 2400 );

                wxString outPath = wxString::FromUTF8( cmd.output_path );
                if( outPath.IsEmpty() )
                {
                    wxFileName pcbFn = board->GetFileName();
                    wxFileName pngFn( pcbFn.GetPath(), pcbFn.GetName() + "_pcb_preview.png" );
                    outPath = pngFn.GetFullPath();
                }
                wxFileName outFn( outPath );
                if( !outFn.GetPath().IsEmpty() )
                    wxFileName::Mkdir( outFn.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL );

                BOX2I bb = board->ComputeBoundingBox( true );
                double minX = 0.0, minY = 0.0, maxX = 80.0, maxY = 60.0;
                if( bb.GetWidth() > 0 && bb.GetHeight() > 0 )
                {
                    minX = pcbIUScale.IUTomm( bb.GetLeft() ) - 4.0;
                    minY = pcbIUScale.IUTomm( bb.GetTop() ) - 4.0;
                    maxX = pcbIUScale.IUTomm( bb.GetRight() ) + 4.0;
                    maxY = pcbIUScale.IUTomm( bb.GetBottom() ) + 4.0;
                }
                const double spanX = std::max( 10.0, maxX - minX );
                const double spanY = std::max( 10.0, maxY - minY );
                const double scale = std::min( ( imgW - 48.0 ) / spanX, ( imgH - 48.0 ) / spanY );
                const double offX  = 0.5 * ( imgW - spanX * scale );
                const double offY  = 0.5 * ( imgH - spanY * scale );
                auto toPx = [&]( double wx_mm, double wy_mm ) -> wxPoint2DDouble
                {
                    return wxPoint2DDouble( offX + ( wx_mm - minX ) * scale,
                                            offY + ( wy_mm - minY ) * scale );
                };

                wxBitmap bmp( imgW, imgH, 32 );
                {
                    wxMemoryDC mdc( bmp );
                    mdc.SetBackground( wxBrush( wxColour( 18, 24, 31 ) ) );
                    mdc.Clear();

                    std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( mdc ) );
                    if( gc )
                    {
                        // 1. Filled zones (B.Cu -> inner copper layers -> F.Cu)
                        std::vector<PCB_LAYER_ID> renderCuOrder;
                        renderCuOrder.push_back( B_Cu );
                        {
                            const LSET cuEnabled = board->GetEnabledLayers() & LSET::AllCuMask();
                            std::vector<PCB_LAYER_ID> innerStack;
                            for( PCB_LAYER_ID lid : cuEnabled.CuStack() )
                            {
                                if( lid != F_Cu && lid != B_Cu )
                                    innerStack.push_back( lid );
                            }
                            for( auto it = innerStack.rbegin(); it != innerStack.rend(); ++it )
                                renderCuOrder.push_back( *it );
                        }
                        renderCuOrder.push_back( F_Cu );

                        auto zoneColorForLayer = []( PCB_LAYER_ID lid ) -> wxColour
                        {
                            if( lid == F_Cu ) return wxColour( 180, 56, 48, 100 );
                            if( lid == B_Cu ) return wxColour( 30, 86, 150, 105 );
                            if( lid == In1_Cu ) return wxColour( 40, 145, 92, 72 );
                            if( lid == In2_Cu ) return wxColour( 188, 138, 42, 68 );
                            if( lid == In3_Cu ) return wxColour( 48, 155, 178, 68 );
                            return wxColour( 148, 86, 175, 68 );
                        };
                        auto trackColorForLayer = []( PCB_LAYER_ID lid ) -> wxColour
                        {
                            if( lid == F_Cu ) return wxColour( 228, 76, 62 );
                            if( lid == B_Cu ) return wxColour( 60, 145, 240 );
                            if( lid == In1_Cu ) return wxColour( 56, 196, 122 );
                            if( lid == In2_Cu ) return wxColour( 236, 178, 58 );
                            if( lid == In3_Cu ) return wxColour( 66, 204, 224 );
                            return wxColour( 196, 118, 226 );
                        };

                        for( const PCB_LAYER_ID zlayer : renderCuOrder )
                        {
                            gc->SetPen( *wxTRANSPARENT_PEN );
                            gc->SetBrush( wxBrush( zoneColorForLayer( zlayer ) ) );
                            for( ZONE* zn : board->Zones() )
                            {
                                if( !zn || !zn->IsFilled() || !zn->GetLayerSet().test( zlayer ) ) continue;
                                auto polys = zn->GetFilledPolysList( zlayer );
                                if( !polys ) continue;
                                for( int oi = 0; oi < polys->OutlineCount(); ++oi )
                                {
                                    const SHAPE_LINE_CHAIN& ch = polys->COutline( oi );
                                    if( ch.PointCount() < 3 ) continue;
                                    wxGraphicsPath path = gc->CreatePath();
                                    wxPoint2DDouble p0 = toPx( pcbIUScale.IUTomm( ch.CPoint( 0 ).x ),
                                                               pcbIUScale.IUTomm( ch.CPoint( 0 ).y ) );
                                    path.MoveToPoint( p0.m_x, p0.m_y );
                                    for( int vi = 1; vi < ch.PointCount(); ++vi )
                                    {
                                        wxPoint2DDouble pv = toPx( pcbIUScale.IUTomm( ch.CPoint( vi ).x ),
                                                                   pcbIUScale.IUTomm( ch.CPoint( vi ).y ) );
                                        path.AddLineToPoint( pv.m_x, pv.m_y );
                                    }
                                    path.CloseSubpath();
                                    gc->FillPath( path );
                                }
                            }
                        }

                        // 2. Copper tracks (B.Cu -> inner copper layers -> F.Cu)
                        for( const PCB_LAYER_ID tlay : renderCuOrder )
                        {
                            const wxColour tCol = trackColorForLayer( tlay );
                            for( PCB_TRACK* tr : board->Tracks() )
                            {
                                if( !tr || tr->Type() == PCB_VIA_T || tr->GetLayer() != tlay ) continue;
                                double pw = std::max( 1.5, pcbIUScale.IUTomm( tr->GetWidth() ) * scale );
                                wxPen pen( tCol, 1 );
                                pen.SetCap( wxCAP_ROUND );
                                pen.SetWidth( static_cast<int>( std::round( pw ) ) );
                                gc->SetPen( pen );
                                wxPoint2DDouble p1 = toPx( pcbIUScale.IUTomm( tr->GetStart().x ),
                                                           pcbIUScale.IUTomm( tr->GetStart().y ) );
                                wxPoint2DDouble p2 = toPx( pcbIUScale.IUTomm( tr->GetEnd().x ),
                                                           pcbIUScale.IUTomm( tr->GetEnd().y ) );
                                gc->StrokeLine( p1.m_x, p1.m_y, p2.m_x, p2.m_y );
                            }
                        }

                        // 3. Footprint courtyards, pads, holes & silkscreen references
                        for( FOOTPRINT* fp : board->Footprints() )
                        {
                            if( !fp ) continue;
                            const SHAPE_POLY_SET& cy = fp->GetCourtyard( fp->GetLayer() );
                            if( cy.OutlineCount() > 0 && ( fp->GetAttributes() & FP_BOARD_ONLY ) == 0 )
                            {
                                BOX2I cyb = cy.BBox();
                                wxPoint2DDouble tl = toPx( pcbIUScale.IUTomm( cyb.GetLeft() ),
                                                           pcbIUScale.IUTomm( cyb.GetTop() ) );
                                wxPoint2DDouble br = toPx( pcbIUScale.IUTomm( cyb.GetRight() ),
                                                           pcbIUScale.IUTomm( cyb.GetBottom() ) );
                                gc->SetPen( wxPen( wxColour( 140, 150, 165, 170 ), 1 ) );
                                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                                gc->DrawRectangle( tl.m_x, tl.m_y,
                                                   std::max( 2.0, br.m_x - tl.m_x ),
                                                   std::max( 2.0, br.m_y - tl.m_y ) );
                            }

                            for( PAD* pad : fp->Pads() )
                            {
                                if( !pad ) continue;
                                BOX2I pbb = pad->GetBoundingBox();
                                wxPoint2DDouble tl = toPx( pcbIUScale.IUTomm( pbb.GetLeft() ),
                                                           pcbIUScale.IUTomm( pbb.GetTop() ) );
                                wxPoint2DDouble br = toPx( pcbIUScale.IUTomm( pbb.GetRight() ),
                                                           pcbIUScale.IUTomm( pbb.GetBottom() ) );
                                wxColour padCol = ( pad->GetAttribute() == PAD_ATTRIB::NPTH )
                                                      ? wxColour( 70, 75, 80 )
                                                      : ( pad->GetAttribute() == PAD_ATTRIB::PTH
                                                              ? wxColour( 220, 175, 70 )
                                                              : ( pad->GetLayerSet().test( B_Cu ) && !pad->GetLayerSet().test( F_Cu )
                                                                      ? wxColour( 60, 145, 240 )
                                                                      : wxColour( 228, 76, 62 ) ) );
                                gc->SetPen( *wxTRANSPARENT_PEN );
                                gc->SetBrush( wxBrush( padCol ) );
                                gc->DrawRectangle( tl.m_x, tl.m_y,
                                                   std::max( 2.0, br.m_x - tl.m_x ),
                                                   std::max( 2.0, br.m_y - tl.m_y ) );
                                const double drill = pcbIUScale.IUTomm( std::max( pad->GetDrillSizeX(), pad->GetDrillSizeY() ) );
                                if( drill > 0.05 )
                                {
                                    wxPoint2DDouble pc = toPx( pcbIUScale.IUTomm( pad->GetPosition().x ),
                                                               pcbIUScale.IUTomm( pad->GetPosition().y ) );
                                    const double pr = std::max( 1.5, 0.5 * drill * scale );
                                    gc->SetBrush( wxBrush( wxColour( 18, 24, 31 ) ) );
                                    gc->DrawEllipse( pc.m_x - pr, pc.m_y - pr, 2.0 * pr, 2.0 * pr );
                                }
                            }

                            // Draw F.SilkS / B.SilkS footprint outline graphics
                            for( BOARD_ITEM* gitem : fp->GraphicalItems() )
                            {
                                if( !gitem || gitem->Type() != PCB_SHAPE_T ) continue;
                                const PCB_LAYER_ID glay = gitem->GetLayer();
                                if( glay != F_SilkS && glay != B_SilkS ) continue;
                                PCB_SHAPE* gsh = static_cast<PCB_SHAPE*>( gitem );
                                gc->SetPen( wxPen( glay == F_SilkS ? wxColour( 228, 232, 238, 210 )
                                                                   : wxColour( 195, 165, 220, 170 ), 1 ) );
                                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                                if( gsh->GetShape() == SHAPE_T::CIRCLE )
                                {
                                    wxPoint2DDouble cc = toPx( pcbIUScale.IUTomm( gsh->GetCenter().x ),
                                                               pcbIUScale.IUTomm( gsh->GetCenter().y ) );
                                    const double cr = std::max( 1.5, pcbIUScale.IUTomm( gsh->GetRadius() ) * scale );
                                    if( gsh->IsSolidFill() )
                                        gc->SetBrush( wxBrush( wxColour( 235, 240, 245, 220 ) ) );
                                    gc->DrawEllipse( cc.m_x - cr, cc.m_y - cr, 2.0 * cr, 2.0 * cr );
                                }
                                else if( gsh->GetShape() == SHAPE_T::RECTANGLE )
                                {
                                    BOX2I rbb = gsh->GetBoundingBox();
                                    wxPoint2DDouble rtl = toPx( pcbIUScale.IUTomm( rbb.GetLeft() ),
                                                                pcbIUScale.IUTomm( rbb.GetTop() ) );
                                    wxPoint2DDouble rbr = toPx( pcbIUScale.IUTomm( rbb.GetRight() ),
                                                                pcbIUScale.IUTomm( rbb.GetBottom() ) );
                                    gc->DrawRectangle( rtl.m_x, rtl.m_y,
                                                       std::max( 2.0, rbr.m_x - rtl.m_x ),
                                                       std::max( 2.0, rbr.m_y - rtl.m_y ) );
                                }
                                else
                                {
                                    wxPoint2DDouble gp1 = toPx( pcbIUScale.IUTomm( gsh->GetStart().x ),
                                                                pcbIUScale.IUTomm( gsh->GetStart().y ) );
                                    wxPoint2DDouble gp2 = toPx( pcbIUScale.IUTomm( gsh->GetEnd().x ),
                                                                pcbIUScale.IUTomm( gsh->GetEnd().y ) );
                                    gc->StrokeLine( gp1.m_x, gp1.m_y, gp2.m_x, gp2.m_y );
                                }
                            }

                        }

                        // 4. Vias (color-coded for Through / Blind / Buried / Microvia)
                        for( PCB_TRACK* tr : board->Tracks() )
                        {
                            if( !tr || tr->Type() != PCB_VIA_T ) continue;
                            PCB_VIA* via = static_cast<PCB_VIA*>( tr );
                            wxPoint2DDouble vc = toPx( pcbIUScale.IUTomm( via->GetPosition().x ),
                                                       pcbIUScale.IUTomm( via->GetPosition().y ) );
                            const double vr = std::max( 2.2, 0.5 * pcbIUScale.IUTomm( via->GetWidth() ) * scale );
                            const double dr = std::max( 1.0, 0.5 * pcbIUScale.IUTomm( via->GetDrillValue() ) * scale );
                            wxColour viaRingCol( 210, 195, 110 );
                            if( via->GetViaType() == VIATYPE::MICROVIA )
                                viaRingCol = wxColour( 56, 218, 255 );
                            else if( via->GetViaType() == VIATYPE::BLIND )
                                viaRingCol = wxColour( 76, 224, 152 );
                            else if( via->GetViaType() == VIATYPE::BURIED )
                                viaRingCol = wxColour( 196, 128, 255 );
                            gc->SetPen( *wxTRANSPARENT_PEN );
                            gc->SetBrush( wxBrush( viaRingCol ) );
                            gc->DrawEllipse( vc.m_x - vr, vc.m_y - vr, 2.0 * vr, 2.0 * vr );
                            gc->SetBrush( wxBrush( wxColour( 18, 24, 31 ) ) );
                            gc->DrawEllipse( vc.m_x - dr, vc.m_y - dr, 2.0 * dr, 2.0 * dr );
                        }

                        // Render references above all pads/vias, still anchored to the
                        // actual silk coordinates. The contrast stroke is preview-only.
                        const wxFont referenceFont = LixteenScaleFontForMemoryDC(
                                this, mdc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_BOLD ) );
                        for( FOOTPRINT* fp : board->Footprints() )
                        {
                            if( !fp || !fp->Reference().IsVisible() )
                                continue;
                            const auto pos = fp->Reference().GetPosition();
                            const auto point = toPx( pcbIUScale.IUTomm( pos.x ), pcbIUScale.IUTomm( pos.y ) );
                            const auto ref = fp->GetReference();
                            gc->SetFont( referenceFont, wxColour( 18, 24, 31 ) );
                            double width = 0, height = 0;
                            gc->GetTextExtent( ref, &width, &height );
                            const double x = point.m_x - width * 0.5;
                            const double y = point.m_y - height * 0.5;
                            for( int dx = -1; dx <= 1; ++dx )
                                for( int dy = -1; dy <= 1; ++dy )
                                    if( dx || dy )
                                        gc->DrawText( ref, x + dx, y + dy );
                            gc->SetFont( referenceFont, wxColour( 235, 240, 245 ) );
                            gc->DrawText( ref, x, y );
                        }

                        // 5. Edge.Cuts segments & arcs
                        gc->SetPen( wxPen( wxColour( 250, 215, 50 ), 2 ) );
                        gc->SetBrush( *wxTRANSPARENT_BRUSH );
                        for( BOARD_ITEM* item : board->Drawings() )
                        {
                            if( !item || item->GetLayer() != Edge_Cuts || item->Type() != PCB_SHAPE_T ) continue;
                            PCB_SHAPE* shape = static_cast<PCB_SHAPE*>( item );
                            if( shape->GetShape() == SHAPE_T::ARC )
                            {
                                wxPoint2DDouble p1 = toPx( pcbIUScale.IUTomm( shape->GetStart().x ),
                                                           pcbIUScale.IUTomm( shape->GetStart().y ) );
                                wxPoint2DDouble pm = toPx( pcbIUScale.IUTomm( shape->GetArcMid().x ),
                                                           pcbIUScale.IUTomm( shape->GetArcMid().y ) );
                                wxPoint2DDouble p2 = toPx( pcbIUScale.IUTomm( shape->GetEnd().x ),
                                                           pcbIUScale.IUTomm( shape->GetEnd().y ) );
                                gc->StrokeLine( p1.m_x, p1.m_y, pm.m_x, pm.m_y );
                                gc->StrokeLine( pm.m_x, pm.m_y, p2.m_x, p2.m_y );
                            }
                            else if( shape->GetShape() == SHAPE_T::RECTANGLE )
                            {
                                BOX2I rbb = shape->GetBoundingBox();
                                wxPoint2DDouble tl = toPx( pcbIUScale.IUTomm( rbb.GetLeft() ),
                                                           pcbIUScale.IUTomm( rbb.GetTop() ) );
                                wxPoint2DDouble br = toPx( pcbIUScale.IUTomm( rbb.GetRight() ),
                                                           pcbIUScale.IUTomm( rbb.GetBottom() ) );
                                gc->DrawRectangle( tl.m_x, tl.m_y,
                                                   std::max( 2.0, br.m_x - tl.m_x ),
                                                   std::max( 2.0, br.m_y - tl.m_y ) );
                            }
                            else
                            {
                                wxPoint2DDouble p1 = toPx( pcbIUScale.IUTomm( shape->GetStart().x ),
                                                           pcbIUScale.IUTomm( shape->GetStart().y ) );
                                wxPoint2DDouble p2 = toPx( pcbIUScale.IUTomm( shape->GetEnd().x ),
                                                           pcbIUScale.IUTomm( shape->GetEnd().y ) );
                                gc->StrokeLine( p1.m_x, p1.m_y, p2.m_x, p2.m_y );
                            }
                        }

                        // 6. Optional M9.4 Multi-Physics Pseudo-Color Heatmap & Risk-Segment Overlay
                        const auto ovIt = GetLixteenSimOverlays().find( this );
                        if( ovIt != GetLixteenSimOverlays().end() && !ovIt->second.json_body.empty() )
                        {
                            lixteen::sim::SimOverlayPayload ov;
                            if( lixteen::sim::ParseSimOverlayJson( ovIt->second.json_body, ov ) && !ov.clear_only )
                            {
                                if( ov.has_heatmap && ov.heatmap.nx > 0 && ov.heatmap.ny > 0 &&
                                    static_cast<int>( ov.heatmap.values.size() ) == ov.heatmap.nx * ov.heatmap.ny )
                                {
                                    const double cwMm = ( ov.heatmap.max_x_mm - ov.heatmap.min_x_mm ) / ov.heatmap.nx;
                                    const double chMm = ( ov.heatmap.max_y_mm - ov.heatmap.min_y_mm ) / ov.heatmap.ny;
                                    const double vSpan = std::max( 1e-6, ov.heatmap.max_val - ov.heatmap.min_val );
                                    gc->SetPen( *wxTRANSPARENT_PEN );
                                    for( int hy = 0; hy < ov.heatmap.ny; ++hy )
                                    {
                                        for( int hx = 0; hx < ov.heatmap.nx; ++hx )
                                        {
                                            const size_t idx = static_cast<size_t>( hy * ov.heatmap.nx + hx );
                                            if( idx < ov.heatmap.mask.size() && ov.heatmap.mask[idx] == 0 )
                                                continue;
                                            const double t = ( ov.heatmap.values[idx] - ov.heatmap.min_val ) / vSpan;
                                            double r = 0, g = 0, b = 0, a = 0;
                                            lixteen::sim::SampleColormapRgba( ov.heatmap.colormap, t, ov.opacity, r, g, b, a );
                                            wxPoint2DDouble p0 = toPx( ov.heatmap.min_x_mm + hx * cwMm,
                                                                       ov.heatmap.min_y_mm + hy * chMm );
                                            wxPoint2DDouble p1 = toPx( ov.heatmap.min_x_mm + ( hx + 1 ) * cwMm,
                                                                       ov.heatmap.min_y_mm + ( hy + 1 ) * chMm );
                                            gc->SetBrush( wxBrush( wxColour(
                                                    static_cast<unsigned char>( r * 255.0 ),
                                                    static_cast<unsigned char>( g * 255.0 ),
                                                    static_cast<unsigned char>( b * 255.0 ),
                                                    static_cast<unsigned char>( a * 255.0 ) ) ) );
                                            gc->DrawRectangle( p0.m_x, p0.m_y,
                                                               std::max( 1.0, p1.m_x - p0.m_x + 0.6 ),
                                                               std::max( 1.0, p1.m_y - p0.m_y + 0.6 ) );
                                        }
                                    }

                                    // Crisp colorbar legend on top-right of preview
                                    const double barX = imgW - 56.0;
                                    const double barY = 54.0;
                                    const double barW = 18.0;
                                    const double barH = 180.0;
                                    gc->SetBrush( wxBrush( wxColour( 12, 17, 24, 210 ) ) );
                                    gc->SetPen( wxPen( wxColour( 72, 92, 118, 220 ), 1 ) );
                                    gc->DrawRoundedRectangle( barX - 88.0, barY - 34.0, 134.0, barH + 54.0, 6.0 );
                                    gc->SetFont( wxFont( 9, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD ),
                                                 wxColour( 235, 242, 250 ) );
                                    gc->DrawText( wxString::FromUTF8( ov.heatmap.unit ), barX - 80.0, barY - 24.0 );
                                    gc->SetPen( *wxTRANSPARENT_PEN );
                                    for( int k = 0; k < 48; ++k )
                                    {
                                        const double t = 1.0 - ( static_cast<double>( k ) / 47.0 );
                                        double r = 0, g = 0, b = 0, a = 0;
                                        lixteen::sim::SampleColormapRgba( ov.heatmap.colormap, t, 1.0, r, g, b, a );
                                        gc->SetBrush( wxBrush( wxColour(
                                                static_cast<unsigned char>( r * 255.0 ),
                                                static_cast<unsigned char>( g * 255.0 ),
                                                static_cast<unsigned char>( b * 255.0 ) ) ) );
                                        gc->DrawRectangle( barX, barY + k * ( barH / 48.0 ), barW, ( barH / 48.0 ) + 1.0 );
                                    }
                                    gc->SetFont( wxFont( 8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL ),
                                                 wxColour( 218, 228, 240 ) );
                                    gc->DrawText( wxString::Format( "%.2f", ov.heatmap.max_val ), barX - 78.0, barY - 2.0 );
                                    gc->DrawText( wxString::Format( "%.2f", 0.5 * ( ov.heatmap.min_val + ov.heatmap.max_val ) ),
                                                  barX - 78.0, barY + 0.5 * barH - 6.0 );
                                    gc->DrawText( wxString::Format( "%.2f", ov.heatmap.min_val ), barX - 78.0, barY + barH - 12.0 );
                                }

                                for( const auto& seg : ov.risk_segments )
                                {
                                    wxPoint2DDouble p1 = toPx( seg.x1_mm, seg.y1_mm );
                                    wxPoint2DDouble p2 = toPx( seg.x2_mm, seg.y2_mm );
                                    const wxColour c = ( seg.severity == "error" )
                                                           ? wxColour( 255, 72, 72, 235 )
                                                           : wxColour( 255, 196, 48, 235 );
                                    gc->SetPen( wxPen( c, std::max( 3, static_cast<int>( std::round( seg.width_mm * scale ) ) ) ) );
                                    gc->StrokeLine( p1.m_x, p1.m_y, p2.m_x, p2.m_y );
                                }
                                for( const auto& hs : ov.hotspots )
                                {
                                    wxPoint2DDouble c = toPx( hs.x_mm, hs.y_mm );
                                    const double rr = std::max( 8.0, hs.radius_mm * scale );
                                    const wxColour col = ( hs.severity == "error" )
                                                             ? wxColour( 255, 78, 78, 240 )
                                                             : ( hs.severity == "warning" ? wxColour( 255, 200, 56, 240 )
                                                                                          : wxColour( 66, 212, 255, 240 ) );
                                    gc->SetPen( wxPen( col, 2 ) );
                                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                                    gc->DrawEllipse( c.m_x - rr, c.m_y - rr, 2.0 * rr, 2.0 * rr );
                                    gc->SetFont( wxFont( 8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD ), col );
                                    gc->DrawText( wxString::FromUTF8( hs.label + ( hs.value_text.empty() ? "" : ( " " + hs.value_text ) ) ),
                                                  c.m_x + rr + 4.0, c.m_y - 7.0 );
                                }
                            }
                        }
                    }
                }

                const bool saved = bmp.SaveFile( outPath, wxBITMAP_TYPE_PNG );
                wxULongLong fsz = saved ? wxFileName::GetSize( outPath ) : wxInvalidSize;
                reply.ok              = saved && fsz != wxInvalidSize && fsz.GetValue() > 0;
                reply.output_path     = toUtf8( outPath );
                reply.image_width_px  = imgW;
                reply.image_height_px = imgH;
                reply.file_size_bytes = ( fsz != wxInvalidSize ) ? static_cast<std::size_t>( fsz.GetValue() ) : 0;
                if( !reply.ok )
                    reply.error = "导出 PCB PNG 截图失败";
            }
            else
            {
                reply.error = "未知的 PCB 命令: " + cmd.action;
            }

            payload = lixteen::agent::SerializeEditorMutationReplyJson( reply );
            break;
        }

        if( payload == "LIXTEEN_AUTO_CALC_IMPEDANCE" )
        {
            aHandled = true;
            const int updated = board ? LixteenApplyProjectAutoImpedanceRules( board, Prj(), false, nullptr ) : 0;
            payload = nlohmann::json{ { "ok", true }, { "updated_rules", updated } }.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_PCB_FANOUT:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( std::strlen( "LIXTEEN_PCB_FANOUT:" ) ) );
                const std::string targetRef = req.value( "ref", "" );
                FOOTPRINT* targetFp = nullptr;
                if( board )
                {
                    for( FOOTPRINT* fp : board->Footprints() )
                    {
                        if( fp && ( targetRef.empty() || PcbUtf8( fp->GetReference() ) == targetRef ) )
                        {
                            targetFp = fp;
                            if( !targetRef.empty() ) break;
                        }
                    }
                }
                if( board && targetFp )
                {
                    lixteen::cad::FanoutFootprintInput in;
                    in.ref             = PcbUtf8( targetFp->GetReference() );
                    in.footprint_name  = static_cast<std::string>( targetFp->GetFPID().Format() );
                    in.on_bottom_layer = targetFp->IsFlipped();
                    in.center_x_mm     = pcbIUScale.IUTomm( targetFp->GetPosition().x );
                    in.center_y_mm     = pcbIUScale.IUTomm( targetFp->GetPosition().y );
                    for( PAD* pad : targetFp->Pads() )
                    {
                        if( !pad ) continue;
                        lixteen::cad::FanoutPadInput pi;
                        pi.pad_number      = PcbUtf8( pad->GetNumber() );
                        pi.net_code        = pad->GetNetCode();
                        pi.net_name        = PcbUtf8( pad->GetNetname() );
                        pi.x_mm            = pcbIUScale.IUTomm( pad->GetPosition().x );
                        pi.y_mm            = pcbIUScale.IUTomm( pad->GetPosition().y );
                        const BOX2I pbb    = pad->GetBoundingBox();
                        pi.w_mm            = pcbIUScale.IUTomm( pbb.GetWidth() );
                        pi.h_mm            = pcbIUScale.IUTomm( pbb.GetHeight() );
                        pi.is_smd          = ( pad->GetAttribute() == PAD_ATTRIB::SMD );
                        pi.is_thermal_ep   = ( pi.is_smd && pi.w_mm >= 1.8 && pi.h_mm >= 1.8 );
                        pi.is_power_or_gnd = lixteen::cad::IsPowerOrGroundNetName( pi.net_name );
                        in.pads.push_back( std::move( pi ) );
                    }
                    lixteen::cad::FanoutRules rules;
                    const auto plan = lixteen::cad::PlanFootprintEscapeFanout( in, rules );
                    if( plan.ok )
                    {
                        BOARD_COMMIT commit( this );
                        for( const auto& t : plan.tracks )
                        {
                            PCB_TRACK* trk = new PCB_TRACK( board );
                            trk->SetLayer( t.on_bottom_layer ? B_Cu : F_Cu );
                            trk->SetStart( VECTOR2I( pcbIUScale.mmToIU( t.x0_mm ), pcbIUScale.mmToIU( t.y0_mm ) ) );
                            trk->SetEnd( VECTOR2I( pcbIUScale.mmToIU( t.x1_mm ), pcbIUScale.mmToIU( t.y1_mm ) ) );
                            trk->SetWidth( pcbIUScale.mmToIU( t.width_mm ) );
                            trk->SetNetCode( t.net_code );
                            commit.Add( trk );
                        }
                        for( const auto& v : plan.vias )
                        {
                            PCB_VIA* via = new PCB_VIA( board );
                            via->SetViaType( VIATYPE::THROUGH );
                            via->SetLayerPair( F_Cu, B_Cu );
                            via->SetPosition( VECTOR2I( pcbIUScale.mmToIU( v.x_mm ), pcbIUScale.mmToIU( v.y_mm ) ) );
                            via->SetWidth( pcbIUScale.mmToIU( v.size_mm ) );
                            via->SetDrill( pcbIUScale.mmToIU( v.drill_mm ) );
                            via->SetNetCode( v.net_code );
                            commit.Add( via );
                        }
                        commit.Push( _( "M9.2 BGA/QFN Fanout" ) );
                        if( board->GetConnectivity() ) board->GetConnectivity()->RecalculateRatsnest();
                        if( GetCanvas() ) GetCanvas()->Refresh();
                        reply["ok"]             = true;
                        reply["archetype"]      = plan.detected_archetype;
                        reply["tracks_added"]   = static_cast<int>( plan.tracks.size() );
                        reply["vias_added"]     = static_cast<int>( plan.vias.size() );
                        reply["power_pads"]     = plan.fanned_power_pads;
                        reply["ep_vias"]        = plan.ep_thermal_vias;
                    }
                }
            }
            catch( const std::exception& ex ) { reply["error"] = ex.what(); }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_PCB_ZONE_REGION:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( std::strlen( "LIXTEEN_PCB_ZONE_REGION:" ) ) );
                const std::string op = req.value( "op", "refill" );
                const BOX2I rbox(
                        VECTOR2I( pcbIUScale.mmToIU( req.value( "min_x_mm", 0.0 ) ),
                                  pcbIUScale.mmToIU( req.value( "min_y_mm", 0.0 ) ) ),
                        VECTOR2I( pcbIUScale.mmToIU( req.value( "max_x_mm", 10.0 ) - req.value( "min_x_mm", 0.0 ) ),
                                  pcbIUScale.mmToIU( req.value( "max_y_mm", 10.0 ) - req.value( "min_y_mm", 0.0 ) ) ) );
                std::vector<ZONE*> hitZones;
                if( board )
                {
                    for( ZONE* z : board->Zones() )
                    {
                        if( z && !z->GetIsRuleArea() && z->GetBoundingBox().Intersects( rbox ) )
                            hitZones.push_back( z );
                    }
                }
                if( board && !hitZones.empty() )
                {
                    BOARD_COMMIT commit( this );
                    if( op == "clear" )
                    {
                        for( ZONE* z : hitZones )
                        {
                            commit.Modify( z );
                            z->UnFill();
                        }
                        commit.Push( _( "M9.2 Local Zone Clear" ), SKIP_CONNECTIVITY | ZONE_FILL_OP );
                    }
                    else
                    {
                        board->IncrementTimeStamp();
                        ZONE_FILLER filler( board, &commit );
                        if( filler.Fill( hitZones ) )
                            commit.Push( _( "M9.2 Local Zone Refill" ), SKIP_CONNECTIVITY | ZONE_FILL_OP );
                        else
                            commit.Revert();
                    }
                    int filledTotal = 0;
                    int totalZones  = 0;
                    for( ZONE* z : board->Zones() )
                    {
                        if( z && !z->GetIsRuleArea() )
                        {
                            ++totalZones;
                            if( z->IsFilled() ) ++filledTotal;
                        }
                    }
                    reply["ok"]           = true;
                    reply["hit_zones"]    = static_cast<int>( hitZones.size() );
                    reply["filled_zones"] = filledTotal;
                    reply["total_zones"]  = totalZones;
                }
            }
            catch( const std::exception& ex ) { reply["error"] = ex.what(); }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_PCB_DXF_OUTLINE:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( std::strlen( "LIXTEEN_PCB_DXF_OUTLINE:" ) ) );
                const std::string dxfPath = req.value( "dxf_path", "" );
                const int         anchorI = req.value( "anchor", 0 );
                const bool        replace = req.value( "replace_existing", true );
                if( board && !dxfPath.empty() )
                {
                    GRAPHICS_IMPORT_MGR      mgr;
                    GRAPHICS_IMPORTER_PCBNEW importer( board );
                    importer.SetLayer( Edge_Cuts );
                    importer.SetLineWidthMM( req.value( "line_width_mm", 0.15 ) );
                    if( auto plugin = mgr.GetPlugin( GRAPHICS_IMPORT_MGR::DXF ) )
                    {
                        if( auto* dxf = dynamic_cast<DXF_IMPORT_PLUGIN*>( plugin.get() ) )
                            dxf->SetUnit( DXF_IMPORT_UNITS::MM );
                        importer.SetPlugin( std::move( plugin ) );
                        LOCALE_IO dummy;
                        if( importer.Load( wxString::FromUTF8( dxfPath ) ) )
                            importer.Import( VECTOR2D( 1.0, 1.0 ) );
                    }
                    if( !importer.GetItems().empty() )
                    {
                        BOARD_COMMIT commit( this );
                        if( replace )
                        {
                            std::vector<BOARD_ITEM*> oldEdges;
                            for( BOARD_ITEM* it : board->Drawings() )
                                if( it && it->GetLayer() == Edge_Cuts ) oldEdges.push_back( it );
                            for( BOARD_ITEM* old : oldEdges ) commit.Remove( old );
                        }
                        std::vector<lixteen::cad::OutlinePrimitive2D> prims;
                        for( auto& up : importer.GetItems() )
                        {
                            if( PCB_SHAPE* sh = dynamic_cast<PCB_SHAPE*>( up.get() ) )
                            {
                                sh->SetLayer( Edge_Cuts );
                                lixteen::cad::OutlinePrimitive2D p;
                                if( sh->GetShape() == SHAPE_T::SEGMENT )
                                {
                                    p.kind  = lixteen::cad::OutlinePrimitiveKind::Line;
                                    p.x0_mm = pcbIUScale.IUTomm( sh->GetStart().x );
                                    p.y0_mm = pcbIUScale.IUTomm( sh->GetStart().y );
                                    p.x1_mm = pcbIUScale.IUTomm( sh->GetEnd().x );
                                    p.y1_mm = pcbIUScale.IUTomm( sh->GetEnd().y );
                                    prims.push_back( p );
                                }
                                else if( sh->GetShape() == SHAPE_T::ARC )
                                {
                                    p.kind  = lixteen::cad::OutlinePrimitiveKind::Arc;
                                    p.x0_mm = pcbIUScale.IUTomm( sh->GetStart().x );
                                    p.y0_mm = pcbIUScale.IUTomm( sh->GetStart().y );
                                    p.xm_mm = pcbIUScale.IUTomm( sh->GetArcMid().x );
                                    p.ym_mm = pcbIUScale.IUTomm( sh->GetArcMid().y );
                                    p.x1_mm = pcbIUScale.IUTomm( sh->GetEnd().x );
                                    p.y1_mm = pcbIUScale.IUTomm( sh->GetEnd().y );
                                    prims.push_back( p );
                                }
                                else if( sh->GetShape() == SHAPE_T::CIRCLE )
                                {
                                    p.kind      = lixteen::cad::OutlinePrimitiveKind::Circle;
                                    p.xm_mm     = pcbIUScale.IUTomm( sh->GetCenter().x );
                                    p.ym_mm     = pcbIUScale.IUTomm( sh->GetCenter().y );
                                    p.radius_mm = pcbIUScale.IUTomm( sh->GetRadius() );
                                    prims.push_back( p );
                                }
                            }
                            commit.Add( up.release() );
                        }
                        const auto an = lixteen::cad::ChainAndAlignBoardOutline(
                                prims, static_cast<lixteen::cad::OutlineOriginAnchor>( anchorI ), 0.0, 0.0, 0.05 );
                        const VECTOR2I anchorPt( pcbIUScale.mmToIU( an.anchor_x_mm ),
                                                 pcbIUScale.mmToIU( an.anchor_y_mm ) );
                        board->GetDesignSettings().SetAuxOrigin( anchorPt );
                        board->GetDesignSettings().SetGridOrigin( anchorPt );
                        commit.Push( _( "M9.2 DXF Outline & Origin" ) );
                        if( GetCanvas() ) GetCanvas()->Refresh();
                        reply["ok"]                 = an.ok;
                        reply["has_closed_outer"]   = an.has_closed_outer;
                        reply["has_non_orthogonal"] = an.has_non_orthogonal;
                        reply["primitives"]         = an.total_primitives;
                        reply["aux_origin_x_mm"]    = pcbIUScale.IUTomm( board->GetDesignSettings().GetAuxOrigin().x );
                        reply["aux_origin_y_mm"]    = pcbIUScale.IUTomm( board->GetDesignSettings().GetAuxOrigin().y );
                    }
                }
            }
            catch( const std::exception& ex ) { reply["error"] = ex.what(); }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_PCB_DIFF_HUD_PROBE:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( std::strlen( "LIXTEEN_PCB_DIFF_HUD_PROBE:" ) ) );
                if( board )
                {
                    const auto snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( board );
                    lixteen::pcb::ImpedanceGeometryParams gp;
                    gp.copper_layer_index = 0;
                    gp.is_differential    = true;
                    gp.width_mm           = 0.20;
                    gp.diff_gap_mm        = 0.15;
                    const auto impRes = lixteen::pcb::AnalyzeTraceImpedance( snap, gp );
                    lixteen::cad::DiffPairTuningHudInput hudIn;
                    hudIn.mode             = lixteen::cad::TuningHudMode::DiffPairLength;
                    hudIn.net_label        = req.value( "net_label", "USB_D+/D-" );
                    hudIn.layer_name       = "F.Cu";
                    hudIn.current_len_mm   = req.value( "current_mm", 25.0 );
                    hudIn.has_target_range = true;
                    hudIn.target_min_mm    = req.value( "min_mm", 24.75 );
                    hudIn.target_max_mm    = req.value( "max_mm", 25.25 );
                    hudIn.has_skew         = true;
                    hudIn.skew_mm          = req.value( "skew_mm", 0.0508 );
                    hudIn.delay_ps_per_mm  = ( impRes.valid && impRes.delay_ps_per_mm > 1.0 ) ? impRes.delay_ps_per_mm : 6.10;
                    const auto hudOut = lixteen::cad::ComputeDiffPairTuningHudMetrics( hudIn );
                    reply["ok"]              = ( hudOut.current_mil > 0.0 && hudOut.current_ps > 0.0 );
                    reply["delay_ps_per_mm"] = hudIn.delay_ps_per_mm;
                    reply["current_mil"]     = hudOut.current_mil;
                    reply["current_ps"]      = hudOut.current_ps;
                    reply["skew_mil"]        = hudOut.skew_mil;
                    reply["skew_ps"]         = hudOut.skew_ps;
                    reply["headline"]        = hudOut.headline;
                    reply["length_line"]     = hudOut.length_line;
                    reply["skew_delay_line"] = hudOut.skew_delay_line;
                }
            }
            catch( const std::exception& ex ) { reply["error"] = ex.what(); }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_PCB_SIM_OVERLAY:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const std::string body = payload.substr( std::strlen( "LIXTEEN_PCB_SIM_OVERLAY:" ) );
                lixteen::sim::SimOverlayPayload ov;
                if( lixteen::sim::ParseSimOverlayJson( body, ov ) )
                {
                    PCB_DRAW_PANEL_GAL* gal  = GetCanvas();
                    KIGFX::VIEW*        view = gal ? gal->GetView() : nullptr;
                    auto&               st   = GetLixteenSimOverlays()[this];
                    if( ov.clear_only )
                    {
                        if( st.overlay && view )
                        {
                            st.overlay->Clear();
                            view->Remove( st.overlay.get() );
                        }
                        st.overlay.reset();
                        st.json_body.clear();
                        GetLixteenSimOverlays().erase( this );
                        if( gal )
                            gal->Refresh();
                        reply["ok"]      = true;
                        reply["cleared"] = true;
                    }
                    else
                    {
                        st.json_body = body;
                        int cellsDrawn = 0;
                        if( view )
                        {
                            if( !st.overlay )
                                st.overlay = view->MakeOverlay();
                            st.overlay->Clear();

                            if( ov.has_heatmap && ov.heatmap.nx > 0 && ov.heatmap.ny > 0 &&
                                static_cast<int>( ov.heatmap.values.size() ) == ov.heatmap.nx * ov.heatmap.ny )
                            {
                                const double cwMm = ( ov.heatmap.max_x_mm - ov.heatmap.min_x_mm ) / ov.heatmap.nx;
                                const double chMm = ( ov.heatmap.max_y_mm - ov.heatmap.min_y_mm ) / ov.heatmap.ny;
                                const double vSpan = std::max( 1e-6, ov.heatmap.max_val - ov.heatmap.min_val );
                                st.overlay->SetIsFill( true );
                                st.overlay->SetIsStroke( false );
                                for( int hy = 0; hy < ov.heatmap.ny; ++hy )
                                {
                                    for( int hx = 0; hx < ov.heatmap.nx; ++hx )
                                    {
                                        const size_t idx = static_cast<size_t>( hy * ov.heatmap.nx + hx );
                                        if( idx < ov.heatmap.mask.size() && ov.heatmap.mask[idx] == 0 )
                                            continue;
                                        const double t = ( ov.heatmap.values[idx] - ov.heatmap.min_val ) / vSpan;
                                        double r = 0, g = 0, b = 0, a = 0;
                                        lixteen::sim::SampleColormapRgba( ov.heatmap.colormap, t, ov.opacity, r, g, b, a );
                                        st.overlay->SetFillColor( KIGFX::COLOR4D( r, g, b, a ) );
                                        const VECTOR2D p0( pcbIUScale.mmToIU( ov.heatmap.min_x_mm + hx * cwMm ),
                                                           pcbIUScale.mmToIU( ov.heatmap.min_y_mm + hy * chMm ) );
                                        const VECTOR2D p1( pcbIUScale.mmToIU( ov.heatmap.min_x_mm + ( hx + 1 ) * cwMm ),
                                                           pcbIUScale.mmToIU( ov.heatmap.min_y_mm + ( hy + 1 ) * chMm ) );
                                        st.overlay->Rectangle( p0, p1 );
                                        ++cellsDrawn;
                                    }
                                }
                            }

                            for( const auto& seg : ov.risk_segments )
                            {
                                const KIGFX::COLOR4D col = ( seg.severity == "error" )
                                                               ? KIGFX::COLOR4D( 1.0, 0.25, 0.25, 0.92 )
                                                               : KIGFX::COLOR4D( 1.0, 0.78, 0.18, 0.90 );
                                st.overlay->SetIsFill( true );
                                st.overlay->SetIsStroke( true );
                                st.overlay->SetFillColor( col );
                                st.overlay->SetStrokeColor( col );
                                st.overlay->Segment(
                                        VECTOR2D( pcbIUScale.mmToIU( seg.x1_mm ), pcbIUScale.mmToIU( seg.y1_mm ) ),
                                        VECTOR2D( pcbIUScale.mmToIU( seg.x2_mm ), pcbIUScale.mmToIU( seg.y2_mm ) ),
                                        pcbIUScale.mmToIU( std::max( 0.25, seg.width_mm ) ) );
                            }

                            for( const auto& hs : ov.hotspots )
                            {
                                const KIGFX::COLOR4D col = ( hs.severity == "error" )
                                                               ? KIGFX::COLOR4D( 1.0, 0.28, 0.28, 0.95 )
                                                               : ( hs.severity == "warning"
                                                                           ? KIGFX::COLOR4D( 1.0, 0.82, 0.20, 0.95 )
                                                                           : KIGFX::COLOR4D( 0.26, 0.86, 1.0, 0.95 ) );
                                st.overlay->SetIsFill( false );
                                st.overlay->SetIsStroke( true );
                                st.overlay->SetStrokeColor( col );
                                st.overlay->SetLineWidth( pcbIUScale.mmToIU( 0.22 ) );
                                st.overlay->Circle(
                                        VECTOR2D( pcbIUScale.mmToIU( hs.x_mm ), pcbIUScale.mmToIU( hs.y_mm ) ),
                                        pcbIUScale.mmToIU( std::max( 0.5, hs.radius_mm ) ) );
                            }
                            view->Update( st.overlay.get() );
                            if( gal )
                                gal->Refresh();
                        }
                        reply["ok"]             = true;
                        reply["cells_drawn"]    = cellsDrawn;
                        reply["risk_segments"]  = static_cast<int>( ov.risk_segments.size() );
                        reply["hotspots"]       = static_cast<int>( ov.hotspots.size() );
                    }
                }
            }
            catch( const std::exception& ex ) { reply["error"] = ex.what(); }
            payload = reply.dump();
            break;
        }

        break;
    } while( false );
}
