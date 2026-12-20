/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <wx/aui/aui.h>
#include <wx/aui/framemanager.h>
#include <wx/aui/auibook.h>
#include <wx/bitmap.h>
#include <wx/dc.h>
#include <wx/graphics.h>
#include <wx/settings.h>

#include <kiplatform/ui.h>
#include <lixteen_theme_bridge.h>
#include <pgm_base.h>
#include <settings/common_settings.h>
#include <widgets/panel_notebook_base.h>
#include <widgets/wx_aui_art_providers.h>
#include <gal/color4d.h>

#if wxCHECK_VERSION( 3, 3, 0 )
wxSize WX_AUI_TOOLBAR_ART::GetToolSize( wxReadOnlyDC& aDc, wxWindow* aWindow,
                                        const wxAuiToolBarItem& aItem )
#else
wxSize WX_AUI_TOOLBAR_ART::GetToolSize( wxDC& aDc, wxWindow* aWindow,
                                        const wxAuiToolBarItem& aItem )
#endif
{
    // Based on the upstream wxWidgets implementation, but simplified for our application
    int size = aWindow->FromDIP( Pgm().GetCommonSettings()->m_Appearance.toolbar_icon_size );

    int width = size;
    int height = size;

    if( ( m_flags & wxAUI_TB_TEXT ) && !aItem.GetLabel().empty() )
    {
        aDc.SetFont( m_font );
        int tx, ty;

        if( m_textOrientation == wxAUI_TBTOOL_TEXT_BOTTOM )
        {
            aDc.GetTextExtent( wxT( "ABCDHgj" ), &tx, &ty );
            height += ty;

            if( !aItem.GetLabel().empty() )
            {
                aDc.GetTextExtent( aItem.GetLabel(), &tx, &ty );
                width = wxMax( width, tx + aWindow->FromDIP( 6 ) );
            }
        }
        else if( m_textOrientation == wxAUI_TBTOOL_TEXT_RIGHT )
        {
            width += aWindow->FromDIP( 3 ); // space between left border and bitmap
            width += aWindow->FromDIP( 3 ); // space between bitmap and text

            if( !aItem.GetLabel().empty() )
            {
                aDc.GetTextExtent( aItem.GetLabel(), &tx, &ty );
                width += tx;
                height = wxMax( height, ty );
            }
        }
    }

    if( aItem.HasDropDown() )
    {
        int dropdownWidth = GetElementSize( wxAUI_TBART_DROPDOWN_SIZE );
        width += dropdownWidth + aWindow->FromDIP( 4 );
    }

    return wxSize( width, height );
}


void WX_AUI_TOOLBAR_ART::DrawButton( wxDC& aDc, wxWindow* aWindow, const wxAuiToolBarItem& aItem,
                                     const wxRect& aRect )
{
    // Based on upstream implementation
    int bmpX = 0, bmpY = 0;
    int textX = 0, textY = 0;

    const wxBitmap& bmp = aItem.GetCurrentBitmapFor( aWindow );
    const wxSize    bmpSize = bmp.IsOk() ? bmp.GetLogicalSize() : wxSize( 0, 0 );

    if( ( m_flags & wxAUI_TB_TEXT ) && !aItem.GetLabel().empty() )
    {
        aDc.SetFont( m_font );

        int textWidth = 0, textHeight = 0;
        int tx, ty;

        aDc.GetTextExtent( wxT( "ABCDHgj" ), &tx, &textHeight );
        aDc.GetTextExtent( aItem.GetLabel(), &textWidth, &ty );

        if( m_textOrientation == wxAUI_TBTOOL_TEXT_BOTTOM )
        {
            bmpX = aRect.x + ( aRect.width / 2 ) - ( bmpSize.x / 2 );

            bmpY = aRect.y + ( ( aRect.height - textHeight ) / 2 ) - ( bmpSize.y / 2 );

            textX = aRect.x + ( aRect.width / 2 ) - ( textWidth / 2 ) + 1;
            textY = aRect.y + aRect.height - textHeight - 1;
        }
        else if( m_textOrientation == wxAUI_TBTOOL_TEXT_RIGHT )
        {
            bmpX = aRect.x + aWindow->FromDIP( 3 );

            bmpY = aRect.y + ( aRect.height / 2 ) - ( bmpSize.y / 2 );

            textX = bmpX + aWindow->FromDIP( 3 ) + bmpSize.x;
            textY = aRect.y + ( aRect.height / 2 ) - ( textHeight / 2 );
        }
    }
    else
    {
        bmpX = aRect.x + ( aRect.width / 2 ) - ( bmpSize.x / 2 );
        bmpY = aRect.y + ( aRect.height / 2 ) - ( bmpSize.y / 2 );
    }

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    if( !( aItem.GetState() & wxAUI_BUTTON_STATE_DISABLED ) )
    {
        const bool isPressed = ( aItem.GetState() & wxAUI_BUTTON_STATE_PRESSED ) != 0;
        const bool isHover   = ( aItem.GetState() & wxAUI_BUTTON_STATE_HOVER ) != 0 || aItem.IsSticky();
        const bool isChecked = ( aItem.GetState() & wxAUI_BUTTON_STATE_CHECKED ) != 0;

        if( isPressed || isHover || isChecked )
        {
            const wxColour fillCol = isPressed
                                         ? pal.btnPressBg
                                         : ( isChecked ? pal.accentBlueSoftBg : pal.btnHoverBg );
            if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::CreateFromUnknownDC( aDc ) } )
            {
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                gc->SetBrush( wxBrush( fillCol ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( aRect.x + 1.0, aRect.y + 1.0,
                                          std::max( 2.0, static_cast<double>( aRect.width ) - 2.0 ),
                                          std::max( 2.0, static_cast<double>( aRect.height ) - 2.0 ),
                                          6.0 );
            }
            else
            {
                aDc.SetPen( *wxTRANSPARENT_PEN );
                aDc.SetBrush( wxBrush( fillCol ) );
                aDc.DrawRoundedRectangle( aRect.x + 1, aRect.y + 1,
                                          std::max( 2, aRect.width - 2 ),
                                          std::max( 2, aRect.height - 2 ), 6 );
            }
        }
    }

    if( bmp.IsOk() )
        aDc.DrawBitmap( bmp, bmpX, bmpY, true );

    // set the item's text color based on if it is disabled
    aDc.SetTextForeground( pal.textPrimary );

    if( aItem.GetState() & wxAUI_BUTTON_STATE_DISABLED )
    {
        aDc.SetTextForeground( pal.textSecondary );
    }

    if( ( m_flags & wxAUI_TB_TEXT ) && !aItem.GetLabel().empty() )
    {
        aDc.DrawText( aItem.GetLabel(), textX, textY );
    }
}


void WX_AUI_TOOLBAR_ART::DrawBackground( wxDC& aDc, wxWindow*, const wxRect& aRect )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    aDc.SetPen( *wxTRANSPARENT_PEN );
    aDc.SetBrush( wxBrush( pal.chromeBg ) );
    aDc.DrawRectangle( aRect );
    aDc.SetPen( wxPen( pal.hairline, 1 ) );
    aDc.DrawLine( aRect.x, aRect.GetBottom(), aRect.GetRight() + 1, aRect.GetBottom() );
}


void WX_AUI_TOOLBAR_ART::saturateHighlightColor()
{
#ifdef __WXOSX__
    // Use a slightly stronger highlight colour over grey toolbar backgrounds
    KIGFX::COLOR4D highlight( m_highlightColour );
    m_highlightColour = highlight.Saturate( 0.6 ).ToColour();
#endif
}


void WX_AUI_TOOLBAR_ART::UpdateColoursFromSystem()
{
    wxAuiDefaultToolBarArt::UpdateColoursFromSystem();
    saturateHighlightColor();
}


class ToolbarCommandCapture : public wxEvtHandler
{
public:
    ToolbarCommandCapture() { m_lastId = 0; }
    int GetCommandId() const { return m_lastId; }

    bool ProcessEvent( wxEvent& evt ) override
    {
        if( evt.GetEventType() == wxEVT_MENU )
        {
            m_lastId = evt.GetId();
            return true;
        }

        if( GetNextHandler() )
            return GetNextHandler()->ProcessEvent( evt );

        return false;
    }

private:
    int m_lastId;
};


int WX_AUI_TOOLBAR_ART::ShowDropDown( wxWindow* wnd, const wxAuiToolBarItemArray& items )
{
    wxMenu menuPopup;
    bool   skipNextSeparator = true;

    size_t i, count = items.GetCount();
    for( i = 0; i < count; ++i )
    {
        wxAuiToolBarItem& item = items.Item( i );

        if( item.GetKind() == wxITEM_SEPARATOR )
        {
            if( !skipNextSeparator )
            {
                menuPopup.AppendSeparator();
                skipNextSeparator = true;
            }
        }
        else if( item.GetKind() == wxITEM_NORMAL || item.GetKind() == wxITEM_CHECK || item.GetKind() == wxITEM_RADIO )
        {
            wxString text = item.GetShortHelp();

            if( text.empty() )
                text = item.GetLabel();

            if( text.empty() )
                text = wxT( " " );

            wxString firstLine = text.BeforeFirst( '\n' );
            wxString accel;
            wxString label = firstLine.BeforeFirst( '\t', &accel );

            text = label;

            if( !accel.empty() )
            {
                // Remove brackets from accelerator string so it's recognized
                if( accel.starts_with( "(" ) && accel.ends_with( ")" ) )
                    accel = accel.Mid( 1, accel.size() - 2 );

                text << "\t" << accel;
            }

            bool       checked = item.GetState() & wxAUI_BUTTON_STATE_CHECKED;
            wxItemKind menuKind = wxITEM_NORMAL;

            if( ( item.GetKind() == wxITEM_CHECK || item.GetKind() == wxITEM_RADIO ) && checked )
                menuKind = static_cast<wxItemKind>( item.GetKind() );

            wxMenuItem* m = new wxMenuItem( &menuPopup, item.GetId(), text, item.GetShortHelp(), menuKind );

            if( !m->IsCheckable() )
                m->SetBitmap( item.GetBitmapBundle() );

            menuPopup.Append( m );

            if( m->IsCheckable() )
                m->Check( checked );

            skipNextSeparator = false;
        }
    }

    // find out where to put the popup menu of window items
    wxPoint pt = ::wxGetMousePosition();
    pt = wnd->ScreenToClient( pt );

    // find out the screen coordinate at the bottom of the tab ctrl
    wxRect cli_rect = wnd->GetClientRect();
    pt.y = cli_rect.y + cli_rect.height;

    ToolbarCommandCapture* cc = new ToolbarCommandCapture;
    wnd->PushEventHandler( cc );
    wnd->PopupMenu( &menuPopup, pt );
    int command = cc->GetCommandId();
    wnd->PopEventHandler( true );

    return command;
}


WX_AUI_DOCK_ART::WX_AUI_DOCK_ART() :
        wxAuiDefaultDockArt()
{
#if defined( _WIN32 )
    m_captionFont = LixteenMakeUiFont( wxFONTWEIGHT_BOLD, 0.0 );
    m_captionSize = std::max( LixteenScaleUiDip( 30 ), m_captionFont.GetPixelSize().y + 14 );
#endif
    m_borderSize = 0;
    m_sashSize   = 6;

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    SetColour( wxAUI_DOCKART_BACKGROUND_COLOUR, pal.chromeBg );
    SetColour( wxAUI_DOCKART_SASH_COLOUR, pal.chromeBg );
    SetColour( wxAUI_DOCKART_BORDER_COLOUR, pal.hairline );
    SetColour( wxAUI_DOCKART_ACTIVE_CAPTION_COLOUR, pal.chromeBg );
    SetColour( wxAUI_DOCKART_ACTIVE_CAPTION_GRADIENT_COLOUR, pal.chromeBg );
    SetColour( wxAUI_DOCKART_INACTIVE_CAPTION_COLOUR, pal.chromeBg );
    SetColour( wxAUI_DOCKART_INACTIVE_CAPTION_GRADIENT_COLOUR, pal.chromeBg );
    SetColour( wxAUI_DOCKART_ACTIVE_CAPTION_TEXT_COLOUR, pal.textPrimary );
    SetColour( wxAUI_DOCKART_INACTIVE_CAPTION_TEXT_COLOUR, pal.textToolbarIdle );

    // Turn off the legacy gradient strip
    m_gradientType = wxAUI_GRADIENT_NONE;
}


void WX_AUI_DOCK_ART::DrawBackground( wxDC& aDc, wxWindow*, int, const wxRect& aRect )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    aDc.SetPen( *wxTRANSPARENT_PEN );
    aDc.SetBrush( wxBrush( pal.chromeBg ) );
    aDc.DrawRectangle( aRect );
}


void WX_AUI_DOCK_ART::DrawSash( wxDC& aDc, wxWindow*, int aOrientation, const wxRect& aRect )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    aDc.SetPen( *wxTRANSPARENT_PEN );
    aDc.SetBrush( wxBrush( pal.chromeBg ) );
    aDc.DrawRectangle( aRect );

    aDc.SetPen( wxPen( pal.hairline, 1 ) );
    if( aOrientation == wxVERTICAL )
    {
        const int x = aRect.x + aRect.width / 2;
        aDc.DrawLine( x, aRect.y, x, aRect.GetBottom() + 1 );
    }
    else
    {
        const int y = aRect.y + aRect.height / 2;
        aDc.DrawLine( aRect.x, y, aRect.GetRight() + 1, y );
    }
}


void WX_AUI_DOCK_ART::DrawCaption( wxDC& aDc, wxWindow* aWindow, const wxString& aText,
                                   const wxRect& aRect, wxAuiPaneInfo& aPane )
{
    const LIXTEEN_UI_PALETTE& pal    = LixteenGetActiveUiPalette();
    const bool                active = ( aPane.state & wxAuiPaneInfo::optionActive ) != 0;

    aDc.SetPen( *wxTRANSPARENT_PEN );
    aDc.SetBrush( wxBrush( pal.chromeBg ) );
    aDc.DrawRectangle( aRect );

    aDc.SetPen( wxPen( pal.hairline, 1 ) );
    aDc.DrawLine( aRect.x, aRect.GetBottom(), aRect.GetRight() + 1, aRect.GetBottom() );

    const int leftPad  = aWindow ? aWindow->FromDIP( 12 ) : 12;
    const int rightPad = aWindow ? aWindow->FromDIP( 26 ) : 26;
    const wxFont capF  = LixteenMakeUiFont( wxFONTWEIGHT_BOLD, 0.0 );
    aDc.SetFont( capF );
    aDc.SetTextForeground( active ? pal.textPrimary : pal.textToolbarIdle );

    wxRect clipRect( aRect.x + leftPad, aRect.y,
                     std::max( 1, aRect.width - leftPad - rightPad ), aRect.height );
    wxDCClipper clipper( aDc, clipRect );
    int tw = 0, th = 0;
    aDc.GetTextExtent( aText, &tw, &th );
    aDc.DrawText( aText, clipRect.x, aRect.y + std::max( 0, ( aRect.height - th ) / 2 ) );
}


void WX_AUI_DOCK_ART::DrawPaneButton( wxDC& aDc, wxWindow*, int aButton, int aButtonState,
                                      const wxRect& aRect, wxAuiPaneInfo& )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    aDc.SetPen( *wxTRANSPARENT_PEN );
    aDc.SetBrush( wxBrush( pal.chromeBg ) );
    aDc.DrawRectangle( aRect );

    std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::CreateFromUnknownDC( aDc ) );
    if( !gc )
        return;
    gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

    const bool hover   = ( aButtonState & wxAUI_BUTTON_STATE_HOVER ) != 0;
    const bool pressed = ( aButtonState & wxAUI_BUTTON_STATE_PRESSED ) != 0;
    if( hover || pressed )
    {
        gc->SetBrush( wxBrush( pressed ? pal.btnPressBg : pal.btnHoverBg ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        const double d = std::min( aRect.width, aRect.height ) - 1.0;
        gc->DrawEllipse( aRect.x + ( aRect.width - d ) * 0.5,
                         aRect.y + ( aRect.height - d ) * 0.5, d, d );
    }

    const wxColour fg = ( hover || pressed ) ? pal.textPrimary : pal.textToolbarIdle;
    const double   cx = aRect.x + aRect.width * 0.5;
    const double   cy = aRect.y + aRect.height * 0.5;
    gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( fg, 1.4 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
    if( aButton == wxAUI_BUTTON_CLOSE )
    {
        const double r = 3.2;
        gc->StrokeLine( cx - r, cy - r, cx + r, cy + r );
        gc->StrokeLine( cx + r, cy - r, cx - r, cy + r );
    }
    else if( aButton == wxAUI_BUTTON_MAXIMIZE_RESTORE || aButton == wxAUI_BUTTON_PIN )
    {
        gc->DrawRoundedRectangle( cx - 3.5, cy - 3.5, 7.0, 7.0, 1.2 );
    }
    else
    {
        gc->StrokeLine( cx - 3.5, cy, cx + 3.5, cy );
    }
}

#if wxCHECK_VERSION( 3, 3, 0 )
void WX_AUI_TAB_ART::SetSizingInfo( const wxSize& tabCtrlSize, size_t tabCount, wxWindow* wnd )
{
    // SetSizingInfo is called after adding pages.
    // Remove the close button from tabs of unclosable panels.
    PANEL_NOTEBOOK_BASE* panel = dynamic_cast<PANEL_NOTEBOOK_BASE*>( wnd );

    if( panel && !panel->GetClosable() )
    {
        if( wxAuiNotebook* notebook = dynamic_cast<wxAuiNotebook*>( panel->GetParent() ) )
        {
            for( wxAuiTabCtrl* ctrl : notebook->GetAllTabCtrls() )
            {
                for( size_t i = 0; i < ctrl->GetPageCount(); i++ )
                {
                    wxAuiNotebookPage& page = ctrl->GetPage( i );

                    if( page.window == wnd )
                        page.buttons.clear();
                }
            }
        }
    }

    wxAuiDefaultTabArt::SetSizingInfo( tabCtrlSize, tabCount, wnd );
}
#else
void WX_AUI_TAB_ART::DrawTab( wxDC& dc, wxWindow* wnd, const wxAuiNotebookPage& page, const wxRect& in_rect,
                              int close_button_state, wxRect* out_tab_rect, wxRect* out_button_rect,
                              int* x_extent )
{
    PANEL_NOTEBOOK_BASE* panel = dynamic_cast<PANEL_NOTEBOOK_BASE*>( page.window );

    if( panel && !panel->GetClosable() )
        close_button_state = wxAUI_BUTTON_STATE_HIDDEN;

    return wxAuiGenericTabArt::DrawTab( dc, wnd, page, in_rect, close_button_state, out_tab_rect,
                                        out_button_rect, x_extent );
}
#endif
