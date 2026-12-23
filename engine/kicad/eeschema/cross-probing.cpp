/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2019 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright (C) 2011 Wayne Stambaugh <stambaughw@gmail.com>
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
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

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
#include "dialogs/dialog_schematic_setup.h"
#include <wx/timer.h>
#include <cmath>
#include <filesystem>
#include <set>
#include <unordered_map>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

const std::vector<lixteen::workbench::DiagnosticEntry>& LixteenGetLastSchImportDiagnostics();
void LixteenClearLastSchImportDiagnostics();


#include "lixteen/sch_mail_shared.h"
using namespace lixteen::sch_mail;


SCH_ITEM* SCH_EDITOR_CONTROL::FindSymbolAndItem( const wxString* aPath, const wxString* aReference,
                                                 bool aSearchHierarchy, SCH_SEARCH_T aSearchType,
                                                 const wxString& aSearchText )
{
    SCH_SHEET_PATH* sheetWithSymbolFound = nullptr;
    SCH_SYMBOL*     symbol = nullptr;
    SCH_PIN*        pin = nullptr;
    SCH_SHEET_LIST  sheetList;
    SCH_ITEM*       foundItem = nullptr;

    if( !aSearchHierarchy )
        sheetList.push_back( m_frame->GetCurrentSheet() );
    else
        sheetList = m_frame->Schematic().Hierarchy();

    for( SCH_SHEET_PATH& sheet : sheetList )
    {
        SCH_SCREEN* screen = sheet.LastScreen();

        for( EDA_ITEM* item : screen->Items().OfType( SCH_SYMBOL_T ) )
        {
            SCH_SYMBOL* candidate = static_cast<SCH_SYMBOL*>( item );

            // Search by path if specified, otherwise search by reference
            bool found = false;

            if( aPath )
            {
                wxString path = sheet.PathAsString() + candidate->m_Uuid.AsString();
                found = ( *aPath == path );
            }
            else
            {
                found = ( aReference && aReference->CmpNoCase( candidate->GetRef( &sheet ) ) == 0 );
            }

            if( found )
            {
                symbol = candidate;
                sheetWithSymbolFound = &sheet;

                if( aSearchType == HIGHLIGHT_PIN )
                {
                    pin = symbol->GetPin( aSearchText );

                    // Ensure we have found the right unit in case of multi-units symbol
                    if( pin )
                    {
                        int unit = pin->GetLibPin()->GetUnit();

                        if( unit != 0 && unit != symbol->GetUnit() )
                        {
                            pin = nullptr;
                            continue;
                        }

                        // Get pin position in true schematic coordinate
                        foundItem = pin;
                        break;
                    }
                }
                else
                {
                    foundItem = symbol;
                    break;
                }
            }
        }

        if( foundItem )
            break;
    }

    CROSS_PROBING_SETTINGS& crossProbingSettings = m_frame->eeconfig()->m_CrossProbing;

    if( symbol )
    {
        if( *sheetWithSymbolFound != m_frame->GetCurrentSheet() )
        {
            m_frame->GetToolManager()->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet,
                                                                   sheetWithSymbolFound );
        }

        if( crossProbingSettings.center_on_items )
        {
            if( crossProbingSettings.zoom_to_fit )
            {
                BOX2I bbox = symbol->GetBodyAndPinsBoundingBox();

                m_toolMgr->GetTool<SCH_SELECTION_TOOL>()->ZoomFitCrossProbeBBox( bbox );
            }

            if( pin )
                m_frame->FocusOnItem( pin );
            else
                m_frame->FocusOnItem( symbol );

            if( foundItem )
            {
                const BOX2I fb = ( foundItem->Type() == SCH_SYMBOL_T )
                                         ? static_cast<SCH_SYMBOL*>( foundItem )->GetBodyAndPinsBoundingBox()
                                         : foundItem->GetBoundingBox();
                lixteen::wb::LixteenTriggerTargetBeacon( m_frame, fb );
            }
            else if( pin )
                lixteen::wb::LixteenTriggerTargetBeacon( m_frame, pin->GetBoundingBox() );
            else if( symbol )
                lixteen::wb::LixteenTriggerTargetBeacon( m_frame, symbol->GetBodyAndPinsBoundingBox() );
        }
    }

    /* Print diag */
    wxString msg;
    wxString displayRef;

    if( aReference )
        displayRef = *aReference;
    else if( aPath )
        displayRef = *aPath;

    if( symbol )
    {
        if( aSearchType == HIGHLIGHT_PIN )
        {
            if( foundItem )
                msg.Printf( _( "%s pin %s found" ), displayRef, aSearchText );
            else
                msg.Printf( _( "%s found but pin %s not found" ), displayRef, aSearchText );
        }
        else
        {
            msg.Printf( _( "%s found" ), displayRef );
        }
    }
    else
    {
        msg.Printf( _( "%s not found" ), displayRef );
    }

    m_frame->SetStatusText( msg );
    m_frame->GetCanvas()->Refresh();

    return foundItem;
}


/* Execute a remote command sent via a socket on port KICAD_PCB_PORT_SERVICE_NUMBER
 *
 * Commands are:
 *
 * $PART: "reference"                  Put cursor on symbol.
 * $PART: "reference" $REF: "ref"      Put cursor on symbol reference.
 * $PART: "reference" $VAL: "value"    Put cursor on symbol value.
 * $PART: "reference" $PAD: "pin name" Put cursor on the symbol pin.
 * $NET: "netname"                     Highlight a specified net
 * $CLEAR: "HIGHLIGHTED"               Clear symbols highlight
 *
 * $CONFIG     Show the Manage Symbol Libraries dialog
 * $ERC        Show the ERC dialog
 */
void SCH_EDIT_FRAME::ExecuteRemoteCommand( const char* cmdline )
{
    // A remote command can arrive over the cross-probe socket before tools are registered
    // or after the tool manager has been torn down while the frame is closing.
    if( !m_toolManager )
        return;

    SCH_EDITOR_CONTROL* editor = m_toolManager->GetTool<SCH_EDITOR_CONTROL>();

    if( !editor )
        return;

    char line[1024];

    strncpy( line, cmdline, sizeof( line ) - 1 );
    line[ sizeof( line ) - 1 ] = '\0';

    char* idcmd = strtok( line, " \n\r" );
    char* text  = strtok( nullptr, "\"\n\r" );

    if( idcmd == nullptr )
        return;

    CROSS_PROBING_SETTINGS& crossProbingSettings = eeconfig()->m_CrossProbing;

    if( strcmp( idcmd, "$CONFIG" ) == 0 )
    {
        GetToolManager()->RunAction( ACTIONS::showSymbolLibTable );
        return;
    }
    else if( strcmp( idcmd, "$ERC" ) == 0 )
    {
        GetToolManager()->RunAction( SCH_ACTIONS::runERC );
        return;
    }
    else if( std::string_view( idcmd ) == lixteen::contracts::kMailPrefixAltNet )
    {
        const wxString netName = text ? From_UTF8( text ) : wxString();

        if( !netName.IsEmpty() )
            EmitLixteenSchLinkContext( this, "alt_net_jump", SchUtf8( netName ) );

        return;
    }
    else if( std::string_view( idcmd ) == lixteen::contracts::kMailPrefixNet )
    {
        if( !crossProbingSettings.auto_highlight )
            return;

        const auto decodedNet = lixteen::contracts::DecodeNetMail( cmdline );
        wxString netName = decodedNet ? From_UTF8( *decodedNet )
                                      : ( text ? From_UTF8( text ) : wxString() );

        if( netName.IsEmpty() )
        {
            m_highlightedConn = wxEmptyString;
            GetToolManager()->RunAction( SCH_ACTIONS::updateNetHighlighting );
            RefreshNetNavigator();
            lixteen::wb::LixteenStopTargetBeacon( this, false );
            EmitLixteenSchLinkContext( this );
            return;
        }

        const auto hits = CollectSchNetSheetHits( this, netName );
        const std::string curPathStr = SchUtf8( GetCurrentSheet().PathAsString() );
        bool onCurSheet = false;

        for( const auto& h : hits )
        {
            if( h.sheet_path_str == curPathStr )
            {
                onCurSheet = true;
                break;
            }
        }

        if( !onCurSheet && !hits.empty() )
        {
            SCH_SHEET_PATH targetSheet = hits.front().sheet_path;
            GetToolManager()->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &targetSheet );
        }

        if( auto sg = Schematic().ConnectionGraph()->FindSubgraphByName( netName, GetCurrentSheet() ) )
            m_highlightedConn = sg->GetNetName().IsEmpty() ? netName : sg->GetNetName();
        else if( auto sgAny = Schematic().ConnectionGraph()->FindFirstSubgraphByName( netName ) )
            m_highlightedConn = sgAny->GetNetName().IsEmpty() ? netName : sgAny->GetNetName();
        else
            m_highlightedConn = netName;

        SetHighlightedConnection( m_highlightedConn );
        GetToolManager()->RunAction( SCH_ACTIONS::updateNetHighlighting );
        RefreshNetNavigator();

        const BOX2I focusBox = ComputeFocusBoxOnSheet( this, m_highlightedConn, hits );

        if( crossProbingSettings.center_on_items && focusBox.GetWidth() >= 0 && focusBox.GetHeight() >= 0
            && ( focusBox.GetWidth() > 0 || focusBox.GetHeight() > 0 || !hits.empty() ) )
        {
            if( SCH_SELECTION_TOOL* selTool = GetToolManager()->GetTool<SCH_SELECTION_TOOL>() )
                selTool->ZoomFitCrossProbeBBox( PadSchZoomBox( focusBox ) );

            FocusOnLocation( focusBox.Centre(), true );
        }

        if( !hits.empty() )
            lixteen::wb::LixteenTriggerTargetBeacon( this, focusBox );

        EmitLixteenSchLinkContext( this );
        SetStatusText( _( "Highlighted net:" ) + wxS( " " ) + UnescapeString( netName ) );
        return;
    }
    else if( strcmp( idcmd, "$CLEAR:" ) == 0 )
    {
        // Cross-probing is now done through selection so we no longer need a clear command
        return;
    }

    if( !crossProbingSettings.on_selection )
        return;

    if( text == nullptr )
        return;

    if( strcmp( idcmd, "$PART:" ) != 0 )
        return;

    wxString part_ref = From_UTF8( text );

    /* look for a complement */
    idcmd = strtok( nullptr, " \n\r" );

    if( idcmd == nullptr )    // Highlight symbol only (from CvPcb or Pcbnew)
    {
        // Highlight symbol part_ref, or clear Highlight, if part_ref is not existing
        editor->FindSymbolAndItem( nullptr, &part_ref, true, HIGHLIGHT_SYMBOL, wxEmptyString );
        return;
    }

    text = strtok( nullptr, "\"\n\r" );

    if( text == nullptr )
        return;

    wxString msg = From_UTF8( text );

    if( strcmp( idcmd, "$REF:" ) == 0 )
    {
        // Highlighting the reference itself isn't actually that useful, and it's harder to
        // see.  Highlight the parent and display the message.
        editor->FindSymbolAndItem( nullptr, &part_ref, true, HIGHLIGHT_SYMBOL, msg );
    }
    else if( strcmp( idcmd, "$VAL:" ) == 0 )
    {
        // Highlighting the value itself isn't actually that useful, and it's harder to see.
        // Highlight the parent and display the message.
        editor->FindSymbolAndItem( nullptr, &part_ref, true, HIGHLIGHT_SYMBOL, msg );
    }
    else if( strcmp( idcmd, "$PAD:" ) == 0 )
    {
        editor->FindSymbolAndItem( nullptr, &part_ref, true, HIGHLIGHT_PIN, msg );
    }
    else
    {
        editor->FindSymbolAndItem( nullptr, &part_ref, true, HIGHLIGHT_SYMBOL, wxEmptyString );
    }
}


namespace
{
std::unordered_set<const SCH_EDIT_FRAME*>& LixteenSchCrossSelectFrames()
{
    static std::unordered_set<const SCH_EDIT_FRAME*> s_frames;
    return s_frames;
}
}  // namespace

void SCH_EDIT_FRAME::SendSelectItemsToPcb( const std::vector<EDA_ITEM*>& aItems, bool aForce )
{
    std::vector<wxString> parts;

    for( EDA_ITEM* item : aItems )
    {
        if( !item )
            continue;

        switch( item->Type() )
        {
        case SCH_SYMBOL_T:
        {
            SCH_SYMBOL* symbol = static_cast<SCH_SYMBOL*>( item );
            wxString    ref    = symbol->GetField( FIELD_T::REFERENCE )->GetText();

            if( !symbol->IsPower() && !ref.StartsWith( wxS( "#" ) ) )
                parts.push_back( wxT( "F" ) + EscapeString( ref, CTX_IPC ) );
            break;
        }

        case SCH_FIELD_T:
        {
            if( SCH_SYMBOL* symbol = dynamic_cast<SCH_SYMBOL*>( item->GetParent() ) )
            {
                wxString ref = symbol->GetRef( &GetCurrentSheet(), false );

                if( !symbol->IsPower() && !ref.StartsWith( wxS( "#" ) ) )
                    parts.push_back( wxT( "F" ) + EscapeString( ref, CTX_IPC ) );
            }
            break;
        }

        case SCH_SHEET_T:
        {
            // For cross probing, we need the full path of the sheet, because
            // we search by the footprint path prefix in the PCB editor
            wxString full_path = GetCurrentSheet().PathAsString() + item->m_Uuid.AsString();

            parts.push_back( wxT( "S" ) + full_path );
            break;
        }

        case SCH_PIN_T:
        {
            SCH_PIN* pin    = static_cast<SCH_PIN*>( item );
            SYMBOL*  symbol = pin->GetParentSymbol();
            wxString ref    = symbol->GetRef( &GetCurrentSheet(), false );

            parts.push_back( wxT( "P" ) + EscapeString( ref, CTX_IPC ) + wxT( "/" )
                             + EscapeString( pin->GetShownNumber(), CTX_IPC ) );
            break;
        }

        default:
            break;
        }
    }

    auto dispatchSelect = [&]()
    {
        if( parts.empty() )
        {
            if( !m_syncingPcbToSchSelection && LixteenSchCrossSelectFrames().erase( this ) > 0 )
            {
                std::string clearSelectCmd = "$CLEAR_SELECT:";
                if( Kiface().IsSingle() )
                    SendCommand( MSG_TO_PCB, clearSelectCmd );
                else
                    Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_SELECTION, clearSelectCmd, this );
            }
            return;
        }

        std::string command = "$SELECT: 0,";

        for( const wxString& part : parts )
        {
            command += part;
            command += ",";
        }

        command.pop_back();

        if( Kiface().IsSingle() )
            SendCommand( MSG_TO_PCB, command );
        else
            Kiway().ExpressMail( FRAME_PCB_EDITOR, aForce ? MAIL_SELECTION_FORCE : MAIL_SELECTION,
                                 command, this );

        LixteenSchCrossSelectFrames().insert( this );
    };

    dispatchSelect();

    // Sync wire / label / net selection to PCB 3D Viewer via lightweight $NET3D without
    // overriding manual net highlighting or forcing 2D PCB viewport jumps (M8.1 rule).
    if( parts.empty() )
    {
        std::vector<wxString> probeNets;
        std::unordered_set<std::string> seenNets;
        const SCH_SHEET_PATH sheetPath = GetCurrentSheet();

        for( EDA_ITEM* item : aItems )
        {
            if( !item )
                continue;

            wxString netName;
            if( const SCH_ITEM* schItem = dynamic_cast<const SCH_ITEM*>( item ) )
            {
                if( const SCH_CONNECTION* conn = schItem->Connection( &sheetPath ) )
                    netName = conn->Name();
            }

            if( netName.IsEmpty() )
            {
                if( const SCH_LABEL_BASE* lbl = dynamic_cast<const SCH_LABEL_BASE*>( item ) )
                    netName = lbl->GetShownText( false );
            }

            if( !netName.IsEmpty() )
            {
                const std::string key = SchUtf8( netName );
                if( seenNets.insert( key ).second )
                    probeNets.push_back( netName );
            }
        }

        std::string pkt;
        if( !probeNets.empty() )
        {
            wxString joined;
            for( size_t i = 0; i < probeNets.size(); ++i )
            {
                if( i > 0 )
                    joined << wxS( "," );
                joined << probeNets[i];
            }
            pkt = lixteen::contracts::EncodeNet3DMail( TO_UTF8( joined ) );
        }
        else if( aItems.empty() )
        {
            const wxString curHl = GetHighlightedConnection();
            if( !curHl.IsEmpty() )
                pkt = lixteen::contracts::EncodeNet3DMail( TO_UTF8( curHl ) );
            else
                pkt = lixteen::contracts::EncodeClear3DMail();
        }

        if( !pkt.empty() )
        {
            if( Kiface().IsSingle() )
                SendCommand( MSG_TO_PCB, pkt );
            else
                Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_CROSS_PROBE, pkt, this );
        }
    }

    // Lixteen M8.1: Do not auto-highlight a net or push cross-sheet net state on plain click;
    // explicit net highlight / cross-probe remains under Alt+Click, toolbar highlight, and Global Net Finder.
    if( aItems.empty() && LixteenAutoHighlightedSchFrames().erase( this ) > 0 )
    {
        if( !GetHighlightedConnection().IsEmpty() )
        {
            SetHighlightedConnection( wxEmptyString );

            if( GetToolManager() )
                GetToolManager()->RunAction( SCH_ACTIONS::updateNetHighlighting );

            RefreshNetNavigator();
        }

        SendCrossProbeClearHighlight();
    }

    EmitLixteenSchLinkContext( this );
}


void SCH_EDIT_FRAME::SendCrossProbeNetName( const wxString& aNetName )
{
    // The command is a keyword followed by a quoted string.

    std::string packet = lixteen::contracts::EncodeNetMail( TO_UTF8( aNetName ) );

    if( !packet.empty() )
    {
        if( Kiface().IsSingle() )
        {
            SendCommand( MSG_TO_PCB, packet );
        }
        else
        {
            // Typically ExpressMail is going to be s-expression packets, but since
            // we have existing interpreter of the cross probe packet on the other
            // side in place, we use that here.
            Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_CROSS_PROBE, packet, this );
        }
    }
}


void SCH_EDIT_FRAME::SetCrossProbeConnection( const SCH_CONNECTION* aConnection )
{
    if( !aConnection )
    {
        SendCrossProbeClearHighlight();
        return;
    }

    if( aConnection->IsNet() )
    {
        SendCrossProbeNetName( aConnection->Name() );
        return;
    }

    if( aConnection->Members().empty() )
        return;

    auto all_members = aConnection->AllMembers();

    wxString nets = all_members[0]->Name();

    if( all_members.size() == 1 )
    {
        SendCrossProbeNetName( nets );
        return;
    }

    // TODO: This could be replaced by just sending the bus name once we have bus contents
    // included as part of the netlist sent from Eeschema to Pcbnew (and thus Pcbnew can
    // natively keep track of bus membership)

    for( size_t i = 1; i < all_members.size(); i++ )
        nets << "," << all_members[i]->Name();

    std::string packet = fmt::format( "$NETS: \"{}\"", TO_UTF8( nets ) );

    if( !packet.empty() )
    {
        if( Kiface().IsSingle() )
            SendCommand( MSG_TO_PCB, packet );
        else
        {
            // Typically ExpressMail is going to be s-expression packets, but since
            // we have existing interpreter of the cross probe packet on the other
            // side in place, we use that here.
            Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_CROSS_PROBE, packet, this );
        }
    }
}


void SCH_EDIT_FRAME::SendCrossProbeClearHighlight()
{
    std::string packet = "$CLEAR\n";

    if( Kiface().IsSingle() )
    {
        SendCommand( MSG_TO_PCB, packet );
    }
    else
    {
        // Typically ExpressMail is going to be s-expression packets, but since
        // we have existing interpreter of the cross probe packet on the other
        // side in place, we use that here.
        Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_CROSS_PROBE, packet, this );
    }
}


bool findSymbolsAndPins(
        const SCH_SHEET_LIST& aSchematicSheetList, const SCH_SHEET_PATH& aSheetPath,
        std::unordered_map<wxString, std::vector<SCH_REFERENCE>>&             aSyncSymMap,
        std::unordered_map<wxString, std::unordered_map<wxString, SCH_PIN*>>& aSyncPinMap,
        bool                                                                  aRecursive = false )
{
    if( aRecursive )
    {
        // Iterate over children
        for( const SCH_SHEET_PATH& candidate : aSchematicSheetList )
        {
            if( candidate == aSheetPath || !candidate.IsContainedWithin( aSheetPath ) )
                continue;

            findSymbolsAndPins( aSchematicSheetList, candidate, aSyncSymMap, aSyncPinMap,
                                aRecursive );
        }
    }

    SCH_REFERENCE_LIST references;

    aSheetPath.GetSymbols( references, SYMBOL_FILTER_NON_POWER, true );

    for( unsigned ii = 0; ii < references.GetCount(); ii++ )
    {
        SCH_REFERENCE& schRef = references[ii];

        if( schRef.IsSplitNeeded() )
            schRef.Split();

        SCH_SYMBOL* symbol = schRef.GetSymbol();
        wxString    refNum = schRef.GetRefNumber();
        wxString    fullRef = schRef.GetRef() + refNum;

        // Skip power symbols
        if( fullRef.StartsWith( wxS( "#" ) ) )
            continue;

        // Unannotated symbols are not supported
        if( refNum.compare( wxS( "?" ) ) == 0 )
            continue;

        // Look for whole footprint
        auto symMatchIt = aSyncSymMap.find( fullRef );

        if( symMatchIt != aSyncSymMap.end() )
        {
            symMatchIt->second.emplace_back( schRef );

            // Whole footprint was selected, no need to select pins
            continue;
        }

        // Look for pins
        auto symPinMatchIt = aSyncPinMap.find( fullRef );

        if( symPinMatchIt != aSyncPinMap.end() )
        {
            std::unordered_map<wxString, SCH_PIN*>& pinMap = symPinMatchIt->second;
            std::vector<SCH_PIN*>                   pinsOnSheet = symbol->GetPins( &aSheetPath );

            for( SCH_PIN* pin : pinsOnSheet )
            {
                int pinUnit = pin->GetLibPin()->GetUnit();

                if( pinUnit > 0 && pinUnit != schRef.GetUnit() )
                    continue;

                auto pinIt = pinMap.find( pin->GetNumber() );

                if( pinIt != pinMap.end() )
                    pinIt->second = pin;
            }
        }
    }

    return false;
}


bool sheetContainsOnlyWantedItems(
        const SCH_SHEET_LIST& aSchematicSheetList, const SCH_SHEET_PATH& aSheetPath,
        std::unordered_map<wxString, std::vector<SCH_REFERENCE>>&             aSyncSymMap,
        std::unordered_map<wxString, std::unordered_map<wxString, SCH_PIN*>>& aSyncPinMap,
        std::unordered_map<SCH_SHEET_PATH, bool>&                             aCache )
{
    auto cacheIt = aCache.find( aSheetPath );

    if( cacheIt != aCache.end() )
        return cacheIt->second;

    // Iterate over children
    for( const SCH_SHEET_PATH& candidate : aSchematicSheetList )
    {
        if( candidate == aSheetPath || !candidate.IsContainedWithin( aSheetPath ) )
            continue;

        bool childRet = sheetContainsOnlyWantedItems( aSchematicSheetList, candidate, aSyncSymMap,
                                                      aSyncPinMap, aCache );

        if( !childRet )
        {
            aCache.emplace( aSheetPath, false );
            return false;
        }
    }

    SCH_REFERENCE_LIST references;
    aSheetPath.GetSymbols( references, SYMBOL_FILTER_NON_POWER, true );

    if( references.GetCount() == 0 )    // Empty sheet, obviously do not contain wanted items
    {
        aCache.emplace( aSheetPath, false );
        return false;
    }

    for( unsigned ii = 0; ii < references.GetCount(); ii++ )
    {
        SCH_REFERENCE& schRef = references[ii];

        if( schRef.IsSplitNeeded() )
            schRef.Split();

        wxString refNum = schRef.GetRefNumber();
        wxString fullRef = schRef.GetRef() + refNum;

        // Skip power symbols
        if( fullRef.StartsWith( wxS( "#" ) ) )
            continue;

        // Unannotated symbols are not supported
        if( refNum.compare( wxS( "?" ) ) == 0 )
            continue;

        if( aSyncSymMap.find( fullRef ) == aSyncSymMap.end() )
        {
            aCache.emplace( aSheetPath, false );
            return false; // Some symbol is not wanted.
        }

        if( aSyncPinMap.find( fullRef ) != aSyncPinMap.end() )
        {
            aCache.emplace( aSheetPath, false );
            return false; // Looking for specific pins, so can't be mapped
        }
    }

    aCache.emplace( aSheetPath, true );
    return true;
}


std::optional<std::tuple<SCH_SHEET_PATH, SCH_ITEM*, std::vector<SCH_ITEM*>>>
findItemsFromSyncSelection( const SCHEMATIC& aSchematic, const std::string aSyncStr,
                            bool aFocusOnFirst )
{
    wxArrayString syncArray = wxStringTokenize( aSyncStr, wxS( "," ) );

    std::unordered_map<wxString, std::vector<SCH_REFERENCE>>             syncSymMap;
    std::unordered_map<wxString, std::unordered_map<wxString, SCH_PIN*>> syncPinMap;
    std::unordered_map<SCH_SHEET_PATH, double>                           symScores;
    std::unordered_map<SCH_SHEET_PATH, bool>                             fullyWantedCache;

    std::optional<wxString>                                    focusSymbol;
    std::optional<std::pair<wxString, wxString>>               focusPin;
    std::unordered_map<SCH_SHEET_PATH, std::vector<SCH_ITEM*>> focusItemResults;

    const SCH_SHEET_LIST allSheetsList = aSchematic.Hierarchy();

    // In orderedSheets, the current sheet comes first.
    std::vector<SCH_SHEET_PATH> orderedSheets;
    orderedSheets.reserve( allSheetsList.size() );
    orderedSheets.push_back( aSchematic.CurrentSheet() );

    for( const SCH_SHEET_PATH& sheetPath : allSheetsList )
    {
        if( sheetPath != aSchematic.CurrentSheet() )
            orderedSheets.push_back( sheetPath );
    }

    // Init sync maps from the sync string
    for( size_t i = 0; i < syncArray.size(); i++ )
    {
        wxString syncEntry = syncArray[i];

        if( syncEntry.empty() )
            continue;

        wxString syncData = syncEntry.substr( 1 );

        switch( syncEntry.GetChar( 0 ).GetValue() )
        {
        case 'F': // Select by footprint: F<Reference>
        {
            wxString symRef = UnescapeString( syncData );

            if( aFocusOnFirst && ( i == 0 ) )
                focusSymbol = symRef;

            syncSymMap[symRef] = std::vector<SCH_REFERENCE>();
            break;
        }

        case 'P': // Select by pad: P<Footprint reference>/<Pad number>
        {
            wxString symRef = UnescapeString( syncData.BeforeFirst( '/' ) );
            wxString padNum = UnescapeString( syncData.AfterFirst( '/' ) );

            if( aFocusOnFirst && ( i == 0 ) )
                focusPin = std::make_pair( symRef, padNum );

            syncPinMap[symRef][padNum] = nullptr;
            break;
        }

        default:
            break;
        }
    }

    // Lambda definitions
    auto flattenSyncMaps =
            [&syncSymMap, &syncPinMap]() -> std::vector<SCH_ITEM*>
            {
                std::vector<SCH_ITEM*> allVec;

                for( const auto& [symRef, symbols] : syncSymMap )
                {
                    for( const SCH_REFERENCE& ref : symbols )
                        allVec.push_back( ref.GetSymbol() );
                }

                for( const auto& [symRef, pinMap] : syncPinMap )
                {
                    for( const auto& [padNum, pin] : pinMap )
                    {
                        if( pin )
                            allVec.push_back( pin );
                    }
                }

                return allVec;
            };

    auto clearSyncMaps =
            [&syncSymMap, &syncPinMap]()
            {
                for( auto& [symRef, symbols] : syncSymMap )
                    symbols.clear();

                for( auto& [reference, pins] : syncPinMap )
                {
                    for( auto& [number, pin] : pins )
                        pin = nullptr;
                }
            };

    auto syncMapsValuesEmpty =
            [&syncSymMap, &syncPinMap]() -> bool
            {
                for( const auto& [symRef, symbols] : syncSymMap )
                {
                    if( symbols.size() > 0 )
                        return false;
                }

                for( const auto& [symRef, pins] : syncPinMap )
                {
                    for( const auto& [padNum, pin] : pins )
                    {
                        if( pin )
                            return false;
                    }
                }

                return true;
            };

    auto checkFocusItems =
            [&]( const SCH_SHEET_PATH& aSheet )
            {
                if( focusSymbol )
                {
                    auto findIt = syncSymMap.find( *focusSymbol );

                    if( findIt != syncSymMap.end() )
                    {
                        if( findIt->second.size() > 0 )
                            focusItemResults[aSheet].push_back( findIt->second.front().GetSymbol() );
                    }
                }
                else if( focusPin )
                {
                    auto findIt = syncPinMap.find( focusPin->first );

                    if( findIt != syncPinMap.end() )
                    {
                        if( findIt->second[focusPin->second] )
                            focusItemResults[aSheet].push_back( findIt->second[focusPin->second] );
                    }
                }
            };

    auto makeRetForSheet =
            [&]( const SCH_SHEET_PATH& aSheet, SCH_ITEM* aFocusItem )
            {
                clearSyncMaps();

                // Fill sync maps
                findSymbolsAndPins( allSheetsList, aSheet, syncSymMap, syncPinMap );
                std::vector<SCH_ITEM*> itemsVector = flattenSyncMaps();

                // Add fully wanted sheets to vector
                for( SCH_ITEM* item : aSheet.LastScreen()->Items().OfType( SCH_SHEET_T ) )
                {
                    KIID_PATH kiidPath = aSheet.Path();
                    kiidPath.push_back( item->m_Uuid );

                    std::optional<SCH_SHEET_PATH> subsheetPath =
                            allSheetsList.GetSheetPathByKIIDPath( kiidPath );

                    if( !subsheetPath )
                        continue;

                    if( sheetContainsOnlyWantedItems( allSheetsList, *subsheetPath, syncSymMap,
                                                      syncPinMap, fullyWantedCache ) )
                    {
                        itemsVector.push_back( item );
                    }
                }

                return std::make_tuple( aSheet, aFocusItem, itemsVector );
            };

    if( aFocusOnFirst )
    {
        for( const SCH_SHEET_PATH& sheetPath : orderedSheets )
        {
            clearSyncMaps();

            findSymbolsAndPins( allSheetsList, sheetPath, syncSymMap, syncPinMap );

            checkFocusItems( sheetPath );
        }

        if( focusItemResults.size() > 0 )
        {
            for( const SCH_SHEET_PATH& sheetPath : orderedSheets )
            {
                const std::vector<SCH_ITEM*>& items = focusItemResults[sheetPath];

                if( !items.empty() )
                    return makeRetForSheet( sheetPath, items.front() );
            }
        }
    }
    else
    {
        for( const SCH_SHEET_PATH& sheetPath : orderedSheets )
        {
            clearSyncMaps();

            findSymbolsAndPins( allSheetsList, sheetPath, syncSymMap, syncPinMap );

            if( !syncMapsValuesEmpty() )
            {
                // Something found on sheet
                return makeRetForSheet( sheetPath, nullptr );
            }
        }
    }

    return std::nullopt;
}


void SCH_EDIT_FRAME::KiwayMailIn( KIWAY_MAIL_EVENT& mail )
{
    std::string& payload = mail.GetPayload();

    switch( mail.Command() )
    {
    case MAIL_ADD_LOCAL_LIB:
    {
        std::stringstream ss( payload );
        std::string       file;

        LIBRARY_MANAGER&              manager = Pgm().GetLibraryManager();
        SYMBOL_LIBRARY_ADAPTER*       adapter = PROJECT_SCH::SymbolLibAdapter( &Prj() );
        std::optional<LIBRARY_TABLE*> optTable = manager.Table( LIBRARY_TABLE_TYPE::SYMBOL,
                                                                LIBRARY_TABLE_SCOPE::PROJECT );

        wxCHECK_RET( optTable.has_value(), "Could not load symbol lib table." );
        LIBRARY_TABLE* table = optTable.value();

        wxString projectPath = Prj().GetProjectPath();

        // First line of payload is the source project directory.
        std::string srcProjDir;
        std::getline( ss, srcProjDir, '\n' );

        std::vector<wxString> toLoad;

        while( std::getline( ss, file, '\n' ) )
        {
            if( file.empty() )
                continue;

            wxString decodedFile = wxString::FromUTF8( file );
            if( decodedFile.IsEmpty() )
                decodedFile = wxString( file );

            wxFileName             fn( decodedFile );
            IO_RELEASER<SCH_IO>    pi;
            SCH_IO_MGR::SCH_FILE_T type = SCH_IO_MGR::GuessPluginTypeFromLibPath( fn.GetFullPath() );

            if( type == SCH_IO_MGR::SCH_FILE_UNKNOWN )
            {
                wxLogTrace( "KIWAY", "Unknown file type: %s", fn.GetFullPath() );
                continue;
            }

            pi.reset( SCH_IO_MGR::FindPlugin( type ) );

            wxString decodedSrcDir = wxString::FromUTF8( srcProjDir );
            if( decodedSrcDir.IsEmpty() && !srcProjDir.empty() )
                decodedSrcDir = wxString( srcProjDir );

            wxString libTableUri;
            bool     isProjectLocal = fn.GetFullPath().StartsWith( decodedSrcDir );

            if( isProjectLocal )
            {
                // Project-local library: copy into the KiCad project directory and use a
                // project-relative path so the sym-lib-table stays portable.
                if( !fn.FileExists() )
                    continue;

                wxFileName projectFn( projectPath, fn.GetFullName() );

                if( fn.GetFullPath() != projectFn.GetFullPath() && !projectFn.FileExists() )
                    wxCopyFile( fn.GetFullPath(), projectFn.GetFullPath() );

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
                row.SetType( SCH_IO_MGR::ShowType( type ) );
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
                manager.LoadProjectTables( { LIBRARY_TABLE_TYPE::SYMBOL } );

                std::ranges::for_each( toLoad,
                                       [adapter]( const wxString& aNick )
                                       {
                                           adapter->LoadOne( aNick );
                                       } );
            }
        }

        Kiway().ExpressMail( FRAME_CVPCB, MAIL_RELOAD_LIB, payload );
        Kiway().ExpressMail( FRAME_SCH_SYMBOL_EDITOR, MAIL_RELOAD_LIB, payload );
        Kiway().ExpressMail( FRAME_SCH_VIEWER, MAIL_RELOAD_LIB, payload );

        break;
    }

    case MAIL_CROSS_PROBE:
        ExecuteRemoteCommand( payload.c_str() );
        break;

    case MAIL_SELECTION:
        if( !eeconfig()->m_CrossProbing.on_selection )
            break;

        KI_FALLTHROUGH;

    case MAIL_SELECTION_FORCE:
    {
        if( payload == "$CLEAR_SELECT:" )
        {
            LixteenSchCrossSelectFrames().erase( this );
            m_syncingPcbToSchSelection = true;
            if( GetToolManager() )
                GetToolManager()->RunAction( ACTIONS::selectionClear, true );
            lixteen::wb::LixteenStopTargetBeacon( this, false );
            if( GetCanvas() )
                GetCanvas()->Refresh();
            m_syncingPcbToSchSelection = false;
            EmitLixteenSchLinkContext( this );
            break;
        }

        // $SELECT: 0,<spec1>,<spec2>,<spec3>
        // Try to select specified items.

        // $SELECT: 1,<spec1>,<spec2>,<spec3>
        // Select and focus on <spec1> item, select other specified items that are on the
        // same sheet.

        std::string prefix = "$SELECT: ";

        std::string paramStr = payload.substr( prefix.size() );

        // Empty/broken command: we need at least 2 chars for sync string.
        if( paramStr.size() < 2 )
            break;

        std::string syncStr = paramStr.substr( 2 );

        bool focusOnFirst = ( paramStr[0] == '1' );

        std::optional<std::tuple<SCH_SHEET_PATH, SCH_ITEM*, std::vector<SCH_ITEM*>>> findRet =
                findItemsFromSyncSelection( Schematic(), syncStr, focusOnFirst );

        if( findRet )
        {
            auto& [sheetPath, focusItem, items] = *findRet;

            m_syncingPcbToSchSelection = true; // recursion guard

            GetToolManager()->GetTool<SCH_SELECTION_TOOL>()->SyncSelection( sheetPath, focusItem,
                                                                            items );

            m_syncingPcbToSchSelection = false;

            if( !items.empty() )
                LixteenSchCrossSelectFrames().insert( this );
            else
                LixteenSchCrossSelectFrames().erase( this );

            if( eeconfig()->m_CrossProbing.flash_selection )
            {
                wxLogTrace( traceCrossProbeFlash, "MAIL_SELECTION(_FORCE): flash enabled, items=%zu", items.size() );
                if( items.empty() )
                {
                    wxLogTrace( traceCrossProbeFlash, "MAIL_SELECTION(_FORCE): nothing to flash" );
                }
                else
                {
                    std::vector<SCH_ITEM*> itemPtrs;
                    std::copy( items.begin(), items.end(), std::back_inserter( itemPtrs ) );

                    StartCrossProbeFlash( itemPtrs );
                }
            }
            else
            {
                wxLogTrace( traceCrossProbeFlash, "MAIL_SELECTION(_FORCE): flash disabled" );
            }

            if( !items.empty() )
            {
                auto itemFocusBox = []( SCH_ITEM* aIt ) -> BOX2I
                {
                    if( aIt && aIt->Type() == SCH_SYMBOL_T )
                        return static_cast<SCH_SYMBOL*>( aIt )->GetBodyAndPinsBoundingBox();
                    return aIt ? aIt->GetBoundingBox() : BOX2I();
                };

                BOX2I beaconBox = itemFocusBox( items.front() );

                for( size_t bi = 1; bi < items.size(); ++bi )
                    beaconBox.Merge( itemFocusBox( items[bi] ) );

                lixteen::wb::LixteenTriggerTargetBeacon( this, beaconBox );
            }

            EmitLixteenSchLinkContext( this );
        }

        break;
    }

    case MAIL_SCH_GET_NETLIST:
    {
        if( !payload.empty() )
        {
            wxString annotationMessage( payload );

            // Ensure schematic is OK for netlist creation (especially that it is fully annotated):
            if( !ReadyToNetlist( annotationMessage ) )
                return;
        }
        else
        {
            Schematic().Hierarchy().AnnotatePowerSymbols();
        }

        if( ADVANCED_CFG::GetCfg().m_IncrementalConnectivity )
            RecalculateConnections( nullptr, GLOBAL_CLEANUP );

        NETLIST_EXPORTER_KICAD exporter( &Schematic() );
        STRING_FORMATTER formatter;

        exporter.Format( &formatter, GNL_ALL | GNL_OPT_KICAD );

        payload = formatter.GetString();
        break;
    }

    case MAIL_SCH_GET_ITEM:
    {
        KIID           uuid( payload );
        SCH_SHEET_PATH path;

        if( SCH_ITEM* item = m_schematic->ResolveItem( uuid, &path, true ) )
        {
            if( item->Type() == SCH_SHEET_T )
                payload = static_cast<SCH_SHEET*>( item )->GetShownName( false );
            else if( item->Type() == SCH_SYMBOL_T )
                payload = static_cast<SCH_SYMBOL*>( item )->GetRef( &path, true );
            else
                payload = item->GetFriendlyName();
        }

        break;
    }

    case MAIL_ASSIGN_FOOTPRINTS:
        try
        {
            SCH_EDITOR_CONTROL* controlTool = m_toolManager->GetTool<SCH_EDITOR_CONTROL>();
            controlTool->AssignFootprints( payload );
        }
        catch( const IO_ERROR& )
        {
        }
        break;

    case MAIL_SCH_REFRESH:
    {
        TestDanglingEnds();

        GetCanvas()->GetView()->UpdateAllItems( KIGFX::ALL );
        GetCanvas()->Refresh();
        break;
    }

    case MAIL_IMPORT_FILE:
    {
        // Extract file format type and path (plugin type, path and properties keys, values
        // separated with \n)
        std::stringstream ss( payload );
        char              delim = '\n';

        std::string formatStr;
        wxCHECK( std::getline( ss, formatStr, delim ), /* void */ );

        std::string fnameStr;
        wxCHECK( std::getline( ss, fnameStr, delim ), /* void */ );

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

        do
        {
            std::string key, value;

            if( !std::getline( ss, key, delim ) )
                break;

            std::getline( ss, value, delim ); // We may want an empty string as value

            props.emplace( key, value );

        } while( true );

        bool ok = false;

        if( importFormat >= 0 )
            ok = importFile( fnameStr, importFormat, props.empty() ? nullptr : &props );

        if( props.count( "lixteen_managed_import" ) )
        {
            std::vector<lixteen::workbench::DiagnosticEntry> entries = LixteenGetLastSchImportDiagnostics();
            if( !ok && entries.empty() )
            {
                lixteen::workbench::DiagnosticEntry err;
                err.source          = lixteen::workbench::DiagnosticSource::Import;
                err.severity        = lixteen::workbench::DiagnosticSeverity::Error;
                err.code            = "import_sch_failed";
                err.title           = "Schematic import failed";
                err.detail          = "importFile returned false for: " + fnameStr;
                err.target.document = lixteen::workbench::DocumentKind::Schematic;
                entries.push_back( std::move( err ) );
            }
            payload = ( ok ? "OK\n" : "ERR\n" ) + lixteen::workbench::SerializeEntriesPayload( entries );
            LixteenClearLastSchImportDiagnostics();
        }

        break;
    }

    case MAIL_SCH_SAVE:
        if( SaveProject() )
            payload = "success";

        break;

    case MAIL_SCH_UPDATE:
        m_toolManager->RunAction( ACTIONS::updateSchematicFromPcb );
        break;

    case MAIL_RELOAD_LIB:
    {
        if( m_designBlocksPane && m_designBlocksPane->IsShown() )
        {
            m_designBlocksPane->RefreshLibs();
            SyncView();
        }

        SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &Prj() );

        // Live hot-reload embedded SCH_SCREEN::m_libSymbols and re-bind SCH_SYMBOL pins/geometry
        // immediately so edited pin names, orientations, and electrical types appear without
        // closing and reopening the schematic project.
        if( m_schematic && adapter )
        {
            std::string trimmedPayload = payload;
            while( !trimmedPayload.empty()
                   && std::isspace( static_cast<unsigned char>( trimmedPayload.front() ) ) )
            {
                trimmedPayload.erase( trimmedPayload.begin() );
            }
            while( !trimmedPayload.empty()
                   && std::isspace( static_cast<unsigned char>( trimmedPayload.back() ) ) )
            {
                trimmedPayload.pop_back();
            }

            wxString targetNick;
            bool     reloadAllReferenced = ( trimmedPayload.empty() || trimmedPayload == "*" );
            if( !reloadAllReferenced )
            {
                wxString rawWx = wxString::FromUTF8( trimmedPayload );
                if( rawWx.IsEmpty() )
                    rawWx = wxString( trimmedPayload );

                if( adapter->HasLibrary( rawWx ) )
                {
                    targetNick = rawWx;
                }
                else if( auto optRow = adapter->FindRowByURI( rawWx ); optRow && *optRow )
                {
                    targetNick = ( *optRow )->Nickname();
                }
                else
                {
                    wxFileName fn( rawWx );
                    if( !fn.GetName().IsEmpty() && adapter->HasLibrary( fn.GetName() ) )
                        targetNick = fn.GetName();
                }

                if( targetNick.IsEmpty() )
                    reloadAllReferenced = true;
            }

            adapter->AbortAsyncLoad();
            if( !targetNick.IsEmpty() )
            {
                adapter->ReloadLibraryEntry( targetNick, LIBRARY_TABLE_SCOPE::BOTH );
                (void) adapter->LoadLibraryEntry( targetNick );
            }

            std::set<SCH_SCREEN*> uniqueScreens;
            for( SCH_SHEET_PATH& sp : m_schematic->Hierarchy() )
            {
                if( SCH_SCREEN* scr = sp.LastScreen() )
                    uniqueScreens.insert( scr );
            }
            if( SCH_SCREEN* curScr = GetScreen() )
                uniqueScreens.insert( curScr );

            if( reloadAllReferenced )
            {
                std::set<wxString> usedNicks;
                for( SCH_SCREEN* scr : uniqueScreens )
                {
                    for( const auto& [key, libSymPtr] : scr->GetLibSymbols() )
                    {
                        (void) key;
                        if( libSymPtr && libSymPtr->GetLibId().IsValid() )
                            usedNicks.insert( libSymPtr->GetLibId().GetLibNickname().wx_str() );
                    }
                    for( SCH_ITEM* it : scr->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        auto* s = static_cast<SCH_SYMBOL*>( it );
                        if( s && s->GetLibId().IsValid() )
                            usedNicks.insert( s->GetLibId().GetLibNickname().wx_str() );
                    }
                }
                for( const wxString& nk : usedNicks )
                {
                    if( !nk.IsEmpty() && adapter->HasLibrary( nk ) )
                    {
                        adapter->ReloadLibraryEntry( nk, LIBRARY_TABLE_SCOPE::BOTH );
                        (void) adapter->LoadLibraryEntry( nk );
                    }
                }
            }

            bool                  updatedAnyScreen = false;
            std::set<SCH_SCREEN*> updatedScreens;
            for( SCH_SCREEN* scr : uniqueScreens )
            {
                std::vector<LIB_ID> candidateIds;
                std::set<wxString>  seenFormattedIds;
                auto                considerLibId = [&]( const LIB_ID& aLid )
                {
                    if( !aLid.IsValid() )
                        return;
                    const wxString nickWx = aLid.GetLibNickname().wx_str();
                    if( !reloadAllReferenced && nickWx != targetNick )
                        return;
                    const wxString fmt = aLid.Format().wx_str();
                    if( seenFormattedIds.insert( fmt ).second )
                        candidateIds.push_back( aLid );
                };

                for( const auto& [key, libSymPtr] : scr->GetLibSymbols() )
                {
                    (void) key;
                    if( libSymPtr )
                        considerLibId( libSymPtr->GetLibId() );
                }
                for( SCH_ITEM* it : scr->Items().OfType( SCH_SYMBOL_T ) )
                {
                    if( auto* s = static_cast<SCH_SYMBOL*>( it ) )
                        considerLibId( s->GetLibId() );
                }

                std::set<wxString> refreshedFormattedIds;
                for( const LIB_ID& lid : candidateIds )
                {
                    const wxString nickWx = lid.GetLibNickname().wx_str();
                    if( !adapter->HasLibrary( nickWx ) )
                        continue;
                    if( !adapter->IsLibraryLoaded( nickWx ) )
                        (void) adapter->LoadLibraryEntry( nickWx );

                    LIB_SYMBOL* freshSym = nullptr;
                    try
                    {
                        freshSym = adapter->LoadSymbol( lid );
                    }
                    catch( const IO_ERROR& )
                    {
                        freshSym = nullptr;
                    }
                    if( !freshSym )
                        continue;

                    std::unique_ptr<LIB_SYMBOL> flat = freshSym->Flatten();
                    if( !flat )
                        continue;

                    flat->SetParent();
                    flat->SetLibId( lid );
                    scr->AddLibSymbol( flat.release() );
                    refreshedFormattedIds.insert( lid.Format().wx_str() );
                }

                if( !refreshedFormattedIds.empty() )
                {
                    for( SCH_ITEM* it : scr->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        auto* s = static_cast<SCH_SYMBOL*>( it );
                        if( s && refreshedFormattedIds.count( s->GetLibId().Format().wx_str() ) > 0 )
                        {
                            if( !s->UseLibIdLookup() )
                                s->SetSchSymbolLibraryName( wxEmptyString );
                        }
                    }
                    scr->UpdateLocalLibSymbolLinks();
                    for( SCH_ITEM* it : scr->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        auto* s = static_cast<SCH_SYMBOL*>( it );
                        if( s && refreshedFormattedIds.count( s->GetLibId().Format().wx_str() ) > 0 )
                            s->UpdatePins();
                    }
                    scr->SetConnectivityDirty();
                    updatedScreens.insert( scr );
                    updatedAnyScreen = true;
                }
            }

            if( updatedAnyScreen )
            {
                RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                TestDanglingEnds();
                if( GetCanvas() )
                {
                    if( KIGFX::VIEW* view = GetCanvas()->GetView() )
                    {
                        if( SCH_SCREEN* curScr = GetScreen();
                            curScr && updatedScreens.count( curScr ) > 0 )
                        {
                            for( SCH_ITEM* it : curScr->Items().OfType( SCH_SYMBOL_T ) )
                                view->Update( it, KIGFX::ALL );
                        }
                        view->UpdateAllItems( KIGFX::ALL );
                    }
                    GetCanvas()->Refresh();
                }
                UpdateProperties();
                EmitLixteenSchLinkContext( this );
            }
        }

        // Show any symbol library load errors in the status bar
        if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
        {
            wxString errors = adapter ? adapter->GetLibraryLoadErrors() : wxString();

            if( !errors.IsEmpty() )
                statusBar->AddWarningMessages( "load", errors );
        }

        break;
    }

    case MAIL_SCH_NAVIGATE_TO_SHEET:
    {
        wxString targetStr = wxString::FromUTF8( payload );
        if( targetStr.IsEmpty() && !payload.empty() )
            targetStr = wxString( payload );

        const wxFileName targetFn( targetStr );

        for( SCH_SHEET_PATH& sheetPath : m_schematic->Hierarchy() )
        {
            SCH_SCREEN* screen = sheetPath.LastScreen();

            if( screen && wxFileName( screen->GetFileName() ).SameAs( targetFn ) )
            {
                if( sheetPath == GetCurrentSheet() )
                {
                    // Already on this sheet (common right after OpenProjectFiles on cross-project
                    // switch): avoid redundant changeSheet + HardRedraw, and ensure viewport is
                    // centered rather than left uninitialized at (0, 0).
                    KIGFX::VIEW* view = GetCanvas() ? GetCanvas()->GetView() : nullptr;
                    const bool   atOrigin = view && std::abs( view->GetCenter().x ) < 1.0
                                            && std::abs( view->GetCenter().y ) < 1.0;

                    if( ( !screen->IsZoomInitialized() || atOrigin )
                        && !lixteen::wb::LixteenIsTargetBeaconActive( this ) )
                    {
                        initScreenZoom();
                    }
                }
                else
                {
                    m_toolManager->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &sheetPath );
                }

                payload = "success";
                Raise();
                return;
            }
        }

        payload.clear();
        break;
    }

    case MAIL_LIXTEEN_RUN_CHECK:
    {
        auto wxToUtf8Local = []( const wxString& s ) -> std::string
        {
            const wxScopedCharBuffer u = s.ToUTF8();
            return u ? std::string( u.data(), u.length() ) : std::string();
        };

        auto resolveTargetMultiUnitSymbol =
                [&]( const nlohmann::json& aReq, SCH_SHEET_PATH& aOutSheet ) -> SCH_SYMBOL*
        {
            aOutSheet = GetCurrentSheet();
            if( !m_schematic )
                return nullptr;

            const std::string uuidStr = aReq.is_object() ? aReq.value( "uuid", std::string() ) : std::string();
            if( !uuidStr.empty() )
            {
                SCH_SHEET_PATH resolvedPath;
                if( SCH_ITEM* item = m_schematic->ResolveItem( KIID( uuidStr ), &resolvedPath, true ) )
                {
                    if( item->Type() == SCH_SYMBOL_T )
                    {
                        if( !resolvedPath.empty() )
                            aOutSheet = resolvedPath;
                        return static_cast<SCH_SYMBOL*>( item );
                    }
                }
            }

            if( SCH_SELECTION_TOOL* selTool =
                        m_toolManager ? m_toolManager->GetTool<SCH_SELECTION_TOOL>() : nullptr )
            {
                for( EDA_ITEM* it : selTool->GetSelection() )
                {
                    if( it && it->Type() == SCH_SYMBOL_T )
                        return static_cast<SCH_SYMBOL*>( it );
                    if( it && it->GetParent() && it->GetParent()->Type() == SCH_SYMBOL_T )
                        return static_cast<SCH_SYMBOL*>( it->GetParent() );
                }
            }
            return nullptr;
        };

        auto isPowerRailPinName = []( std::string aRawName ) -> bool
        {
            for( char& ch : aRawName )
                ch = static_cast<char>( std::toupper( static_cast<unsigned char>( ch ) ) );
            while( !aRawName.empty() && ( aRawName.front() == '~' || aRawName.front() == ' ' ) )
                aRawName.erase( aRawName.begin() );
            return aRawName == "VCC" || aRawName == "VDD" || aRawName == "VDDA" || aRawName == "VDDIO"
                   || aRawName == "VCCIO" || aRawName == "AVCC" || aRawName == "AVDD" || aRawName == "V+"
                   || aRawName == "VS+" || aRawName == "VP" || aRawName == "VBAT" || aRawName == "GND"
                   || aRawName == "AGND" || aRawName == "PGND" || aRawName == "DGND" || aRawName == "VSS"
                   || aRawName == "VSSA" || aRawName == "AVSS" || aRawName == "VEE" || aRawName == "V-"
                   || aRawName == "VS-" || aRawName == "VN";
        };

        auto classifySymbolUnits = [&]( SCH_SYMBOL*           aSym,
                                        const SCH_SHEET_PATH& aSymSheet,
                                        std::set<int>&        aOutPlacedUnits,
                                        std::set<int>&        aOutPowerUnits )
        {
            aOutPlacedUnits.clear();
            aOutPowerUnits.clear();
            if( !aSym || !m_schematic )
                return;

            const int unitCount = std::max( 1, aSym->GetUnitCount() );
            if( const LIB_SYMBOL* libSym = aSym->GetLibSymbolRef().get() )
            {
                for( int u = 1; u <= unitCount; ++u )
                {
                    int totalPins = 0;
                    int pwrPins   = 0;
                    for( const SCH_ITEM& li : libSym->GetDrawItems() )
                    {
                        if( li.Type() != SCH_PIN_T || li.GetUnit() != u )
                            continue;
                        const auto& pin = static_cast<const SCH_PIN&>( li );
                        ++totalPins;
                        const ELECTRICAL_PINTYPE pt = pin.GetType();
                        if( pt == ELECTRICAL_PINTYPE::PT_POWER_IN
                            || pt == ELECTRICAL_PINTYPE::PT_POWER_OUT
                            || isPowerRailPinName( wxToUtf8Local( pin.GetName() ) ) )
                        {
                            ++pwrPins;
                        }
                    }
                    if( totalPins > 0 && ( pwrPins * 2 >= totalPins || ( pwrPins >= 2 && totalPins <= 8 ) ) )
                        aOutPowerUnits.insert( u );
                }
            }

            const wxString baseRefWx   = aSym->GetRef( &aSymSheet, false );
            const bool     isAnnotated = !baseRefWx.IsEmpty() && !baseRefWx.EndsWith( '?' );
            if( isAnnotated )
            {
                SCH_SHEET_LIST allSheets = m_schematic->BuildSheetListSortedByPageNumbers();
                for( const SCH_SHEET_PATH& sp : allSheets )
                {
                    SCH_SCREEN* scr = sp.LastScreen();
                    if( !scr )
                        continue;
                    for( SCH_ITEM* it : scr->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        auto* cand = static_cast<SCH_SYMBOL*>( it );
                        if( !cand || cand->IsPower() )
                            continue;
                        if( cand->GetRef( &sp, false ).IsSameAs( baseRefWx, false ) )
                        {
                            const int cu = std::clamp( cand->GetUnitSelection( &sp ), 1, unitCount );
                            aOutPlacedUnits.insert( cu );
                        }
                    }
                }
            }
            aOutPlacedUnits.insert( std::clamp( aSym->GetUnit(), 1, unitCount ) );
        };

        if( payload.rfind( "LIXTEEN_QUERY_MULTI_UNIT_STATUS:", 0 ) == 0 )
        {
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 32 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false } };
            SCH_SHEET_PATH       symSheet;
            SCH_SYMBOL*          sym = resolveTargetMultiUnitSymbol( req, symSheet );
            if( sym && !sym->IsPower() )
            {
                const int     unitCount  = std::max( 1, sym->GetUnitCount() );
                const int     activeUnit = std::clamp( sym->GetUnit(), 1, unitCount );
                std::set<int> placedUnits;
                std::set<int> powerUnits;
                classifySymbolUnits( sym, symSheet, placedUnits, powerUnits );

                nlohmann::json placedArr       = nlohmann::json::array();
                nlohmann::json missingArr      = nlohmann::json::array();
                nlohmann::json powerArr        = nlohmann::json::array();
                nlohmann::json missingPowerArr = nlohmann::json::array();
                nlohmann::json unitLabelsArr   = nlohmann::json::array();

                for( int u = 1; u <= unitCount; ++u )
                {
                    const std::string defLetter( 1, static_cast<char>( 'A' + ( ( u - 1 ) % 26 ) ) );
                    std::string       disp = wxToUtf8Local( sym->GetUnitDisplayName( u, false ) );
                    if( disp.empty() )
                        disp = defLetter;
                    unitLabelsArr.push_back( disp );

                    const bool isPlaced = ( placedUnits.count( u ) > 0 );
                    const bool isPwr    = ( powerUnits.count( u ) > 0 );
                    if( isPwr )
                        powerArr.push_back( u );
                    if( isPlaced )
                    {
                        placedArr.push_back( u );
                    }
                    else
                    {
                        missingArr.push_back( u );
                        if( isPwr )
                            missingPowerArr.push_back( u );
                    }
                }

                reply["ok"]                  = true;
                reply["ref"]                 = wxToUtf8Local( sym->GetRef( &symSheet, false ) );
                reply["lib_id"]              = wxToUtf8Local( sym->GetLibId().Format().wx_str() );
                reply["active_unit"]         = activeUnit;
                reply["unit_count"]          = unitCount;
                reply["placed_units"]        = std::move( placedArr );
                reply["missing_units"]       = std::move( missingArr );
                reply["power_units"]         = std::move( powerArr );
                reply["missing_power_units"] = std::move( missingPowerArr );
                reply["unit_labels"]         = std::move( unitLabelsArr );
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_PLACE_MISSING_UNIT:", 0 ) == 0 )
        {
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 27 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false } };
            SCH_SHEET_PATH       symSheet;
            SCH_SYMBOL*          sym       = resolveTargetMultiUnitSymbol( req, symSheet );
            SCH_SCREEN*          curScreen = GetScreen();
            if( sym && !sym->IsPower() && curScreen && m_toolManager && sym->GetLibSymbolRef() )
            {
                const int     unitCount = std::max( 1, sym->GetUnitCount() );
                std::set<int> placedUnits;
                std::set<int> powerUnits;
                classifySymbolUnits( sym, symSheet, placedUnits, powerUnits );

                int targetUnit = req.is_object() ? req.value( "unit", 0 ) : 0;
                if( targetUnit < 1 || targetUnit > unitCount )
                {
                    for( int u = 1; u <= unitCount; ++u )
                    {
                        if( placedUnits.count( u ) == 0 && powerUnits.count( u ) > 0 )
                        {
                            targetUnit = u;
                            break;
                        }
                    }
                    if( targetUnit < 1 )
                    {
                        for( int u = 1; u <= unitCount; ++u )
                        {
                            if( placedUnits.count( u ) == 0 )
                            {
                                targetUnit = u;
                                break;
                            }
                        }
                    }
                }

                if( targetUnit >= 1 && targetUnit <= unitCount )
                {
                    const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                    VECTOR2I              pos      = sym->GetPosition() + VECTOR2I( schIUScale.mmToIU( 15.24 ), 0 );
                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        const BOX2D& vp = GetCanvas()->GetView()->GetViewport();
                        pos = VECTOR2I( static_cast<int>( vp.Centre().x ), static_cast<int>( vp.Centre().y ) );
                    }

                    SCH_SYMBOL* newSym = new SCH_SYMBOL( *sym->GetLibSymbolRef(), sym->GetLibId(), &curSheet,
                                                         targetUnit, sym->GetBodyStyle(), pos, &Schematic() );
                    newSym->SetParent( curScreen );
                    newSym->SetUnit( targetUnit );
                    newSym->SetUnitSelection( &curSheet, targetUnit );
                    newSym->SetUnitSelection( targetUnit );

                    if( const SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE ) )
                        newSym->SetValueFieldText( vf->GetText(), &curSheet );
                    if( const SCH_FIELD* ff = sym->GetField( FIELD_T::FOOTPRINT ) )
                        newSym->SetFootprintFieldText( ff->GetText() );

                    for( const SCH_FIELD& fld : sym->GetFields() )
                    {
                        if( fld.GetId() == FIELD_T::USER && !fld.GetName().IsEmpty() && !fld.GetText().IsEmpty() )
                            UpsertSymbolHiddenUserField( newSym, fld.GetName(), fld.GetText() );
                    }

                    const wxString baseRefWx        = sym->GetRef( &symSheet, false );
                    bool           shouldReannotate = true;
                    if( !baseRefWx.IsEmpty() && !baseRefWx.EndsWith( '?' ) )
                    {
                        newSym->SetRef( &curSheet, baseRefWx );
                        if( SCH_FIELD* rf = newSym->GetField( FIELD_T::REFERENCE ) )
                            rf->SetText( baseRefWx );
                        shouldReannotate = false;
                    }
                    newSym->UpdatePins();
                    newSym->AutoplaceFields( nullptr, AUTOPLACE_AUTO );

                    Raise();
                    m_toolManager->PostAction(
                            SCH_ACTIONS::placeSymbol,
                            SCH_ACTIONS::PLACE_SYMBOL_PARAMS{ newSym, shouldReannotate, false } );
                    if( GetCanvas() )
                        GetCanvas()->SetFocus();

                    reply["ok"]   = true;
                    reply["unit"] = targetUnit;
                    reply["ref"]  = wxToUtf8Local( baseRefWx );
                }
            }
            payload = reply.dump();
            break;
        }

        const bool isUnitPropPatch =
                ( payload.rfind( "LIXTEEN_SET_INSPECTOR_PROP:", 0 ) == 0
                  && payload.find( "\"unit\"" ) != std::string::npos );
        lixteenHandleRunCheckMail( payload );
        if( isUnitPropPatch && GetScreen() )
        {
            const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
            if( SCH_SELECTION_TOOL* selTool =
                        m_toolManager ? m_toolManager->GetTool<SCH_SELECTION_TOOL>() : nullptr )
            {
                for( EDA_ITEM* it : selTool->GetSelection() )
                {
                    if( it && it->Type() == SCH_SYMBOL_T )
                    {
                        auto* s = static_cast<SCH_SYMBOL*>( it );
                        s->SetUnitSelection( &curSheet, s->GetUnit() );
                        s->UpdatePins();
                        if( GetCanvas() && GetCanvas()->GetView() )
                            GetCanvas()->GetView()->Update( s, KIGFX::ALL );
                    }
                }
            }
            RecalculateConnections( nullptr, GLOBAL_CLEANUP );
            TestDanglingEnds();
            if( GetCanvas() )
                GetCanvas()->Refresh();
        }
        break;
    }

    case MAIL_LIXTEEN_FOCUS_ITEM:
    {
        auto target = lixteen::workbench::DeserializeFocusTargetPayload( payload );

        if( !target )
        {
            payload.clear();
            break;
        }

        SCH_SHEET_PATH sheet;
        SCH_ITEM*      item = nullptr;

        if( !target->item_uuid.empty() )
            item = m_schematic->ResolveItem( KIID( target->item_uuid ), &sheet, true );

        if( !item && !target->aux_item_uuid.empty() )
            item = m_schematic->ResolveItem( KIID( target->aux_item_uuid ), &sheet, true );

        if( sheet.empty() && !target->sheet_path.empty() )
        {
            wxString targetSheet = wxString::FromUTF8( target->sheet_path );

            for( SCH_SHEET_PATH& candidate : m_schematic->Hierarchy() )
            {
                if( candidate.PathAsString() == targetSheet )
                {
                    sheet = candidate;
                    break;
                }
            }
        }

        if( !sheet.empty() && sheet != GetCurrentSheet() && m_toolManager )
        {
            m_toolManager->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &sheet );
            RedrawScreen( GetScreen()->m_ScrollCenter, false );
        }

        if( item && item->GetClass() != wxT( "DELETED_SHEET_ITEM" ) )
        {
            if( SCH_SELECTION_TOOL* selTool = m_toolManager ? m_toolManager->GetTool<SCH_SELECTION_TOOL>() : nullptr )
            {
                selTool->ClearSelection( true );
                selTool->AddItemToSel( item, false );
            }

            FocusOnItem( item, true );
            const BOX2I beaconBox = ( item->Type() == SCH_SYMBOL_T )
                                            ? static_cast<SCH_SYMBOL*>( item )->GetBodyAndPinsBoundingBox()
                                            : item->GetBoundingBox();
            lixteen::wb::LixteenTriggerTargetBeacon( this, beaconBox );
        }
        else
        {
            const VECTOR2I targetPt( static_cast<int>( target->pos_x_iu ),
                                     static_cast<int>( target->pos_y_iu ) );
            FocusOnLocation( targetPt, true );
            BOX2I beaconBox( targetPt, VECTOR2I( 0, 0 ) );
            beaconBox.Inflate( schIUScale.MilsToIU( 150 ), schIUScale.MilsToIU( 150 ) );
            lixteen::wb::LixteenTriggerTargetBeacon( this, beaconBox );
        }

        EmitLixteenSchLinkContext( this );

        if( GetCanvas() )
            GetCanvas()->Refresh();

        payload = "ok";
        break;
    }

    default:;

    }
}
