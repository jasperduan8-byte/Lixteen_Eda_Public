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

#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/menu.h>
#include <wx/menuitem.h>
#include <wx/listbox.h>
#include <wx/dataview.h>
#include <wx/radiobut.h>
#include <wx/renderer.h>
#include <wx/slider.h>
#include <wx/spinctrl.h>
#include <wx/srchctrl.h>
#include <wx/stc/stc.h>
#include <wx/scrolbar.h>
#include <wx/grid.h>
#include <widgets/ui_common.h>
#include <lixteen_theme_bridge.h>

#include <algorithm>
#include <dialog_shim.h>
#include <pgm_base.h>
#include <wx/settings.h>
#include <settings/common_settings.h>
#include <bitmaps/bitmap_types.h>
#include <string_utils.h>
#include <wx/hyperlink.h>


const wxString KIUI::s_FocusStealableInputName = wxS( "KI_NOFOCUS" );


int KIUI::GetStdMargin()
{
    // This is the value used in (most) wxFB dialogs
    return 5;
}


SEVERITY SeverityFromString( const wxString& aSeverity )
{
    if( aSeverity == wxT( "warning" ) )
        return RPT_SEVERITY_WARNING;
    else if( aSeverity == wxT( "ignore" ) )
        return RPT_SEVERITY_IGNORE;
    else
        return RPT_SEVERITY_ERROR;
}


wxString SeverityToString( const SEVERITY& aSeverity )
{
    if( aSeverity == RPT_SEVERITY_IGNORE )
        return wxT( "ignore" );
    else if( aSeverity == RPT_SEVERITY_WARNING )
        return wxT( "warning" );
    else
        return wxT( "error" );
}


wxSize KIUI::GetTextSize( const wxString& aSingleLine, wxWindow* aWindow )
{
    wxCoord width;
    wxCoord height;

    {
        wxClientDC dc( aWindow );
        dc.SetFont( aWindow->GetFont() );
        dc.GetTextExtent( aSingleLine, &width, &height );
    }

    return wxSize( width, height );
}


wxFont KIUI::GetMonospacedUIFont()
{
    static int guiFontSize = wxSystemSettings::GetFont( wxSYS_DEFAULT_GUI_FONT ).GetPointSize();

    wxFont font( guiFontSize, wxFONTFAMILY_MODERN, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL );

#ifdef __WXMAC__
    // https://trac.wxwidgets.org/ticket/19210
    if( font.GetFaceName().IsEmpty() )
        font.SetFaceName( wxS( "Menlo" ) );
#endif

    return font;
}


wxFont getGUIFont( wxWindow* aWindow, int aRelativeSize )
{
    wxFont font = LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, static_cast<double>( aRelativeSize ) );

    if( Pgm().GetCommonSettings() && Pgm().GetCommonSettings()->m_Appearance.apply_icon_scale_to_fonts )
        font.SetFractionalPointSize( std::max( 8.0, KiIconScale( aWindow ) * font.GetFractionalPointSize() / 4.0 ) );

#ifdef __WXMAC__
    // https://trac.wxwidgets.org/ticket/19210
    if( font.GetFaceName().IsEmpty() )
        font.SetFaceName( wxS( "San Francisco" ) );

    // OSX 10.1 .. 10.9: Lucida Grande
    // OSX 10.10:        Helvetica Neue
    // OSX 10.11 .. :    San Francisco
#endif

    return font;
}


wxFont KIUI::GetStatusFont( wxWindow* aWindow )
{
#ifdef __WXMAC__
    int scale = -2;
#else
    int scale = 0;
#endif

    return getGUIFont( aWindow, scale );
}


wxFont KIUI::GetDockedPaneFont( wxWindow* aWindow )
{
#ifdef __WXMAC__
    int scale = -1;
#else
    int scale = 0;
#endif

    return getGUIFont( aWindow, scale );
}


wxFont KIUI::GetInfoFont( wxWindow* aWindow )
{
#ifdef __WXMAC__
    int scale = -1;
#else
    int scale = 0;
#endif
    return getGUIFont( aWindow, scale );
}


namespace
{
wxColour ResolveEffectiveControlBg( const wxWindow* aWin, const wxColour& aFallback )
{
    for( const wxWindow* cur = aWin; cur; cur = cur->GetParent() )
    {
        const wxColour bg = cur->GetBackgroundColour();
        if( bg.IsOk() )
            return bg;
    }
    return aFallback.IsOk() ? aFallback : wxColour( 244, 245, 247 );
}

bool IsDarkBackgroundColour( const wxColour& aCol )
{
    if( !aCol.IsOk() )
        return false;
    return ( 0.299 * aCol.Red() + 0.587 * aCol.Green() + 0.114 * aCol.Blue() ) < 128.0;
}

wxColour ComputeAccentFill( bool aDark, bool aHovered, bool aDisabled )
{
    if( aDisabled )
        return aDark ? wxColour( 66, 86, 114 ) : wxColour( 148, 186, 232 );
    if( aDark )
        return aHovered ? wxColour( 38, 150, 255 ) : wxColour( 10, 132, 255 );
    return aHovered ? wxColour( 0, 106, 230 ) : wxColour( 0, 122, 255 );
}
} // namespace


void KIUI::DrawMacCheckboxIcon( wxDC& aDc, const wxRect& aRect, const wxColour& aBgColor,
                                int aState, bool aHovered, bool aDisabled )
{
    if( aRect.width <= 2 || aRect.height <= 2 )
        return;

    const wxColour bg = aBgColor.IsOk() ? aBgColor : wxColour( 244, 245, 247 );
    const bool isDark = IsDarkBackgroundColour( bg );

    wxBitmap   bmp( aRect.width, aRect.height, 24 );
    wxMemoryDC memDc( bmp );
    memDc.SetBackground( wxBrush( bg ) );
    memDc.Clear();

    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const double boxSz = static_cast<double>(
                std::clamp( std::min( aRect.width, aRect.height ) - 2, 13, 16 ) );
            const double x = ( aRect.width - boxSz ) * 0.5;
            const double y = ( aRect.height - boxSz ) * 0.5;
            const double r = std::max( 2.8, boxSz * 0.25 );

            if( aState == 1 || aState == 2 )
            {
                const wxColour fillCol = ComputeAccentFill( isDark, aHovered, aDisabled );
                gc->SetBrush( gc->CreateBrush( wxBrush( fillCol ) ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( x, y, boxSz, boxSz, r );

                const wxColour markCol = aDisabled ? wxColour( 225, 232, 242 ) : *wxWHITE;
                gc->SetPen( gc->CreatePen(
                    wxGraphicsPenInfo( markCol, std::max( 1.6, boxSz * 0.13 ) )
                        .Cap( wxCAP_ROUND )
                        .Join( wxJOIN_ROUND ) ) );

                if( aState == 2 )
                {
                    gc->StrokeLine( x + boxSz * 0.24, y + boxSz * 0.50,
                                    x + boxSz * 0.76, y + boxSz * 0.50 );
                }
                else
                {
                    wxPoint2DDouble pts[3] = {
                        wxPoint2DDouble( x + boxSz * 0.23, y + boxSz * 0.52 ),
                        wxPoint2DDouble( x + boxSz * 0.43, y + boxSz * 0.72 ),
                        wxPoint2DDouble( x + boxSz * 0.78, y + boxSz * 0.29 )
                    };
                    gc->StrokeLines( 3, pts );
                }
            }
            else
            {
                wxColour fillCol;
                wxColour edgeCol;
                if( isDark )
                {
                    fillCol = aDisabled ? wxColour( 38, 38, 42 )
                                        : ( aHovered ? wxColour( 60, 60, 68 ) : wxColour( 48, 48, 55 ) );
                    edgeCol = aDisabled ? wxColour( 72, 72, 80 )
                                        : ( aHovered ? wxColour( 10, 132, 255 ) : wxColour( 112, 114, 126 ) );
                }
                else
                {
                    fillCol = aDisabled ? wxColour( 242, 243, 246 )
                                        : ( aHovered ? wxColour( 238, 243, 250 ) : wxColour( 255, 255, 255 ) );
                    edgeCol = aDisabled ? wxColour( 200, 204, 212 )
                                        : ( aHovered ? wxColour( 0, 122, 255 ) : wxColour( 176, 182, 194 ) );
                }

                gc->SetBrush( gc->CreateBrush( wxBrush( fillCol ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( edgeCol, 1.35 ) ) );
                gc->DrawRoundedRectangle( x + 0.5, y + 0.5, boxSz - 1.0, boxSz - 1.0, r );
            }
        }
    }

    memDc.SelectObject( wxNullBitmap );
    aDc.DrawBitmap( bmp, aRect.x, aRect.y, false );
}


void KIUI::DrawMacRadioIcon( wxDC& aDc, const wxRect& aRect, const wxColour& aBgColor,
                             bool aChecked, bool aHovered, bool aDisabled )
{
    if( aRect.width <= 2 || aRect.height <= 2 )
        return;

    const wxColour bg = aBgColor.IsOk() ? aBgColor : wxColour( 244, 245, 247 );
    const bool isDark = IsDarkBackgroundColour( bg );

    wxBitmap   bmp( aRect.width, aRect.height, 24 );
    wxMemoryDC memDc( bmp );
    memDc.SetBackground( wxBrush( bg ) );
    memDc.Clear();

    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const double diam = static_cast<double>(
                std::clamp( std::min( aRect.width, aRect.height ) - 2, 13, 16 ) );
            const double x = ( aRect.width - diam ) * 0.5;
            const double y = ( aRect.height - diam ) * 0.5;

            if( aChecked )
            {
                const wxColour fillCol = ComputeAccentFill( isDark, aHovered, aDisabled );
                gc->SetBrush( gc->CreateBrush( wxBrush( fillCol ) ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawEllipse( x, y, diam, diam );

                const double innerD = diam * 0.40;
                const double ix = x + ( diam - innerD ) * 0.5;
                const double iy = y + ( diam - innerD ) * 0.5;
                gc->SetBrush( gc->CreateBrush( wxBrush( aDisabled ? wxColour( 225, 232, 242 ) : *wxWHITE ) ) );
                gc->DrawEllipse( ix, iy, innerD, innerD );
            }
            else
            {
                wxColour fillCol;
                wxColour edgeCol;
                if( isDark )
                {
                    fillCol = aDisabled ? wxColour( 38, 38, 42 )
                                        : ( aHovered ? wxColour( 60, 60, 68 ) : wxColour( 48, 48, 55 ) );
                    edgeCol = aDisabled ? wxColour( 72, 72, 80 )
                                        : ( aHovered ? wxColour( 10, 132, 255 ) : wxColour( 112, 114, 126 ) );
                }
                else
                {
                    fillCol = aDisabled ? wxColour( 242, 243, 246 )
                                        : ( aHovered ? wxColour( 238, 243, 250 ) : wxColour( 255, 255, 255 ) );
                    edgeCol = aDisabled ? wxColour( 200, 204, 212 )
                                        : ( aHovered ? wxColour( 0, 122, 255 ) : wxColour( 176, 182, 194 ) );
                }

                gc->SetBrush( gc->CreateBrush( wxBrush( fillCol ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( edgeCol, 1.35 ) ) );
                gc->DrawEllipse( x + 0.5, y + 0.5, diam - 1.0, diam - 1.0 );
            }
        }
    }

    memDc.SelectObject( wxNullBitmap );
    aDc.DrawBitmap( bmp, aRect.x, aRect.y, false );
}


KI_MAC_CHECKBOX::KI_MAC_CHECKBOX( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                                  const wxPoint& aPos, const wxSize& aSize, long aStyle,
                                  const wxValidator& aValidator, const wxString& aName )
{
    Create( aParent, aId, aLabel, aPos, aSize, aStyle, aValidator, aName );
}


bool KI_MAC_CHECKBOX::Create( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                              const wxPoint& aPos, const wxSize& aSize, long aStyle,
                              const wxValidator& aValidator, const wxString& aName )
{
    if( !wxCheckBox::Create( aParent, aId, aLabel, aPos, aSize, aStyle, aValidator, aName ) )
        return false;

    SetForegroundColour( wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOWTEXT ) );
    return true;
}


bool KI_MAC_CHECKBOX::SetForegroundColour( const wxColour& aColour )
{
    wxColour target = aColour.IsOk() ? aColour : wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOWTEXT );
    if( !wxCheckBox::SetForegroundColour( target ) )
        return false;

#ifdef __WXMSW__
    // Ensure owner-drawn bitmap callback stays active even when target matches default sys color
    if( !IsOwnerDrawn() )
    {
        const unsigned char r = ( target.Red() > 0 ) ? ( target.Red() - 1 ) : 1;
        wxCheckBox::SetForegroundColour( wxColour( r, target.Green(), target.Blue(), target.Alpha() ) );
    }
#endif
    return true;
}


#ifdef __WXMSW__
void KI_MAC_CHECKBOX::MSWDrawButtonBitmap( wxDC& aDc, const wxRect& aRect, int aFlags )
{
    int state = 0;
    if( ( aFlags & wxCONTROL_UNDETERMINED ) != 0 )
        state = 2;
    else if( ( aFlags & wxCONTROL_CHECKED ) != 0 )
        state = 1;

    const bool hovered  = ( aFlags & wxCONTROL_CURRENT ) != 0;
    const bool disabled = ( aFlags & wxCONTROL_DISABLED ) != 0;
    const wxColour bg   = ResolveEffectiveControlBg( this, wxSystemSettings::GetColour( wxSYS_COLOUR_BTNFACE ) );
    KIUI::DrawMacCheckboxIcon( aDc, aRect, bg, state, hovered, disabled );
}
#endif


KI_MAC_RADIOBUTTON::KI_MAC_RADIOBUTTON( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                                        const wxPoint& aPos, const wxSize& aSize, long aStyle,
                                        const wxValidator& aValidator, const wxString& aName )
{
    Create( aParent, aId, aLabel, aPos, aSize, aStyle, aValidator, aName );
}


bool KI_MAC_RADIOBUTTON::Create( wxWindow* aParent, wxWindowID aId, const wxString& aLabel,
                                 const wxPoint& aPos, const wxSize& aSize, long aStyle,
                                 const wxValidator& aValidator, const wxString& aName )
{
    if( !wxRadioButton::Create( aParent, aId, aLabel, aPos, aSize, aStyle, aValidator, aName ) )
        return false;

    SetForegroundColour( wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOWTEXT ) );
    return true;
}


bool KI_MAC_RADIOBUTTON::SetForegroundColour( const wxColour& aColour )
{
    wxColour target = aColour.IsOk() ? aColour : wxSystemSettings::GetColour( wxSYS_COLOUR_WINDOWTEXT );
    if( !wxRadioButton::SetForegroundColour( target ) )
        return false;

#ifdef __WXMSW__
    if( !IsOwnerDrawn() )
    {
        const unsigned char r = ( target.Red() > 0 ) ? ( target.Red() - 1 ) : 1;
        wxRadioButton::SetForegroundColour( wxColour( r, target.Green(), target.Blue(), target.Alpha() ) );
    }
#endif
    return true;
}


#ifdef __WXMSW__
void KI_MAC_RADIOBUTTON::MSWDrawButtonBitmap( wxDC& aDc, const wxRect& aRect, int aFlags )
{
    const bool checked  = ( aFlags & wxCONTROL_CHECKED ) != 0;
    const bool hovered  = ( aFlags & wxCONTROL_CURRENT ) != 0;
    const bool disabled = ( aFlags & wxCONTROL_DISABLED ) != 0;
    const wxColour bg   = ResolveEffectiveControlBg( this, wxSystemSettings::GetColour( wxSYS_COLOUR_BTNFACE ) );
    KIUI::DrawMacRadioIcon( aDc, aRect, bg, checked, hovered, disabled );
}
#endif


wxFont KIUI::GetSmallInfoFont( wxWindow* aWindow )
{
    return getGUIFont( aWindow, - 2 );
}


wxFont KIUI::GetControlFont( wxWindow* aWindow )
{
    return getGUIFont( aWindow, 0 );
}


bool KIUI::EnsureTextCtrlWidth( wxTextCtrl* aCtrl, const wxString* aString )
{
    wxWindow* window = aCtrl->GetParent();

    if( !window )
        window = aCtrl;

    wxString ctrlText;

    if( !aString )
    {
        ctrlText = aCtrl->GetValue();
        aString  = &ctrlText;
    }

    wxSize textz = GetTextSize( *aString, window );
    wxSize ctrlz = aCtrl->GetSize();

    if( ctrlz.GetWidth() < textz.GetWidth() + 10 )
    {
        ctrlz.SetWidth( textz.GetWidth() + 10 );
        aCtrl->SetSizeHints( ctrlz );
        return true;
    }

    return false;
}


wxString KIUI::EllipsizeStatusText( wxWindow* aWindow, const wxString& aString )
{
    wxString msg = UnescapeString( aString );

    msg.Replace( wxT( "\n" ), wxT( " " ) );
    msg.Replace( wxT( "\r" ), wxT( " " ) );
    msg.Replace( wxT( "\t" ), wxT( " " ) );

    wxClientDC dc( aWindow );
    int        statusWidth = aWindow->GetSize().GetWidth();

    // 30% of the first 800 pixels plus 60% of the remaining width
    int textWidth = std::min( statusWidth, 800 ) * 0.3 + std::max( statusWidth - 800, 0 ) * 0.6;

    return wxControl::Ellipsize( msg, dc, wxELLIPSIZE_END, textWidth );
}


wxString KIUI::EllipsizeMenuText( const wxString& aString )
{
    wxString msg = UnescapeString( aString );

    msg.Replace( wxT( "\n" ), wxT( " " ) );
    msg.Replace( wxT( "\r" ), wxT( " " ) );
    msg.Replace( wxT( "\t" ), wxT( " " ) );

    if( msg.Length() > 36 )
        msg = msg.Left( 34 ) + wxT( "..." );

    return msg;
}


void KIUI::SelectReferenceNumber( wxTextEntry* aTextEntry )
{
    wxString ref = aTextEntry->GetValue();

    if( ref.find_first_of( '?' ) != ref.npos )
    {
        aTextEntry->SetSelection( ref.find_first_of( '?' ), ref.find_last_of( '?' ) + 1 );
    }
    else if( ref.find_first_of( '*' ) != ref.npos )
    {
        aTextEntry->SetSelection( ref.find_first_of( '*' ), ref.find_last_of( '*' ) + 1 );
    }
    else
    {
        wxString num = ref;

        while( !num.IsEmpty() && ( !isdigit( num.Last() ) || !isdigit( num.GetChar( 0 ) ) ) )
        {
            // Trim non-digit from end
            if( !isdigit( num.Last() ) )
                num.RemoveLast();

            // Trim non-digit from the start
            if( !num.IsEmpty() && !isdigit( num.GetChar( 0 ) ) )
                num = num.Right( num.Length() - 1 );
        }

        aTextEntry->SetSelection( ref.Find( num ), ref.Find( num ) + num.Length() );

        if( num.IsEmpty() )
            aTextEntry->SetSelection( -1, -1 );
    }
}


bool KIUI::IsInputControlFocused( wxWindow* aFocus )
{
    if( aFocus == nullptr )
        aFocus = wxWindow::FindFocus();

    if( !aFocus )
        return false;

    // These widgets are never considered focused
    if( aFocus->GetName() == s_FocusStealableInputName )
        return false;

    wxTextEntry*      textEntry = dynamic_cast<wxTextEntry*>( aFocus );
    wxStyledTextCtrl* styledText = dynamic_cast<wxStyledTextCtrl*>( aFocus );
    wxListBox*        listBox = dynamic_cast<wxListBox*>( aFocus );
    wxSearchCtrl*     searchCtrl = dynamic_cast<wxSearchCtrl*>( aFocus );
    wxCheckBox*       checkboxCtrl = dynamic_cast<wxCheckBox*>( aFocus );
    wxChoice*         choiceCtrl = dynamic_cast<wxChoice*>( aFocus );
    wxRadioButton*    radioBtn = dynamic_cast<wxRadioButton*>( aFocus );
    wxSpinCtrl*       spinCtrl = dynamic_cast<wxSpinCtrl*>( aFocus );
    wxSpinCtrlDouble* spinDblCtrl = dynamic_cast<wxSpinCtrlDouble*>( aFocus );
    wxSlider*         sliderCtl = dynamic_cast<wxSlider*>( aFocus );

    // Data view control is annoying, the focus is on a "wxDataViewCtrlMainWindow" class that
    // is not formally exported via the header.
    wxDataViewCtrl* dataViewCtrl = nullptr;

    wxWindow* parent = aFocus->GetParent();

    if( parent )
        dataViewCtrl = dynamic_cast<wxDataViewCtrl*>( parent );

    return ( textEntry || styledText || listBox || searchCtrl || checkboxCtrl || choiceCtrl
                || radioBtn || spinCtrl || spinDblCtrl || sliderCtl || dataViewCtrl );
}


bool KIUI::IsInputControlEditable( wxWindow* aFocus )
{
    wxTextEntry*      textEntry = dynamic_cast<wxTextEntry*>( aFocus );
    wxStyledTextCtrl* styledText = dynamic_cast<wxStyledTextCtrl*>( aFocus );
    wxSearchCtrl*     searchCtrl = dynamic_cast<wxSearchCtrl*>( aFocus );

    if( textEntry )
        return textEntry->IsEditable();
    else if( styledText )
        return styledText->IsEditable();
    else if( searchCtrl )
        return searchCtrl->IsEditable();

    // Must return true if we can't determine the state, intentionally true for non inputs as well.
    return true;
}


bool KIUI::IsModalDialogFocused()
{
    return !Pgm().m_ModalDialogs.empty();
}


void KIUI::Disable( wxWindow* aWindow )
{
    wxScrollBar*      scrollBar = dynamic_cast<wxScrollBar*>( aWindow );
    wxHyperlinkCtrl*  hyperlink = dynamic_cast<wxHyperlinkCtrl*>( aWindow );
    wxGrid*           grid = dynamic_cast<wxGrid*>( aWindow );
    wxStyledTextCtrl* scintilla = dynamic_cast<wxStyledTextCtrl*>( aWindow );
    wxControl*        control = dynamic_cast<wxControl*>( aWindow );

    if( scrollBar || hyperlink )
    {
        // Leave navigation controls active
    }
    else if( grid )
    {
        for( int row = 0; row < grid->GetNumberRows(); ++row )
        {
            for( int col = 0; col < grid->GetNumberCols(); ++col )
                grid->SetReadOnly( row, col );
        }
    }
    else if( scintilla )
    {
        scintilla->SetReadOnly( true );
    }
    else if( control )
    {
        control->Disable();
    }
    else
    {
        for( wxWindow* child : aWindow->GetChildren() )
            Disable( child );
    }
}


void KIUI::AddBitmapToMenuItem( wxMenuItem* aMenu, const wxBitmapBundle& aImage )
{
    // Retrieve the global application show icon option:
    bool useImagesInMenus = Pgm().GetCommonSettings() && Pgm().GetCommonSettings()->m_Appearance.use_icons_in_menus;

    wxItemKind menu_type = aMenu->GetKind();

    if( !useImagesInMenus || menu_type == wxITEM_CHECK || menu_type == wxITEM_RADIO || !aImage.IsOk() )
        return;

    // Normalize all menu bitmaps to strict 16x16 DIP (with crisp 2x 32x32 HiDPI variant)
    // so oversized app-launcher bitmaps (e.g. 24px/48px) never inflate a single menu row's height or width.
    const wxSize defSz = aImage.GetDefaultSize();
    if( defSz.x == 16 && defSz.y == 16 )
    {
        aMenu->SetBitmap( aImage );
        return;
    }

    auto makeNormalized = [&]( int aPx ) -> wxBitmap
    {
        wxBitmap bmp = aImage.GetBitmap( wxSize( aPx, aPx ) );
        if( !bmp.IsOk() )
            return wxNullBitmap;

        if( bmp.GetWidth() != aPx || bmp.GetHeight() != aPx )
        {
            wxImage img = bmp.ConvertToImage();
            if( img.IsOk() )
            {
                img.Rescale( aPx, aPx, wxIMAGE_QUALITY_BICUBIC );
                bmp = wxBitmap( img );
            }
        }
        return bmp;
    };

    wxBitmap bmp16 = makeNormalized( 16 );
    wxBitmap bmp32 = makeNormalized( 32 );
    if( bmp16.IsOk() && bmp32.IsOk() )
        aMenu->SetBitmap( wxBitmapBundle::FromBitmaps( bmp16, bmp32 ) );
    else if( bmp16.IsOk() )
        aMenu->SetBitmap( bmp16 );
    else
        aMenu->SetBitmap( aImage );
}


wxMenuItem* KIUI::AddMenuItem( wxMenu* aMenu, int aId, const wxString& aText,
                               const wxBitmapBundle& aImage, wxItemKind aType )
{
    wxMenuItem* item = new wxMenuItem( aMenu, aId, aText, wxEmptyString, aType );
    AddBitmapToMenuItem( item, aImage );

    aMenu->Append( item );

    return item;
}


wxMenuItem* KIUI::AddMenuItem( wxMenu* aMenu, int aId, const wxString& aText,
                               const wxString& aHelpText, const wxBitmapBundle& aImage,
                               wxItemKind aType )
{
    wxMenuItem* item = new wxMenuItem( aMenu, aId, aText, aHelpText, aType );
    AddBitmapToMenuItem( item, aImage );

    aMenu->Append( item );

    return item;
}


wxMenuItem* KIUI::AddMenuItem( wxMenu* aMenu, wxMenu* aSubMenu, int aId, const wxString& aText,
                               const wxBitmapBundle& aImage )
{
    wxMenuItem* item = new wxMenuItem( aMenu, aId, aText );
    item->SetSubMenu( aSubMenu );
    AddBitmapToMenuItem( item, aImage );

    aMenu->Append( item );

    return item;
}


wxMenuItem* KIUI::AddMenuItem( wxMenu* aMenu, wxMenu* aSubMenu, int aId, const wxString& aText,
                               const wxString& aHelpText, const wxBitmapBundle& aImage )
{
    wxMenuItem* item = new wxMenuItem( aMenu, aId, aText, aHelpText );
    item->SetSubMenu( aSubMenu );
    AddBitmapToMenuItem( item, aImage );

    aMenu->Append( item );

    return item;
}
