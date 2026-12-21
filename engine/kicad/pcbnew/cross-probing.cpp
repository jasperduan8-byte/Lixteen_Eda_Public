/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-3.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */


/**
 * @file pcbnew/cross-probing.cpp
 * @brief Cross probing functions to handle communication to and from Eeschema.
 * Handle messages between Pcbnew and Eeschema via a socket, the port numbers are
 * KICAD_PCB_PORT_SERVICE_NUMBER (currently 4242) (Eeschema to Pcbnew)
 * KICAD_SCH_PORT_SERVICE_NUMBER (currently 4243) (Pcbnew to Eeschema)
 * Note: these ports must be enabled for firewall protection
 */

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
#include "lixteen_pcb_text_runtime.h"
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

#include "lixteen/pcb_mail_shared.h"
using namespace lixteen::pcb_mail;

const std::vector<lixteen::workbench::DiagnosticEntry>& LixteenGetLastPcbImportDiagnostics();
void LixteenClearLastPcbImportDiagnostics();

/* Execute a remote command sent via a socket on port KICAD_PCB_PORT_SERVICE_NUMBER
 *
 * Commands are:
 *
 * $NET: "net name"               Highlight the given net
 * $NETS: "net name 1,net name 2" Highlight all given nets
 * $CLEAR                         Clear existing highlight
 *
 * $CONFIG       Show the Manage Footprint Libraries dialog
 * $CUSTOM_RULES Show the "Custom Rules" page of the Board Setup dialog
 * $DRC          Show the DRC dialog
 */
void PCB_EDIT_FRAME::ExecuteRemoteCommand( const char* cmdline )
{
    char        line[1024];
    char*       idcmd;
    char*       text;
    int         netcode = -1;
    bool        multiHighlight = false;
    BOARD*      pcb = GetBoard();

    CROSS_PROBING_SETTINGS& crossProbingSettings = GetPcbNewSettings()->m_CrossProbing;

    KIGFX::VIEW*            view = m_toolManager->GetView();
    KIGFX::RENDER_SETTINGS* renderSettings = view->GetPainter()->GetSettings();

    strncpy( line, cmdline, sizeof(line) - 1 );
    line[sizeof(line) - 1] = 0;

    idcmd = strtok( line, " \n\r" );
    text  = strtok( nullptr, "\"\n\r" );

    if( idcmd == nullptr )
        return;

    if( strcmp( idcmd, "$CONFIG" ) == 0 )
    {
        GetToolManager()->RunAction( ACTIONS::showFootprintLibTable );
        return;
    }
    else if( strcmp( idcmd, "$CUSTOM_RULES" ) == 0 )
    {
        ShowBoardSetupDialog( _( "Custom Rules" ) );
        return;
    }
    else if( strcmp( idcmd, "$DRC" ) == 0 )
    {
        GetToolManager()->RunAction( PCB_ACTIONS::runDRC );
        return;
    }
    else if( strcmp( idcmd, "$CLEAR" ) == 0 || strcmp( idcmd, "$CLEAR:" ) == 0 )
    {
        if( renderSettings->IsHighlightEnabled() )
        {
            renderSettings->SetHighlight( false );
            view->UpdateAllLayersColor();
        }

        if( pcb->IsHighLightNetON() )
        {
            pcb->ResetNetHighLight();
            SetMsgPanel( pcb );
        }

        if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
            v3d->ClearCrossProbeHighlight();

        lixteen::wb::LixteenStopTargetBeacon( this, false );
        EmitLixteenPcbLinkContext( this );
        GetCanvas()->Refresh();
        return;
    }
    else if( lixteen::contracts::IsClear3DCrossProbePayload( idcmd ) )
    {
        if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
            v3d->ClearCrossProbeHighlight();
        return;
    }
    else if( std::string_view( idcmd ) == lixteen::contracts::kMailPrefixNet3D )
    {
        if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
        {
            const auto decodedNets = lixteen::contracts::DecodeNet3DMail( cmdline );
            wxString rawNets = decodedNets ? From_UTF8( *decodedNets )
                                           : ( text ? From_UTF8( text ) : wxString() );
            if( rawNets.IsEmpty() )
            {
                v3d->ClearCrossProbeHighlight();
                return;
            }

            std::vector<int> netCodes;
            int topPads = 0;
            int botPads = 0;
            wxStringTokenizer netsTok( rawNets, wxS( "," ), wxTOKEN_STRTOK );

            while( netsTok.HasMoreTokens() )
            {
                const wxString tok = netsTok.GetNextToken().Trim( true ).Trim( false );
                if( tok.IsEmpty() )
                    continue;
                if( NETINFO_ITEM* netinfo = FindPcbNetFlexible( pcb, tok ) )
                {
                    const int nc = netinfo->GetNetCode();
                    if( nc > 0 && std::find( netCodes.begin(), netCodes.end(), nc ) == netCodes.end() )
                        netCodes.push_back( nc );
                }
            }

            if( pcb && !netCodes.empty() )
            {
                for( const FOOTPRINT* fp : pcb->Footprints() )
                {
                    if( !fp )
                        continue;
                    for( const PAD* p : fp->Pads() )
                    {
                        if( !p || std::find( netCodes.begin(), netCodes.end(), p->GetNetCode() ) == netCodes.end() )
                            continue;
                        if( p->IsOnLayer( B_Cu ) && !p->IsOnLayer( F_Cu ) )
                            ++botPads;
                        else if( p->IsOnLayer( F_Cu ) && !p->IsOnLayer( B_Cu ) )
                            ++topPads;
                    }
                }
            }

            if( !netCodes.empty() )
            {
                const bool flipBottom = ( botPads > 0 && topPads == 0 ) || ( botPads > topPads );
                v3d->SyncCrossProbeHighlight( {}, netCodes, flipBottom );
            }
        }
        return;
    }
    else if( std::string_view( idcmd ) == lixteen::contracts::kMailPrefixNet )
    {
        if( !crossProbingSettings.auto_highlight )
            return;

        const auto decodedNet = lixteen::contracts::DecodeNetMail( cmdline );
        wxString net_name = decodedNet ? From_UTF8( *decodedNet )
                                       : ( text ? From_UTF8( text ) : wxString() );

        if( net_name.IsEmpty() )
        {
            renderSettings->SetHighlight( false );
            if( pcb->IsHighLightNetON() )
            {
                pcb->ResetNetHighLight();
                SetMsgPanel( pcb );
            }
            lixteen::wb::LixteenStopTargetBeacon( this, false );
            view->UpdateAllLayersColor();
            EmitLixteenPcbLinkContext( this );
            GetCanvas()->Refresh();
            return;
        }

        NETINFO_ITEM* netinfo = FindPcbNetFlexible( pcb, net_name );

        if( netinfo )
        {
            netcode = netinfo->GetNetCode();

            std::vector<MSG_PANEL_ITEM> items;
            netinfo->GetMsgPanelInfo( this, items );
            SetMsgPanel( items );
        }

        // fall through to highlighting section
    }
    else if( strcmp( idcmd, "$NETS:" ) == 0 )
    {
        if( !crossProbingSettings.auto_highlight )
            return;

        wxStringTokenizer netsTok = wxStringTokenizer( From_UTF8( text ), ",", wxTOKEN_STRTOK );
        bool first = true;

        while( netsTok.HasMoreTokens() )
        {
            NETINFO_ITEM* netinfo = pcb->FindNet( netsTok.GetNextToken().Trim( true ).Trim( false ) );

            if( netinfo )
            {
                if( first )
                {
                    // TODO: Once buses are included in netlist, show bus name
                    std::vector<MSG_PANEL_ITEM> items;
                    netinfo->GetMsgPanelInfo( this, items );
                    SetMsgPanel( items );
                    first = false;

                    pcb->SetHighLightNet( netinfo->GetNetCode() );
                    renderSettings->SetHighlight( true, netinfo->GetNetCode() );
                    multiHighlight = true;
                }
                else
                {
                    pcb->SetHighLightNet( netinfo->GetNetCode(), true );
                    renderSettings->SetHighlight( true, netinfo->GetNetCode(), true );
                }
            }
        }

        netcode = -1;

        // fall through to highlighting section
    }

    BOX2I bbox;

    if( netcode > 0 || multiHighlight )
    {
        if( !multiHighlight )
        {
            renderSettings->SetHighlight( ( netcode >= 0 ), netcode );
            pcb->SetHighLightNet( netcode );
        }
        else
        {
            // Just pick the first one for area calculation
            netcode = *pcb->GetHighLightNetCodes().begin();
        }

        pcb->HighLightON();

        std::vector<BOARD_ITEM*> netItems;
        auto merge_area =
                [this, netcode, &bbox, &netItems]( BOARD_CONNECTED_ITEM* aItem )
                {
                    if( aItem->GetNetCode() == netcode )
                    {
                        EnsurePcbItemLayersVisible( this, aItem );
                        bbox.Merge( aItem->GetBoundingBox() );
                        netItems.push_back( aItem );
                    }
                };

        for( ZONE* zone : pcb->Zones() )
            merge_area( zone );

        for( PCB_TRACK* track : pcb->Tracks() )
            merge_area( track );

        for( FOOTPRINT* fp : pcb->Footprints() )
        {
            for( PAD* p : fp->Pads() )
                merge_area( p );
        }

        ActivatePcbLayerForJump( this, ResolvePreferredPcbActiveLayer( pcb, netItems ) );
    }
    else
    {
        renderSettings->SetHighlight( false );
    }

    if( bbox.GetWidth() != 0 || bbox.GetHeight() != 0 )
    {
        if( crossProbingSettings.center_on_items )
        {
            if( crossProbingSettings.zoom_to_fit )
                GetToolManager()->GetTool<PCB_SELECTION_TOOL>()->ZoomFitCrossProbeBBox( PadPcbZoomBox( bbox ) );

            FocusOnLocation( bbox.Centre() );
        }

        lixteen::wb::LixteenTriggerTargetBeacon( this, bbox );
    }

    EmitLixteenPcbLinkContext( this );
    view->UpdateAllLayersColor();

    if( EDA_3D_VIEWER_FRAME* v3d = Get3DViewerFrame() )
    {
        if( pcb && pcb->IsHighLightNetON() && !pcb->GetHighLightNetCodes().empty() )
        {
            std::vector<int> netCodes( pcb->GetHighLightNetCodes().begin(),
                                       pcb->GetHighLightNetCodes().end() );
            int topPads = 0;
            int botPads = 0;
            for( const FOOTPRINT* fp : pcb->Footprints() )
            {
                if( !fp )
                    continue;
                for( const PAD* p : fp->Pads() )
                {
                    if( !p || std::find( netCodes.begin(), netCodes.end(), p->GetNetCode() ) == netCodes.end() )
                        continue;
                    if( p->IsOnLayer( B_Cu ) && !p->IsOnLayer( F_Cu ) )
                        ++botPads;
                    else if( p->IsOnLayer( F_Cu ) && !p->IsOnLayer( B_Cu ) )
                        ++topPads;
                }
            }
            const bool flipBottom = ( botPads > 0 && topPads == 0 ) || ( botPads > topPads );
            v3d->SyncCrossProbeHighlight( {}, netCodes, flipBottom );
        }
        else
        {
            v3d->ClearCrossProbeHighlight();
        }
    }

    // Ensure the display is refreshed, because in some installs the refresh is done only
    // when the gal canvas has the focus, and that is not the case when crossprobing from
    // Eeschema:
    GetCanvas()->Refresh();
}


std::string FormatProbeItem( BOARD_ITEM* aItem )
{
    if( !aItem )
        return "$CLEAR: \"HIGHLIGHTED\""; // message to clear highlight state

    switch( aItem->Type() )
    {
    case PCB_FOOTPRINT_T:
    {
        FOOTPRINT* footprint = static_cast<FOOTPRINT*>( aItem );
        return fmt::format( "$PART: \"{}\"", TO_UTF8( footprint->GetReference() ) );
    }

    case PCB_PAD_T:
    {
        PAD*       pad = static_cast<PAD*>( aItem );
        FOOTPRINT* footprint = pad->GetParentFootprint();

        return fmt::format( "$PART: \"{}\" $PAD: \"{}\"",
                            TO_UTF8( footprint->GetReference() ),
                            TO_UTF8( pad->GetNumber() ) );
    }

    case PCB_FIELD_T:
    {
        PCB_FIELD*  field = static_cast<PCB_FIELD*>( aItem );
        FOOTPRINT*  footprint = field->GetParentFootprint();
        const char* text_key;

        /* This can't be a switch since the break need to pull out
         * from the outer switch! */
        if( field->IsReference() )
            text_key = "$REF:";
        else if( field->IsValue() )
            text_key = "$VAL:";
        else
            break;

        return fmt::format( "$PART: \"{}\" {} \"{}\"",
                            TO_UTF8( footprint->GetReference() ),
                            text_key,
                            TO_UTF8( field->GetText() ) );
    }

    default:
        break;
    }

    return "";
}


namespace
{
std::unordered_set<const PCB_EDIT_FRAME*>& LixteenPcbCrossSelectFrames()
{
    static std::unordered_set<const PCB_EDIT_FRAME*> s_frames;
    return s_frames;
}
}  // namespace

template <typename ItemContainer>
void collectItemsForSyncParts( ItemContainer& aItems, std::set<wxString>& parts )
{
    for( EDA_ITEM* item : aItems )
    {
        switch( item->Type() )
        {
        case PCB_GROUP_T:
        {
            PCB_GROUP* group = static_cast<PCB_GROUP*>( item );

            collectItemsForSyncParts( group->GetItems(), parts );
            break;
        }
        case PCB_FOOTPRINT_T:
        {
            FOOTPRINT* footprint = static_cast<FOOTPRINT*>( item );
            wxString   ref = footprint->GetReference();

            parts.emplace( wxT( "F" ) + EscapeString( ref, CTX_IPC ) );
            break;
        }

        case PCB_PAD_T:
        {
            PAD*      pad = static_cast<PAD*>( item );
            wxString  ref = pad->GetParentFootprint()->GetReference();

            parts.emplace( wxT( "P" ) + EscapeString( ref, CTX_IPC ) + wxT( "/" )
                           + EscapeString( pad->GetNumber(), CTX_IPC ) );
            break;
        }

        default: break;
        }
    }
}


void PCB_EDIT_FRAME::SendSelectItemsToSch( const std::deque<EDA_ITEM*>& aItems,
                                           EDA_ITEM* aFocusItem, bool aForce )
{
    std::string command = "$SELECT: ";

    if( aFocusItem )
    {
        std::deque<EDA_ITEM*> focusItems = { aFocusItem };
        std::set<wxString>    focusParts;
        collectItemsForSyncParts( focusItems, focusParts );

        if( focusParts.size() > 0 )
        {
            command += "1,";
            command += *focusParts.begin();
            command += ",";
        }
        else
        {
            command += "0,";
        }
    }
    else
    {
        command += "0,";
    }

    std::set<wxString> parts;
    collectItemsForSyncParts( aItems, parts );

    BOARD*                  board = GetBoard();
    int                     netCode = 0;
    auto checkNet = [&]( EDA_ITEM* aItem )
    {
        if( !aItem || netCode > 0 )
            return;

        switch( aItem->Type() )
        {
        case PCB_TRACE_T:
        case PCB_ARC_T:
        case PCB_VIA_T:
        case PCB_ZONE_T:
        case PCB_PAD_T:
            if( BOARD_CONNECTED_ITEM* bci = dynamic_cast<BOARD_CONNECTED_ITEM*>( aItem ) )
            {
                if( bci->GetNetCode() > 0 )
                    netCode = bci->GetNetCode();
            }
            break;

        default:
            break;
        }
    };

    checkNet( aFocusItem );

    for( EDA_ITEM* item : aItems )
        checkNet( item );

    if( !parts.empty() )
    {
        for( const wxString& part : parts )
        {
            command += part;
            command += ",";
        }

        command.pop_back();

        if( Kiface().IsSingle() )
            SendCommand( MSG_TO_SCH, command );
        else
            Kiway().ExpressMail( FRAME_SCH, aForce ? MAIL_SELECTION_FORCE : MAIL_SELECTION, command,
                                 this );

        LixteenPcbCrossSelectFrames().insert( this );
    }
    else if( !m_ProbingSchToPcb && LixteenPcbCrossSelectFrames().erase( this ) > 0 )
    {
        // Real-time bidirectional deselect sync: clearing PCB selection immediately clears
        // the linked schematic highlight/selection as well.
        std::string clearSelectCmd = "$CLEAR_SELECT:";
        if( Kiface().IsSingle() )
            SendCommand( MSG_TO_SCH, clearSelectCmd );
        else
            Kiway().ExpressMail( FRAME_SCH, MAIL_SELECTION, clearSelectCmd, this );
    }

    KIGFX::VIEW*            view = m_toolManager ? m_toolManager->GetView() : nullptr;
    KIGFX::RENDER_SETTINGS* renderSettings = ( view && view->GetPainter() )
                                                     ? view->GetPainter()->GetSettings()
                                                     : nullptr;

    if( netCode > 0 && board && GetPcbNewSettings()->m_CrossProbing.auto_highlight )
    {
        if( NETINFO_ITEM* netinfo = board->FindNet( netCode ) )
        {
            if( !netinfo->GetNetname().IsEmpty() )
            {
                if( renderSettings )
                    renderSettings->SetHighlight( true, netCode );

                board->SetHighLightNet( netCode );
                board->HighLightON();
                LixteenAutoHighlightedPcbFrames().insert( this );

                if( view )
                    view->UpdateAllLayersColor();

                if( GetCanvas() )
                    GetCanvas()->Refresh();

                SendCrossProbeNetName( netinfo->GetNetname() );
            }
        }
    }
    else if( aItems.empty() && LixteenAutoHighlightedPcbFrames().erase( this ) > 0 && board )
    {
        if( renderSettings && renderSettings->IsHighlightEnabled() )
            renderSettings->SetHighlight( false );

        if( board->IsHighLightNetON() )
            board->ResetNetHighLight();

        if( view )
            view->UpdateAllLayersColor();

        if( GetCanvas() )
            GetCanvas()->Refresh();

        SendCrossProbeNetName( wxEmptyString );
    }

    // Mirror 2D PCB selection into live 3D Viewer if open
    {
        std::vector<BOARD_ITEM*> sel3dItems;
        if( auto* fi = dynamic_cast<BOARD_ITEM*>( aFocusItem ) )
            sel3dItems.push_back( fi );
        for( EDA_ITEM* raw : aItems )
        {
            if( auto* bi = dynamic_cast<BOARD_ITEM*>( raw ) )
                sel3dItems.push_back( bi );
        }
        std::vector<int> extraNets;
        if( netCode > 0 && board && GetPcbNewSettings()->m_CrossProbing.auto_highlight )
            extraNets.push_back( netCode );
        Sync3DViewerFromPcbItems( this, sel3dItems, extraNets, true );
    }

    EmitLixteenPcbLinkContext( this );
}


void PCB_EDIT_FRAME::SendCrossProbeNetName( const wxString& aNetName )
{
    std::string packet = lixteen::contracts::EncodeNetMail( TO_UTF8( aNetName ) );

    if( !packet.empty() )
    {
        if( Kiface().IsSingle() )
        {
            SendCommand( MSG_TO_SCH, packet );
        }
        else
        {
            // Typically ExpressMail is going to be s-expression packets, but since
            // we have existing interpreter of the cross probe packet on the other
            // side in place, we use that here.
            Kiway().ExpressMail( FRAME_SCH, MAIL_CROSS_PROBE, packet, this );
        }
    }
}


void PCB_EDIT_FRAME::SendCrossProbeItem( BOARD_ITEM* aSyncItem )
{
    std::string packet = FormatProbeItem( aSyncItem );

    if( !packet.empty() )
    {
        if( Kiface().IsSingle() )
        {
            SendCommand( MSG_TO_SCH, packet );
        }
        else
        {
            // Typically ExpressMail is going to be s-expression packets, but since
            // we have existing interpreter of the cross probe packet on the other
            // side in place, we use that here.
            Kiway().ExpressMail( FRAME_SCH, MAIL_CROSS_PROBE, packet, this );
        }
    }
}


std::vector<BOARD_ITEM*> PCB_EDIT_FRAME::FindItemsFromSyncSelection( std::string syncStr )
{
    wxArrayString syncArray = wxStringTokenize( syncStr, "," );

    std::vector<std::pair<int, BOARD_ITEM*>> orderPairs;

    for( FOOTPRINT* footprint : GetBoard()->Footprints() )
    {
        if( footprint == nullptr )
            continue;

        wxString fpSheetPath = footprint->GetPath().AsString().BeforeLast( '/' );
        wxString fpUUID = footprint->m_Uuid.AsString();

        if( fpSheetPath.IsEmpty() )
            fpSheetPath += '/';

        if( fpUUID.empty() )
            continue;

        wxString fpRefEscaped = EscapeString( footprint->GetReference(), CTX_IPC );

        for( unsigned index = 0; index < syncArray.size(); ++index )
        {
            wxString syncEntry = syncArray[index];

            if( syncEntry.empty() )
                continue;

            wxString syncData = syncEntry.substr( 1 );

            switch( syncEntry.GetChar( 0 ).GetValue() )
            {
            case 'S': // Select sheet with subsheets: S<Sheet path>
                if( fpSheetPath.StartsWith( syncData ) )
                {
                    orderPairs.emplace_back( index, footprint );
                }
                break;
            case 'F': // Select footprint: F<Reference>
                if( syncData == fpRefEscaped )
                {
                    orderPairs.emplace_back( index, footprint );
                }
                break;
            case 'P': // Select pad: P<Footprint reference>/<Pad number>
            {
                if( syncData.StartsWith( fpRefEscaped ) )
                {
                    wxString selectPadNumberEscaped =
                            syncData.substr( fpRefEscaped.size() + 1 ); // Skips the slash

                    wxString selectPadNumber = UnescapeString( selectPadNumberEscaped );

                    for( PAD* pad : footprint->Pads() )
                    {
                        if( selectPadNumber == pad->GetNumber() )
                        {
                            orderPairs.emplace_back( index, pad );
                        }
                    }
                }
                break;
            }
            default: break;
            }
        }
    }

    std::sort(
            orderPairs.begin(), orderPairs.end(),
            []( const std::pair<int, BOARD_ITEM*>& a, const std::pair<int, BOARD_ITEM*>& b ) -> bool
            {
                return a.first < b.first;
            } );

    std::vector<BOARD_ITEM*> items;
    items.reserve( orderPairs.size() );

    for( const std::pair<int, BOARD_ITEM*>& pair : orderPairs )
        items.push_back( pair.second );

    return items;
}


void PCB_EDIT_FRAME::KiwayMailIn( KIWAY_MAIL_EVENT& mail )
{
    std::string& payload = mail.GetPayload();

    switch( mail.Command() )
    {
    case MAIL_PCB_GET_NETLIST:
    {
        NETLIST          netlist;
        STRING_FORMATTER sf;

        for( FOOTPRINT* footprint : GetBoard()->Footprints() )
        {
            if( footprint->GetAttributes() & FP_BOARD_ONLY )
                continue; // Don't add board-only footprints to the netlist

            COMPONENT* component = new COMPONENT( footprint->GetFPID(), footprint->GetReference(),
                                                  footprint->GetValue(), footprint->GetPath(), {} );

            for( PAD* pad : footprint->Pads() )
            {
                const wxString& netname = pad->GetShortNetname();

                if( !netname.IsEmpty() )
                {
                    component->AddNet( pad->GetNumber(), netname, pad->GetPinFunction(),
                                       pad->GetPinType() );
                }
            }

            nlohmann::ordered_map<wxString, wxString> fields;

            for( PCB_FIELD* field : footprint->GetFields() )
            {
                wxCHECK2( field, continue );

                fields[field->GetCanonicalName()] = field->GetText();
            }

            component->SetFields( fields );

            // Add DNP, Exclude from BOM, and Exclude from Position Files properties
            std::map<wxString, wxString> properties;

            if( footprint->GetAttributes() & FP_DNP )
                properties.emplace( "dnp", "" );

            if( footprint->GetAttributes() & FP_EXCLUDE_FROM_BOM )
                properties.emplace( "exclude_from_bom", "" );

            if( footprint->GetAttributes() & FP_EXCLUDE_FROM_POS_FILES )
                properties.emplace( "exclude_from_pos_files", "" );

            component->SetProperties( properties );

            netlist.AddComponent( component );
        }

        netlist.Format( "pcb_netlist", &sf, 0, CTL_OMIT_FILTERS );
        payload = sf.GetString();
        break;
    }

    case MAIL_PCB_UPDATE_LINKS:
        try
        {
            NETLIST netlist;
            FetchNetlistFromSchematic( netlist, wxEmptyString );

            BOARD_NETLIST_UPDATER updater( this, GetBoard() );
            updater.SetLookupByTimestamp( false );
            updater.SetDeleteUnusedFootprints( false );
            updater.SetReplaceFootprints( false );
            updater.SetTransferGroups( false );
            updater.UpdateNetlist( netlist );

            bool dummy;
            OnNetlistChanged( updater, &dummy );
        }
        catch( const IO_ERROR& )
        {
            assert( false ); // should never happen
            return;
        }

        break;

    case MAIL_ADD_LOCAL_LIB:
    {
        std::stringstream ss( payload );
        std::string       file;

        LIBRARY_MANAGER&              manager = Pgm().GetLibraryManager();
        FOOTPRINT_LIBRARY_ADAPTER*    adapter = PROJECT_PCB::FootprintLibAdapter( &Prj() );
        std::optional<LIBRARY_TABLE*> optTable = manager.Table( LIBRARY_TABLE_TYPE::FOOTPRINT,
                                                                LIBRARY_TABLE_SCOPE::PROJECT );

        wxCHECK_RET( optTable.has_value(), "Could not load footprint lib table." );
        LIBRARY_TABLE* table = optTable.value();

        wxString projectPath = Prj().GetProjectPath();

        // First line of payload is the source project directory.
        std::string srcProjDir;
        std::getline( ss, srcProjDir, '\n' );

        wxString              srcProjectPath = wxString::FromUTF8( srcProjDir );
        std::vector<wxString> toLoad;

        while( std::getline( ss, file, '\n' ) )
        {
            if( file.empty() )
                continue;

            wxFileName             fn( wxString::FromUTF8( file ) );
            PCB_IO_MGR::PCB_FILE_T type = PCB_IO_MGR::GuessPluginTypeFromLibPath( fn.GetFullPath() );

            if( type == PCB_IO_MGR::FILE_TYPE_NONE )
            {
                wxLogTrace( "KIWAY", "Unknown file type: %s", fn.GetFullPath() );
                continue;
            }

            // Only libraries that live under the source project are relocated; a plain path
            // prefix would also match a sibling directory sharing the project name's stem.
            wxFileName relFn( fn );
            bool       isProjectLocal =
                    !srcProjectPath.IsEmpty() && relFn.MakeRelativeTo( srcProjectPath )
                    && !relFn.IsAbsolute()
                    && !relFn.GetFullPath().StartsWith( wxS( ".." ) );

            wxString libTableUri;

            if( isProjectLocal )
            {
                // Copy a project-local library into the KiCad project directory and reference it
                // with a project-relative path so the fp-lib-table stays portable.
                if( !fn.FileExists() )
                    continue;

                wxFileName projectFn( projectPath, fn.GetFullName() );

                if( fn.GetFullPath() != projectFn.GetFullPath() && !projectFn.FileExists()
                    && !wxCopyFile( fn.GetFullPath(), projectFn.GetFullPath(), false ) )
                {
                    wxLogError( _( "Error copying footprint library '%s'." ), fn.GetFullPath() );
                    continue;
                }

                libTableUri = wxS( "${KIPRJMOD}/" ) + fn.GetFullName();
            }
            else
            {
                // External library referenced by absolute path. Preserve the original path.
                libTableUri = fn.GetFullPath();
            }

            if( !table->HasRow( fn.GetName() ) )
            {
                LIBRARY_TABLE_ROW& row = table->InsertRow();
                row.SetNickname( fn.GetName() );
                row.SetURI( libTableUri );
                row.SetType( PCB_IO_MGR::ShowType( type ) );
                toLoad.emplace_back( fn.GetName() );
            }
        }

        if( !toLoad.empty() )
        {
            bool success = true;

            table->Save().map_error(
                        [&]( const LIBRARY_ERROR& aError )
                        {
                            wxLogError( wxT( "Error saving project library table:\n\n" ) + aError.message );
                            success = false;
                        } );

            if( success )
            {
                manager.AbortAsyncLoads();
                manager.LoadProjectTables( { LIBRARY_TABLE_TYPE::FOOTPRINT } );

                for( const wxString& nick : toLoad )
                    adapter->LoadOne( nick );
            }
        }

        Kiway().ExpressMail( FRAME_CVPCB, MAIL_RELOAD_LIB, payload );
        Kiway().ExpressMail( FRAME_FOOTPRINT_EDITOR, MAIL_RELOAD_LIB, payload );
        Kiway().ExpressMail( FRAME_FOOTPRINT_VIEWER, MAIL_RELOAD_LIB, payload );

        break;
    }

    case MAIL_CROSS_PROBE:
        ExecuteRemoteCommand( payload.c_str() );
        break;


    case MAIL_SELECTION:
        if( !GetPcbNewSettings()->m_CrossProbing.on_selection )
            break;

        KI_FALLTHROUGH;

    case MAIL_SELECTION_FORCE:
    {
        if( payload == "$CLEAR_SELECT:" )
        {
            LixteenPcbCrossSelectFrames().erase( this );
            m_ProbingSchToPcb = true;
            if( GetToolManager() )
                GetToolManager()->RunAction( ACTIONS::selectionClear, true );
            lixteen::wb::LixteenStopTargetBeacon( this, false );
            Sync3DViewerFromPcbItems( this, {}, {}, false );
            if( GetCanvas() )
                GetCanvas()->Refresh();
            m_ProbingSchToPcb = false;
            EmitLixteenPcbLinkContext( this );
            break;
        }

        // $SELECT: <mode 0 - only footprints, 1 - with connections>,<spec1>,<spec2>,<spec3>
        std::string prefix = "$SELECT: ";

        if( !payload.compare( 0, prefix.size(), prefix ) )
        {
            std::string del = ",";
            std::string paramStr = payload.substr( prefix.size() );
            size_t      modeEnd = paramStr.find( del );
            bool        selectConnections = false;

            try
            {
                if( std::stoi( paramStr.substr( 0, modeEnd ) ) == 1 )
                    selectConnections = true;
            }
            catch( std::invalid_argument& )
            {
                wxFAIL;
            }

            std::vector<BOARD_ITEM*> items =
                    FindItemsFromSyncSelection( paramStr.substr( modeEnd + 1 ) );

            m_ProbingSchToPcb = true; // recursion guard

            if( !items.empty() )
            {
                for( BOARD_ITEM* bi : items )
                    EnsurePcbItemLayersVisible( this, bi );

                ActivatePcbLayerForJump( this, ResolvePreferredPcbActiveLayer( GetBoard(), items ) );
            }

            if( selectConnections )
                GetToolManager()->RunAction( PCB_ACTIONS::syncSelectionWithNets, &items );
            else
                GetToolManager()->RunAction( PCB_ACTIONS::syncSelection, &items );

            // Update 3D viewer highlighting and automatically flip board to target side if needed
            Update3DView( false, GetPcbNewSettings()->m_Display.m_Live3DRefresh );
            Sync3DViewerFromPcbItems( this, items, {}, true );

            m_ProbingSchToPcb = false;

            if( !items.empty() )
                LixteenPcbCrossSelectFrames().insert( this );
            else
                LixteenPcbCrossSelectFrames().erase( this );

            if( GetPcbNewSettings()->m_CrossProbing.flash_selection )
            {
                wxLogTrace( traceCrossProbeFlash, "MAIL_SELECTION(_FORCE) PCB: flash enabled, items=%zu", items.size() );
                if( items.empty() )
                {
                    wxLogTrace( traceCrossProbeFlash, "MAIL_SELECTION(_FORCE) PCB: nothing to flash" );
                }
                else
                {
                    std::vector<BOARD_ITEM*> boardItems;
                    std::copy( items.begin(), items.end(), std::back_inserter( boardItems ) );
                    StartCrossProbeFlash( boardItems );
                }
            }
            else
            {
                wxLogTrace( traceCrossProbeFlash, "MAIL_SELECTION(_FORCE) PCB: flash disabled" );
            }

            if( !items.empty() )
            {
                BOX2I beaconBox;
                bool  hasBox = false;

                for( BOARD_ITEM* bi : items )
                {
                    if( !bi )
                        continue;

                    EnsurePcbItemLayersVisible( this, bi );
                    const BOX2I b = ComputePcbTightFocusBBox( bi );

                    if( !hasBox )
                    {
                        beaconBox = b;
                        hasBox    = true;
                    }
                    else
                    {
                        beaconBox.Merge( b );
                    }
                }

                if( hasBox )
                {
                    ClearNeedsInitialZoomFit();
                    lixteen::wb::LixteenTriggerTargetBeacon( this, beaconBox );
                }
            }

            EmitLixteenPcbLinkContext( this );
        }

        break;
    }

    case MAIL_PCB_UPDATE:
        m_toolManager->RunAction( ACTIONS::updatePcbFromSchematic );
        break;

    case MAIL_IMPORT_FILE:
    {
        // Extract file format type and path (plugin type, path and properties keys, values separated with \n)
        std::stringstream ss( payload );
        char              delim = '\n';

        std::string formatStr;
        wxCHECK( std::getline( ss, formatStr, delim ), /* void */ );

        std::string fnameStr;
        wxCHECK( std::getline( ss, fnameStr, delim ), /* void */ );
        wxASSERT( !fnameStr.empty() );

        int importFormat;

        try
        {
            importFormat = std::stoi( formatStr );
        }
        catch( std::invalid_argument& )
        {
            wxFAIL;
            importFormat = -1;
        }

        std::map<std::string, UTF8> props;

        std::string key, value;
        do
        {
            if( !std::getline( ss, key, delim ) )
                break;

            if( !std::getline( ss, value, delim ) )
                break;

            props.emplace( key, value );

        } while( true );

        bool ok = false;

        if( importFormat >= 0 )
            ok = importFile( fnameStr, importFormat, props.empty() ? nullptr : &props );

        if( props.count( "lixteen_managed_import" ) )
        {
            std::vector<lixteen::workbench::DiagnosticEntry> entries = LixteenGetLastPcbImportDiagnostics();
            if( !ok && entries.empty() )
            {
                lixteen::workbench::DiagnosticEntry err;
                err.source          = lixteen::workbench::DiagnosticSource::Import;
                err.severity        = lixteen::workbench::DiagnosticSeverity::Error;
                err.code            = "import_pcb_failed";
                err.title           = "PCB import failed";
                err.detail          = "importFile returned false for: " + fnameStr;
                err.target.document = lixteen::workbench::DocumentKind::Pcb;
                entries.push_back( std::move( err ) );
            }
            payload = ( ok ? "OK\n" : "ERR\n" ) + lixteen::workbench::SerializeEntriesPayload( entries );
            LixteenClearLastPcbImportDiagnostics();
        }

        break;
    }

    case MAIL_RELOAD_PLUGINS:
        GetToolManager()->RunAction( ACTIONS::pluginsReload );
        break;

    case MAIL_PCB_SAVE:
        if( SavePcbFile( Prj().AbsolutePath( GetBoard()->GetFileName() ) ) )
            payload = "success";

        break;

    case MAIL_RELOAD_LIB:
    {
        m_designBlocksPane->RefreshLibs();

        // Show any footprint library load errors in the status bar
        if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
        {
            FOOTPRINT_LIBRARY_ADAPTER* adapter = PROJECT_PCB::FootprintLibAdapter( &Prj() );
            wxString errors = adapter->GetLibraryLoadErrors();

            if( !errors.IsEmpty() )
                statusBar->AddWarningMessages( "load", errors );
        }

        break;
    }

    case MAIL_LIXTEEN_RUN_CHECK:
        lixteenHandleRunCheckMail( payload );
        break;

    case MAIL_LIXTEEN_FOCUS_ITEM:
    {
        auto   target = lixteen::workbench::DeserializeFocusTargetPayload( payload );
        BOARD* board  = GetBoard();

        if( !target || !board )
        {
            payload.clear();
            break;
        }

        BOARD_ITEM* item    = nullptr;
        BOARD_ITEM* auxItem = nullptr;

        if( !target->item_uuid.empty() )
            item = board->ResolveItem( KIID( target->item_uuid ), true );

        if( !target->aux_item_uuid.empty() )
            auxItem = board->ResolveItem( KIID( target->aux_item_uuid ), true );

        if( item == DELETED_BOARD_ITEM::GetInstance() )
            item = nullptr;
        if( auxItem == DELETED_BOARD_ITEM::GetInstance() )
            auxItem = nullptr;
        if( !item && auxItem )
        {
            item    = auxItem;
            auxItem = nullptr;
        }

        PCB_LAYER_ID layer = UNDEFINED_LAYER;

        if( target->layer_id >= 0 && target->layer_id < PCB_LAYER_ID_COUNT )
            layer = static_cast<PCB_LAYER_ID>( target->layer_id );
        else if( item && item->GetLayerSet().any() )
            layer = item->GetLayerSet().Seq().front();

        if( layer > UNDEFINED_LAYER && layer < PCB_LAYER_ID_COUNT )
        {
            if( !board->GetVisibleLayers().test( layer ) && GetAppearancePanel() )
                GetAppearancePanel()->SetLayerVisible( layer, true );

            if( board->GetVisibleLayers().test( layer ) )
                SetActiveLayer( layer );
        }

        const bool     hasExactPos = ( target->pos_x_iu != 0 || target->pos_y_iu != 0 );
        const VECTOR2I exactPt( static_cast<int>( target->pos_x_iu ),
                                static_cast<int>( target->pos_y_iu ) );

        PCB_SELECTION_TOOL* selTool =
                m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr;

        if( item )
        {
            EnsurePcbItemLayersVisible( this, item );
            if( auxItem )
                EnsurePcbItemLayersVisible( this, auxItem );

            if( selTool )
            {
                selTool->ClearSelection( true );
                selTool->AddItemToSel( item, false );
                if( auxItem && auxItem != item )
                    selTool->AddItemToSel( auxItem, false );
            }

            ClearNeedsInitialZoomFit();

            BOX2I focusBox = ComputePcbTightFocusBBox( item );
            if( auxItem && auxItem != item )
                focusBox.Merge( ComputePcbTightFocusBBox( auxItem ) );

            // When a precise DRC violation coordinate is available (e.g. pad-to-hole clearance),
            // clamp zoom tightly around the exact violation point so the engineer sees the exact gap!
            const int maxSpanIU = pcbIUScale.mmToIU( 16.0 );
            if( hasExactPos && ( focusBox.GetWidth() > maxSpanIU || focusBox.GetHeight() > maxSpanIU ) )
            {
                focusBox = BOX2I( exactPt, VECTOR2I( 0, 0 ) );
                focusBox.Inflate( pcbIUScale.mmToIU( 2.2 ), pcbIUScale.mmToIU( 2.2 ) );
            }
            else if( hasExactPos )
            {
                focusBox.Merge( exactPt );
            }

            if( selTool )
                selTool->ZoomFitCrossProbeBBox( PadPcbZoomBox( focusBox ) );

            if( hasExactPos )
                FocusOnLocation( exactPt, true );
            else
                FocusOnItem( item, layer, true );

            BOX2I beaconBox = focusBox;
            if( hasExactPos )
            {
                beaconBox = BOX2I( exactPt, VECTOR2I( 0, 0 ) );
                beaconBox.Inflate( pcbIUScale.mmToIU( 1.2 ), pcbIUScale.mmToIU( 1.2 ) );
            }
            lixteen::wb::LixteenTriggerTargetBeacon( this, beaconBox );
        }
        else
        {
            ClearNeedsInitialZoomFit();
            BOX2I focusBox( exactPt, VECTOR2I( 0, 0 ) );
            focusBox.Inflate( pcbIUScale.mmToIU( 2.2 ), pcbIUScale.mmToIU( 2.2 ) );
            if( selTool )
                selTool->ZoomFitCrossProbeBBox( PadPcbZoomBox( focusBox ) );
            FocusOnLocation( exactPt, true );
            BOX2I beaconBox( exactPt, VECTOR2I( 0, 0 ) );
            beaconBox.Inflate( pcbIUScale.mmToIU( 1.2 ), pcbIUScale.mmToIU( 1.2 ) );
            lixteen::wb::LixteenTriggerTargetBeacon( this, beaconBox );
        }

        EmitLixteenPcbLinkContext( this );

        if( GetCanvas() )
            GetCanvas()->Refresh();

        payload = "ok";
        break;
    }

    // many many others.
    default:
        ;
    }
}

