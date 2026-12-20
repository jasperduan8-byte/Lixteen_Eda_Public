/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2019 CERN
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

#include <schematic.h>
#include <eeschema_id.h>
#include <tools/sch_actions.h>
#include <tools/sch_navigate_tool.h>
#include <lixteen/sch_module_repeat_actions.h>
#include <common.h>
#include "eda_doc.h"
#include <cmath>

namespace
{
void saveCurrentScreenViewportState( SCH_EDIT_FRAME* aFrame )
{
    if( !aFrame )
        return;

    SCH_SCREEN*         screen = aFrame->GetScreen();
    EDA_DRAW_PANEL_GAL* canvas = aFrame->GetCanvas();
    KIGFX::VIEW*        view   = canvas ? canvas->GetView() : nullptr;

    if( !screen || !view || !screen->IsZoomInitialized() )
        return;

    const VECTOR2D center = view->GetCenter();

    // Never persist an uninitialized (0, 0) page-corner center as a screen's saved viewport.
    if( std::abs( center.x ) < 1.0 && std::abs( center.y ) < 1.0 )
        return;

    screen->m_LastZoomLevel = view->GetScale();
    screen->m_ScrollCenter  = center;
}
} // namespace


wxString SCH_NAVIGATE_TOOL::g_BackLink = wxT( "HYPERTEXT_BACK" );


void SCH_NAVIGATE_TOOL::ResetHistory()
{
    m_navHistory.clear();
    m_navHistory.push_back( m_frame->GetCurrentSheet() );
    m_navIndex = m_navHistory.begin();
}


void SCH_NAVIGATE_TOOL::CleanHistory()
{
    wxCHECK( m_frame, /* void */ );

    SCH_SHEET_LIST sheets = m_frame->Schematic().Hierarchy();

    wxCHECK( !sheets.empty(), /* void */ );

    // Search through our history, and removing any entries
    // that the no longer point to a sheet on the schematic
    auto entry = m_navHistory.begin();

    while( entry != m_navHistory.end() )
    {
        if( std::find( sheets.begin(), sheets.end(), *entry ) != sheets.end() )
        {
            // Don't allow multiple consecutive instances of the same history.
            if( ( entry != m_navHistory.begin() ) && ( *entry == *std::prev( entry ) ) )
                entry = m_navHistory.erase( entry );
            else
                ++entry;
        }
        else
        {
            entry = m_navHistory.erase( entry );
        }
    }
    if( m_navHistory.size() <= 1 )
        m_navIndex = m_navHistory.begin();
    else
        m_navIndex = --m_navHistory.end();
}


void SCH_NAVIGATE_TOOL::HypertextCommand( const wxString& aHref )
{
    wxString destPage;
    wxString href = ResolveUriByEnvVars( aHref, &m_frame->Prj() );

    if( href == SCH_NAVIGATE_TOOL::g_BackLink )
    {
        TOOL_EVENT dummy;
        Back( dummy );
    }
    else if( EDA_TEXT::IsGotoPageHref( href, &destPage ) && !destPage.IsEmpty() )
    {
        for( const SCH_SHEET_PATH& sheet : m_frame->Schematic().Hierarchy() )
        {
            if( sheet.GetPageNumber() == destPage )
            {
                changeSheet( sheet );
                return;
            }
        }

        m_frame->ShowInfoBarError( wxString::Format( _( "Page '%s' not found." ), destPage ) );
    }
    else
    {
        wxMenu menu;

        menu.Append( 1, wxString::Format( _( "Open %s" ), href ) );

        if( m_frame->GetPopupMenuSelectionFromUser( menu ) == 1 )
            GetAssociatedDocument( m_frame, href, &m_frame->Prj(), nullptr, { &m_frame->Schematic() } );
    }
}


int SCH_NAVIGATE_TOOL::Up( const TOOL_EVENT& aEvent )
{
    // Checks for CanGoUp()
    LeaveSheet( aEvent );
    return 0;
}


int SCH_NAVIGATE_TOOL::Forward( const TOOL_EVENT& aEvent )
{
    if( CanGoForward() )
    {
        m_navIndex++;

        m_frame->GetToolManager()->RunAction( ACTIONS::cancelInteractive );
        m_frame->GetToolManager()->RunAction( ACTIONS::selectionClear );

        saveCurrentScreenViewportState( m_frame );

        m_frame->SetCurrentSheet( *m_navIndex );
        m_frame->DisplayCurrentSheet();
    }
    else
    {
        wxBell();
    }

    return 0;
}


int SCH_NAVIGATE_TOOL::Back( const TOOL_EVENT& aEvent )
{
    if( CanGoBack() )
    {
        m_navIndex--;

        m_frame->GetToolManager()->RunAction( ACTIONS::cancelInteractive );
        m_frame->GetToolManager()->RunAction( ACTIONS::selectionClear );

        saveCurrentScreenViewportState( m_frame );

        m_frame->SetCurrentSheet( *m_navIndex );
        m_frame->DisplayCurrentSheet();
    }
    else
    {
        wxBell();
    }

    return 0;
}


int SCH_NAVIGATE_TOOL::Previous( const TOOL_EVENT& aEvent )
{
    if( CanGoPrevious() )
    {
        int targetSheet = m_frame->GetCurrentSheet().GetVirtualPageNumber() - 1;
        changeSheet( m_frame->Schematic().Hierarchy().at( targetSheet - 1 ) );
    }
    else
    {
        wxBell();
    }

    return 0;
}


int SCH_NAVIGATE_TOOL::Next( const TOOL_EVENT& aEvent )
{
    if( CanGoNext() )
    {
        int targetSheet = m_frame->GetCurrentSheet().GetVirtualPageNumber() + 1;
        changeSheet( m_frame->Schematic().Hierarchy().at( targetSheet - 1 ) );
    }
    else
    {
        wxBell();
    }

    return 0;
}


bool SCH_NAVIGATE_TOOL::CanGoBack()
{
    return m_navHistory.size() > 0 && m_navIndex != m_navHistory.begin();
}


bool SCH_NAVIGATE_TOOL::CanGoForward()
{
    return m_navHistory.size() > 0 && m_navIndex != --m_navHistory.end();
}


bool SCH_NAVIGATE_TOOL::CanGoUp()
{
    std::vector<SCH_SHEET*> topLevelSheets = m_frame->Schematic().GetTopLevelSheets();

    for( SCH_SHEET* top_sheet : topLevelSheets )
    {
        if( m_frame->GetCurrentSheet().Last() == top_sheet )
            return false;
    }

    return true;
}


bool SCH_NAVIGATE_TOOL::CanGoPrevious()
{
    return m_frame->GetCurrentSheet().GetVirtualPageNumber() > 1;
}


bool SCH_NAVIGATE_TOOL::CanGoNext()
{
    if( !m_frame->Schematic().IsValid() )
        return false;

    return m_frame->GetCurrentSheet().GetVirtualPageNumber()
           < (int) m_frame->Schematic().Hierarchy().size();
}


int SCH_NAVIGATE_TOOL::ChangeSheet( const TOOL_EVENT& aEvent )
{
    SCH_SHEET_PATH* path = aEvent.Parameter<SCH_SHEET_PATH*>();
    wxCHECK( path, 0 );

    changeSheet( *path );

    return 0;
}


int SCH_NAVIGATE_TOOL::EnterSheet( const TOOL_EVENT& aEvent )
{
    SCH_SELECTION_TOOL*  selTool = m_toolMgr->GetTool<SCH_SELECTION_TOOL>();
    const SCH_SELECTION& selection = selTool->RequestSelection( { SCH_SHEET_T } );

    if( selection.GetSize() == 1 )
    {
        SCH_SHEET*     target = static_cast<SCH_SHEET*>( selection.Front() );
        SCH_SHEET_PATH pushed = m_frame->GetCurrentSheet();
        pushed.push_back( target );

        // Transparently enter CH1 internal template circuit when opening a Lixteen xN repeat block
        if( lixteen::sch_mod::IsRepeatModuleBlock( target ) )
        {
            if( SCH_SHEET* ch1 = lixteen::sch_mod::FindFirstChannelSheet( target ) )
                pushed.push_back( ch1 );
        }

        changeSheet( pushed );
    }

    return 0;
}


int SCH_NAVIGATE_TOOL::LeaveSheet( const TOOL_EVENT& aEvent )
{
    if( CanGoUp() )
    {
        SCH_SHEET_PATH popped      = m_frame->GetCurrentSheet();
        bool           leftChannel = lixteen::sch_mod::IsRepeatModuleChannel( popped.Last() );
        popped.pop_back();

        // Skip auto-managed repeat wrapper directly back to the parent sheet
        SCH_SHEET* leftOuterBlock = nullptr;
        if( leftChannel && popped.size() > 1 && lixteen::sch_mod::IsRepeatModuleBlock( popped.Last() ) )
        {
            leftOuterBlock = popped.Last();
            popped.pop_back();
        }

        changeSheet( popped );

        // Refresh component count & missing-net status on the outer xN card after editing internal circuit
        if( leftOuterBlock && m_frame )
        {
            lixteen::sch_mod::RefreshRepeatModuleAuditFields( m_frame->Schematic(), leftOuterBlock );
            if( m_frame->GetCanvas() && m_frame->GetCanvas()->GetView() )
                m_frame->GetCanvas()->GetView()->Update( leftOuterBlock );
        }
    }
    else
    {
        wxBell();
    }

    return 0;
}


void SCH_NAVIGATE_TOOL::setTransitions()
{
    Go( &SCH_NAVIGATE_TOOL::ChangeSheet,           SCH_ACTIONS::changeSheet.MakeEvent() );
    Go( &SCH_NAVIGATE_TOOL::EnterSheet,            SCH_ACTIONS::enterSheet.MakeEvent() );
    Go( &SCH_NAVIGATE_TOOL::LeaveSheet,            SCH_ACTIONS::leaveSheet.MakeEvent() );

    Go( &SCH_NAVIGATE_TOOL::Up,                    SCH_ACTIONS::navigateUp.MakeEvent() );
    Go( &SCH_NAVIGATE_TOOL::Forward,               SCH_ACTIONS::navigateForward.MakeEvent() );
    Go( &SCH_NAVIGATE_TOOL::Back,                  SCH_ACTIONS::navigateBack.MakeEvent() );

    Go( &SCH_NAVIGATE_TOOL::Previous,              SCH_ACTIONS::navigatePrevious.MakeEvent() );
    Go( &SCH_NAVIGATE_TOOL::Next,                  SCH_ACTIONS::navigateNext.MakeEvent() );
}


void SCH_NAVIGATE_TOOL::pushToHistory( const SCH_SHEET_PATH& aPath )
{
    if( CanGoForward() )
        m_navHistory.erase( std::next( m_navIndex ), m_navHistory.end() );

    if( m_navHistory.empty() || ( *(--m_navHistory.end()) != aPath ) )
        m_navHistory.push_back( aPath );

    m_navIndex = --m_navHistory.end();
}


void SCH_NAVIGATE_TOOL::changeSheet( const SCH_SHEET_PATH& aPath )
{
    m_frame->GetToolManager()->RunAction( ACTIONS::cancelInteractive );
    m_frame->GetToolManager()->RunAction( ACTIONS::selectionClear );

    // Store both zoom level and viewport center into the current screen before switching
    saveCurrentScreenViewportState( m_frame );

    pushToHistory( aPath );

    m_frame->ClearFocus();
    m_frame->Schematic().SetCurrentSheet( aPath );
    m_frame->DisplayCurrentSheet();
}
