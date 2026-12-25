/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2020 Ian McInerney <ian.s.mcinerney@ieee.org>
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

#include <id.h>
#include <kiplatform/ui.h>
#include <lixteen_theme_bridge.h>
#include <widgets/wx_infobar.h>
#include "wx/artprov.h"
#include <wx/aui/framemanager.h>
#include <wx/bmpbuttn.h>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/debug.h>
#include <wx/graphics.h>
#include <wx/hyperlink.h>
#include <wx/infobar.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/timer.h>
#include <wx/dcclient.h>
#include <eda_base_frame.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>

#ifdef __WXMSW__
#include <dpi_scaling_common.h>
#endif

namespace
{

struct SequoiaInfoBarTokens
{
    wxColour bg;
    wxColour fg;
    wxColour accent;
    wxColour hairline;
    wxColour closeHoverBg;
    wxColour closePressBg;
    wxColour closeFg;
    wxColour closeHoverFg;
    bool     dark = false;
};

struct InfoBarVisualState
{
    int                flags     = wxICON_INFORMATION;
    LIXTEEN_THEME_MODE lastMode  = LIXTEEN_THEME_MODE::LIGHT;
    double             lastPt    = 0.0;
};

std::unordered_map<const WX_INFOBAR*, InfoBarVisualState>& InfoBarStateMap()
{
    static std::unordered_map<const WX_INFOBAR*, InfoBarVisualState> s_map;
    return s_map;
}

SequoiaInfoBarTokens ResolveSequoiaInfoBarTokens( int aFlags )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    SequoiaInfoBarTokens      t;
    t.dark = pal.dark;

    if( aFlags & wxICON_ERROR )
    {
        t.bg       = pal.accentRedSoftBg;
        t.fg       = pal.accentRedSoftFg;
        t.accent   = pal.accentRed;
        t.hairline = pal.dark ? wxColour( 92, 42, 42 ) : wxColour( 240, 198, 198 );
    }
    else if( aFlags & wxICON_WARNING )
    {
        if( pal.dark )
        {
            t.bg       = wxColour( 50, 40, 24 );
            t.fg       = wxColour( 250, 224, 174 );
            t.accent   = wxColour( 245, 176, 56 );
            t.hairline = wxColour( 78, 62, 36 );
        }
        else if( pal.mode == LIXTEEN_THEME_MODE::EYECARE )
        {
            t.bg       = wxColour( 244, 238, 220 );
            t.fg       = wxColour( 104, 58, 10 );
            t.accent   = wxColour( 204, 128, 22 );
            t.hairline = wxColour( 218, 204, 174 );
        }
        else
        {
            t.bg       = wxColour( 253, 247, 236 );
            t.fg       = wxColour( 112, 62, 10 );
            t.accent   = wxColour( 217, 130, 18 );
            t.hairline = wxColour( 236, 218, 188 );
        }
    }
    else
    {
        t.bg       = pal.accentBlueSoftBg;
        t.fg       = pal.accentBlueSoftFg;
        t.accent   = pal.accentBlue;
        t.hairline = pal.hairline;
    }

    t.closeHoverBg = pal.dark ? wxColour( 255, 255, 255, 24 ) : wxColour( 0, 0, 0, 16 );
    t.closePressBg = pal.dark ? wxColour( 255, 255, 255, 38 ) : wxColour( 0, 0, 0, 28 );
    t.closeFg      = pal.dark ? wxColour( t.fg.Red(), t.fg.Green(), t.fg.Blue(), 190 )
                              : wxColour( t.fg.Red(), t.fg.Green(), t.fg.Blue(), 175 );
    t.closeHoverFg = t.fg;
    return t;
}

wxBitmap RenderSequoiaInfoIconBitmap( int aFlags, const SequoiaInfoBarTokens& aTok, int aPx )
{
    const int sz = std::max( 16, aPx );
    wxBitmap  bmp( sz, sz, 32 );
    {
        wxMemoryDC mdc( bmp );
        mdc.SetBackground( wxBrush( aTok.bg ) );
        mdc.Clear();

        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( mdc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const double s  = static_cast<double>( sz );
            const double cx = s * 0.5;
            const double cy = s * 0.5;
            const double r  = s * 0.44;

            // Soft tinted Sequoia badge disc + crisp accent stroke
            const wxColour softDisc(
                    static_cast<unsigned char>( ( aTok.bg.Red() * 3 + aTok.accent.Red() ) / 4 ),
                    static_cast<unsigned char>( ( aTok.bg.Green() * 3 + aTok.accent.Green() ) / 4 ),
                    static_cast<unsigned char>( ( aTok.bg.Blue() * 3 + aTok.accent.Blue() ) / 4 ) );
            gc->SetBrush( gc->CreateBrush( wxBrush( softDisc ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( aTok.accent, std::max( 1.25, s * 0.085 ) ) ) );
            gc->DrawEllipse( cx - r, cy - r, r * 2.0, r * 2.0 );

            const double sw = std::max( 1.5, s * 0.11 );
            gc->SetPen( gc->CreatePen(
                    wxGraphicsPenInfo( aTok.accent, sw ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
            gc->SetBrush( gc->CreateBrush( wxBrush( aTok.accent ) ) );

            if( aFlags & wxICON_ERROR )
            {
                const double d = s * 0.17;
                gc->StrokeLine( cx - d, cy - d, cx + d, cy + d );
                gc->StrokeLine( cx + d, cy - d, cx - d, cy + d );
            }
            else if( aFlags & wxICON_WARNING )
            {
                // Crisp exclamation stem + dot
                gc->StrokeLine( cx, cy - s * 0.20, cx, cy + s * 0.04 );
                const double dotR = std::max( 1.0, s * 0.065 );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawEllipse( cx - dotR, cy + s * 0.16 - dotR, dotR * 2.0, dotR * 2.0 );
            }
            else
            {
                // Crisp 'i' dot + stem
                const double dotR = std::max( 1.0, s * 0.065 );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawEllipse( cx - dotR, cy - s * 0.18 - dotR, dotR * 2.0, dotR * 2.0 );
                gc->SetPen( gc->CreatePen(
                        wxGraphicsPenInfo( aTok.accent, sw ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
                gc->StrokeLine( cx, cy - s * 0.03, cx, cy + s * 0.21 );
            }
        }
    }
    return bmp;
}

class SequoiaInfoBarCloseButton final : public wxBitmapButton
{
public:
    SequoiaInfoBarCloseButton( WX_INFOBAR* aParent, wxWindowID aId ) :
            wxBitmapButton( aParent, aId, wxBitmap( 16, 16 ), wxDefaultPosition,
                            wxDefaultSize, wxBORDER_NONE | wxBU_EXACTFIT ),
            m_bar( aParent )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetCursor( wxCursor( wxCURSOR_HAND ) );
        const int sz = aParent->FromDIP( LixteenScaleUiDip( 24 ) );
        SetMinSize( wxSize( sz, sz ) );
        SetMaxSize( wxSize( sz, sz ) );

        Bind( wxEVT_PAINT, &SequoiaInfoBarCloseButton::onPaint, this );
        Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
        Bind( wxEVT_ENTER_WINDOW, [this]( wxMouseEvent& aEvt )
        {
            m_hover = true;
            Refresh( false );
            aEvt.Skip();
        } );
        Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& aEvt )
        {
            m_hover   = false;
            m_pressed = false;
            Refresh( false );
            aEvt.Skip();
        } );
        Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& aEvt )
        {
            m_pressed = true;
            Refresh( false );
            aEvt.Skip();
        } );
        Bind( wxEVT_LEFT_UP, [this]( wxMouseEvent& aEvt )
        {
            const bool inside = GetClientRect().Contains( aEvt.GetPosition() );
            m_pressed = false;
            Refresh( false );
            if( inside )
            {
                wxCommandEvent cmd( wxEVT_BUTTON, GetId() );
                cmd.SetEventObject( this );
                ProcessWindowEvent( cmd );
            }
        } );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz = GetClientSize();
        if( sz.x <= 2 || sz.y <= 2 )
            return;

        int flags = wxICON_INFORMATION;
        if( auto it = InfoBarStateMap().find( m_bar ); it != InfoBarStateMap().end() )
            flags = it->second.flags;

        const SequoiaInfoBarTokens tok = ResolveSequoiaInfoBarTokens( flags );
        dc.SetBackground( wxBrush( tok.bg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::CreateFromUnknownDC( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        if( m_pressed || m_hover )
        {
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->SetBrush( gc->CreateBrush( wxBrush( m_pressed ? tok.closePressBg : tok.closeHoverBg ) ) );
            const double pad = 1.0;
            const double rad = std::min( sz.x, sz.y ) * 0.5 - pad;
            gc->DrawRoundedRectangle( pad, pad, sz.x - pad * 2.0, sz.y - pad * 2.0, rad );
        }

        const double   cx = sz.x * 0.5;
        const double   cy = sz.y * 0.5;
        const double   d  = std::max( 3.5, std::min( sz.x, sz.y ) * 0.19 );
        const wxColour fg = ( m_hover || m_pressed ) ? tok.closeHoverFg : tok.closeFg;
        gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( fg, 1.55 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
        gc->StrokeLine( cx - d, cy - d, cx + d, cy + d );
        gc->StrokeLine( cx + d, cy - d, cx - d, cy + d );
    }

    WX_INFOBAR* m_bar     = nullptr;
    bool        m_hover   = false;
    bool        m_pressed = false;
};

void ApplySequoiaStyleToInfoBar( WX_INFOBAR* aBar, int aFlags )
{
    if( !aBar )
        return;

    const LIXTEEN_UI_PALETTE&  pal = LixteenGetActiveUiPalette();
    const SequoiaInfoBarTokens tok = ResolveSequoiaInfoBarTokens( aFlags );
    auto&                      st  = InfoBarStateMap()[aBar];
    st.flags    = aFlags;
    st.lastMode = pal.mode;
    st.lastPt   = LixteenGetUiFontPt();

    aBar->SetBackgroundColour( tok.bg );
    aBar->SetForegroundColour( tok.fg );

    const wxFont msgFont = LixteenMakeUiFont( wxFONTWEIGHT_MEDIUM, -0.5 );
    const int    iconPx  = aBar->FromDIP( LixteenScaleUiDip( 18 ) );
    const wxBitmap iconBmp = RenderSequoiaInfoIconBitmap( aFlags, tok, iconPx );

    auto styleChildren = [&]( wxWindow* aWin, auto& self ) -> void
    {
        for( wxWindow* child : aWin->GetChildren() )
        {
            if( !child || ( child->GetId() == wxID_CLOSE && !child->IsShown() ) )
                continue;
            if( auto* stTxt = dynamic_cast<wxStaticText*>( child ) )
            {
                stTxt->SetFont( msgFont );
                stTxt->SetBackgroundColour( tok.bg );
                stTxt->SetForegroundColour( tok.fg );
                stTxt->Refresh( false );
            }
            else if( auto* stBmp = dynamic_cast<wxStaticBitmapBase*>( child ) )
            {
                stBmp->SetBackgroundColour( tok.bg );
                if( aFlags != wxICON_NONE )
                {
                    stBmp->SetBitmap( wxBitmapBundle::FromBitmap( iconBmp ) );
                    stBmp->SetMinSize( wxSize( iconPx + aBar->FromDIP( 6 ), iconPx ) );
                }
                stBmp->Refresh( false );
            }
            else if( dynamic_cast<SequoiaInfoBarCloseButton*>( child ) )
            {
                const int bsz = aBar->FromDIP( LixteenScaleUiDip( 24 ) );
                child->SetMinSize( wxSize( bsz, bsz ) );
                child->SetMaxSize( wxSize( bsz, bsz ) );
                child->Refresh( false );
            }
            else if( auto* btn = dynamic_cast<wxButton*>( child ) )
            {
                btn->SetFont( msgFont );
                LixteenSyncMswControlSubtree( btn );
                btn->Refresh( false );
            }
            else
            {
                self( child, self );
            }
        }
    };
    styleChildren( aBar, styleChildren );

    const int minBarH = aBar->FromDIP( LixteenScaleUiDip( 34 ) );
    aBar->SetMinSize( wxSize( -1, minBarH ) );
    aBar->Refresh( false );
}

}  // namespace


wxDEFINE_EVENT( KIEVT_SHOW_INFOBAR,    wxCommandEvent );
wxDEFINE_EVENT( KIEVT_DISMISS_INFOBAR, wxCommandEvent );

BEGIN_EVENT_TABLE( WX_INFOBAR, wxInfoBarGeneric )
    EVT_COMMAND( wxID_ANY, KIEVT_SHOW_INFOBAR,    WX_INFOBAR::onShowInfoBar )
    EVT_COMMAND( wxID_ANY, KIEVT_DISMISS_INFOBAR, WX_INFOBAR::onDismissInfoBar )

    EVT_SYS_COLOUR_CHANGED( WX_INFOBAR::onThemeChange )
    EVT_BUTTON( ID_CLOSE_INFOBAR, WX_INFOBAR::onCloseButton )
    EVT_TIMER(  ID_CLOSE_INFOBAR, WX_INFOBAR::onTimer )
END_EVENT_TABLE()


WX_INFOBAR::WX_INFOBAR( wxWindow* aParent, wxAuiManager* aMgr, wxWindowID aWinid )
        : wxInfoBarGeneric( aParent, aWinid ),
          m_showTime( 0 ),
          m_updateLock( false ),
          m_showTimer( nullptr ),
          m_auiManager( aMgr ),
          m_type( MESSAGE_TYPE::GENERIC )
{
    m_showTimer = new wxTimer( this, ID_CLOSE_INFOBAR );

    SetName( wxS( "LixteenSkipTheme" ) );
    SetBackgroundStyle( wxBG_STYLE_PAINT );
    InfoBarStateMap()[this] = InfoBarVisualState{};

    Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    Bind( wxEVT_PAINT, [this]( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz = GetClientSize();
        if( sz.x <= 0 || sz.y <= 0 )
            return;

        auto&                     st  = InfoBarStateMap()[this];
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        if( st.lastMode != pal.mode || std::abs( st.lastPt - LixteenGetUiFontPt() ) >= 0.05 )
        {
            ApplySequoiaStyleToInfoBar( this, st.flags );
        }

        const SequoiaInfoBarTokens tok = ResolveSequoiaInfoBarTokens( st.flags );
        dc.SetBackground( wxBrush( tok.bg ) );
        dc.Clear();

        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::CreateFromUnknownDC( dc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            // Sleek macOS Sequoia left semantic accent bar
            const double barW = std::max( 3.0, static_cast<double>( FromDIP( 3 ) ) );
            const double padY = static_cast<double>( FromDIP( 6 ) );
            const double barH = std::max( 8.0, static_cast<double>( sz.y ) - padY * 2.0 );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->SetBrush( gc->CreateBrush( wxBrush( tok.accent ) ) );
            gc->DrawRoundedRectangle( static_cast<double>( FromDIP( 4 ) ), padY, barW, barH, barW * 0.5 );

            // Whisper-thin bottom divider hairline
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( tok.hairline, 1.0 ) ) );
            gc->StrokeLine( 0.0, static_cast<double>( sz.y ) - 0.5,
                            static_cast<double>( sz.x ), static_cast<double>( sz.y ) - 0.5 );
        }
    } );

    ApplySequoiaStyleToInfoBar( this, wxICON_INFORMATION );

#ifdef __WXMAC__
    // Infobar is broken on Mac without the effects
    SetShowHideEffects( wxSHOW_EFFECT_ROLL_TO_BOTTOM, wxSHOW_EFFECT_ROLL_TO_TOP );
    SetEffectDuration( 200 );
#else
    // Infobar freezes canvas on Windows with the effect, and GTK looks bad with it
    SetShowHideEffects( wxSHOW_EFFECT_NONE, wxSHOW_EFFECT_NONE );
#endif

#if wxCHECK_VERSION( 3, 3, 0 )
    // wxWidgets 3.3+ keeps a private m_button (wxID_CLOSE) accessed by UpdateCloseButtonBackground()
    // during SetBackgroundColour() and wxEVT_SYS_COLOUR_CHANGED. Detach & hide it instead of
    // deleting it out from under wxInfoBarGeneric (which causes a use-after-free SIGSEGV).
    ShowCloseButton( ShowButton::No );
#endif

    // Forcefully remove all existing buttons added by the wx constructors.
    // The default close button doesn't work with the AUI manager update scheme, so this
    // ensures any close button displayed is ours.
    RemoveAllButtons();

    Layout();

    m_parent->Bind( wxEVT_SIZE, &WX_INFOBAR::onSize, this );
}


WX_INFOBAR::~WX_INFOBAR()
{
    InfoBarStateMap().erase( this );
    m_parent->Unbind( wxEVT_SIZE, &WX_INFOBAR::onSize, this );

    delete m_showTimer;
}


void WX_INFOBAR::SetShowTime( int aTime )
{
    m_showTime = aTime;
}


void WX_INFOBAR::QueueShowMessage( const wxString& aMessage, int aFlags )
{
    wxCommandEvent* evt = new wxCommandEvent( KIEVT_SHOW_INFOBAR );

    evt->SetString( aMessage.c_str() );
    evt->SetInt( aFlags );

    GetEventHandler()->QueueEvent( evt );
}


void WX_INFOBAR::QueueDismiss()
{
    wxCommandEvent* evt = new wxCommandEvent( KIEVT_DISMISS_INFOBAR );

    GetEventHandler()->QueueEvent( evt );
}


void WX_INFOBAR::ShowMessageFor( const wxString& aMessage, int aTime, int aFlags,
                                 MESSAGE_TYPE aType )
{
    // Don't do anything if we requested the UI update
    if( m_updateLock )
        return;

    m_showTime = aTime;
    ShowMessage( aMessage, aFlags );

    m_type = aType;
}


void WX_INFOBAR::ShowMessage( const wxString& aMessage, int aFlags )
{
    // Don't do anything if we requested the UI update
    if( m_updateLock )
        return;

    m_updateLock = true;

    m_message = aMessage;
    m_message.Trim();

    wxInfoBarGeneric::ShowMessage( m_message, aFlags );
    ApplySequoiaStyleToInfoBar( this, aFlags );
    Layout();

    if( m_auiManager )
        updateAuiLayout( true );

    if( m_showTime > 0 )
        m_showTimer->StartOnce( m_showTime );

    m_type = MESSAGE_TYPE::GENERIC;
    m_updateLock = false;
}


void WX_INFOBAR::ShowMessage( const wxString& aMessage, int aFlags, MESSAGE_TYPE aType )
{
    // Don't do anything if we requested the UI update
    if( m_updateLock )
        return;

    ShowMessage( aMessage, aFlags );

    m_type = aType;
}


void WX_INFOBAR::Dismiss()
{
    if( !IsShownOnScreen() )
        return;

    // Don't do anything if we requested the UI update
    if( m_updateLock )
        return;

    m_updateLock = true;

    wxInfoBarGeneric::Dismiss();

    if( m_auiManager )
        updateAuiLayout( false );

    if( m_callback )
        (*m_callback)();

    m_updateLock = false;
}


void WX_INFOBAR::onThemeChange( wxSysColourChangedEvent& aEvent )
{
    (void) aEvent;
    int flags = wxICON_INFORMATION;
    if( auto it = InfoBarStateMap().find( this ); it != InfoBarStateMap().end() )
        flags = it->second.flags;

    ApplySequoiaStyleToInfoBar( this, flags );
    Refresh( false );
}


void WX_INFOBAR::onSize( wxSizeEvent& aEvent )
{
    int barWidth = GetSize().GetWidth();
    wxSizer* sizer = GetSizer();

    if( !sizer )
        return;

    // wx3.3 moved the sizer we previously wanted deeper into sizers...
    // do we actually still need this for wx3.3?
    #if wxCHECK_VERSION( 3, 3, 0 )
    wxSizerItem* outerSizer = sizer->GetItemCount() > 0 ? sizer->GetItem( (size_t) 0 ) : nullptr;
    wxSizerItem* textSizer = nullptr;

    if( outerSizer && outerSizer->IsSizer() )
    {
        wxBoxSizer* innerSizer1 = dynamic_cast<wxBoxSizer*>( outerSizer->GetSizer() );
        wxBoxSizer* innerSizer2 = ( innerSizer1 && innerSizer1->GetItemCount() > 0 )
                ? dynamic_cast<wxBoxSizer*>( innerSizer1->GetItem( (size_t) 0 )->GetSizer() )
                : nullptr;

        if( innerSizer2 && innerSizer2->GetItemCount() > 1 )
            textSizer = innerSizer2->GetItem( 1 );
    }
    #else
    wxSizerItem* textSizer = sizer->GetItemCount() > 1 ? sizer->GetItem( 1 ) : nullptr;
    #endif

    if( textSizer )
    {
        if( wxStaticText* textCtrl = dynamic_cast<wxStaticText*>( textSizer->GetWindow() ) )
            textCtrl->SetLabelText( m_message );
    }

    // Calculate the horizontal size: because the infobar is shown on top of the draw canvas
    // it is adjusted to the canvas width.
    // On Mac, the canvas is the parent
    // On other OS the parent is EDA_BASE_FRAME that contains the canvas
    int parentWidth = m_parent->GetClientSize().GetWidth();
    EDA_BASE_FRAME* frame = dynamic_cast<EDA_BASE_FRAME*>( m_parent );

    if( frame && frame->GetToolCanvas() )
        parentWidth = frame->GetToolCanvas()->GetSize().GetWidth();

    if( barWidth != parentWidth )
        SetSize( parentWidth, GetSize().GetHeight() );

    if( textSizer )
    {
        if( wxStaticText* textCtrl = dynamic_cast<wxStaticText*>( textSizer->GetWindow() ) )
        {
            // Re-wrap the text (this is done automatically later but we need it now)
            // And count how many lines we need.  If we have embedded newlines, then
            // multiply the number of lines by the text min height to find the correct
            // min height for the control.  The min height of the text control will be the size
            // of a single line of text.  This assumes that two lines of text are larger
            // than the height of the icon for the bar.
            textCtrl->Wrap( -1 );
            wxString wrapped_text = textCtrl->GetLabel();
            int line_count = wrapped_text.Freq( '\n' ) + 1;
            int txt_h = 0, txt_v = 0;
            textCtrl->GetTextExtent( wxT( "Xp" ), &txt_h, &txt_v );

            int      height  = txt_v * line_count;
            int      margins = std::max( txt_v - 1, FromDIP( 14 ) );
            int      minBarH = std::max( height + margins, FromDIP( LixteenScaleUiDip( 34 ) ) );
            SetMinSize( wxSize( GetSize().GetWidth(), minBarH ) );

            textCtrl->Wrap( -1 );
        }
    }

    aEvent.Skip();
}


void WX_INFOBAR::updateAuiLayout( bool aShow )
{
    wxASSERT( m_auiManager );

    wxAuiPaneInfo& pane = m_auiManager->GetPane( this );

    // If the infobar is in a pane, then show/hide the pane
    if( pane.IsOk() )
    {
        if( aShow )
            pane.Show();
        else
            pane.Hide();
    }

    // Update the AUI manager regardless
    m_auiManager->Update();
}


void WX_INFOBAR::AddButton( wxWindowID aId, const wxString& aLabel )
{
    wxButton* button = new wxButton( this, aId, aLabel );

    AddButton( button );
}


void WX_INFOBAR::AddButton( wxButton* aButton )
{
    wxSizer* sizer = GetSizer();

    wxASSERT( aButton );

#ifdef __WXMAC__
    // Based on the code in the original class:
    // smaller buttons look better in the (narrow) info bar under OS X
    aButton->SetWindowVariant( wxWINDOW_VARIANT_SMALL );
#endif // __WXMAC__

    if( dynamic_cast<SequoiaInfoBarCloseButton*>( aButton ) )
    {
        sizer->Add( aButton, wxSizerFlags( 0 ).CentreVertical().Border( wxRIGHT, FromDIP( 8 ) ) );
    }
    else
    {
        aButton->SetFont( LixteenMakeUiFont( wxFONTWEIGHT_MEDIUM, -0.5 ) );
        LixteenSyncMswControlSubtree( aButton );
        sizer->Add( aButton, wxSizerFlags( 0 ).CentreVertical().Border( wxRIGHT, FromDIP( 6 ) ) );
    }

    if( IsShownOnScreen() )
    {
        Layout();
        sizer->Fit( this );
    }
}


void WX_INFOBAR::AddButton( wxHyperlinkCtrl* aHypertextButton )
{
    wxSizer* sizer = GetSizer();

    wxASSERT( aHypertextButton );

    sizer->Add( aHypertextButton, wxSizerFlags().Centre().Border( wxRIGHT ).Shaped() );

    if( IsShownOnScreen() )
    {
        Layout();
        sizer->Fit( this );
    }
}


void WX_INFOBAR::AddCloseButton( const wxString& aTooltip )
{
    auto* button = new SequoiaInfoBarCloseButton( this, ID_CLOSE_INFOBAR );

    button->SetToolTip( aTooltip );

    AddButton( button );
}


void WX_INFOBAR::RemoveAllButtons()
{
    wxSizer* sizer = GetSizer();

    if( !sizer || sizer->GetItemCount() == 0 )
        return;

    // The last item is already the spacer (wx3.2) or inner defaultControlSizer (wx3.3+)
    wxSizerItem* lastItem = sizer->GetItem( sizer->GetItemCount() - 1 );
    if( !lastItem || lastItem->IsSpacer() || lastItem->IsSizer() )
        return;

    for( int i = sizer->GetItemCount() - 1; i >= 0; i-- )
    {
        wxSizerItem* sItem = sizer->GetItem( i );

        // The spacer (wx3.2) or nested defaultControlSizer (wx3.3+) is the end of custom buttons
        if( !sItem || sItem->IsSpacer() || sItem->IsSizer() )
            break;

        wxWindow* win = sItem->GetWindow();
        if( !win )
            continue;

        // Never destroy wxInfoBarGeneric's internal wxID_CLOSE button (m_button);
        // wx3.3+ dereferences it in UpdateCloseButtonBackground() on theme/scale changes.
        if( win->GetId() == wxID_CLOSE )
        {
            sizer->Detach( win );
            win->Hide();
            continue;
        }

        delete win;
    }
}


bool WX_INFOBAR::HasCloseButton() const
{
    return GetCloseButton();
}


wxBitmapButton* WX_INFOBAR::GetCloseButton() const
{
    wxSizer* sizer = GetSizer();

    if( !sizer )
        return nullptr;

    if( sizer->GetItemCount() == 0 )
        return nullptr;

    wxSizerItem* item = sizer->GetItem( sizer->GetItemCount() - 1 );

    if( !item || item->IsSpacer() || item->IsSizer() )
        return nullptr;

    if( item->GetWindow() && item->GetWindow()->GetId() == ID_CLOSE_INFOBAR )
        return static_cast<wxBitmapButton*>( item->GetWindow() );

    return nullptr;
}


void WX_INFOBAR::onShowInfoBar( wxCommandEvent& aEvent )
{
    RemoveAllButtons();
    AddCloseButton();
    ShowMessage( aEvent.GetString(), aEvent.GetInt() );
}


void WX_INFOBAR::onDismissInfoBar( wxCommandEvent& aEvent )
{
    Dismiss();
}


void WX_INFOBAR::onCloseButton( wxCommandEvent& aEvent )
{
    Dismiss();
}


void WX_INFOBAR::onTimer( wxTimerEvent& aEvent )
{
    // Reset and clear the timer
    m_showTimer->Stop();
    m_showTime = 0;

    Dismiss();
}


EDA_INFOBAR_PANEL::EDA_INFOBAR_PANEL( wxWindow* aParent, wxWindowID aId, const wxPoint& aPos,
                                      const wxSize& aSize, long aStyle, const wxString& aName )
         : wxPanel( aParent, aId, aPos, aSize, aStyle, aName )
{
    m_mainSizer = new wxFlexGridSizer( 1, 0, 0 );

    m_mainSizer->SetFlexibleDirection( wxBOTH );
    m_mainSizer->AddGrowableCol( 0, 1 );

    SetSizer( m_mainSizer );
}


void EDA_INFOBAR_PANEL::AddInfoBar( WX_INFOBAR* aInfoBar )
{
    wxASSERT( aInfoBar );

    aInfoBar->Reparent( this );
    m_mainSizer->Add( aInfoBar, 1, wxEXPAND, 0 );
    m_mainSizer->Layout();
}


void EDA_INFOBAR_PANEL::AddOtherItem( wxWindow* aOtherItem )
{
    wxASSERT( aOtherItem );

    aOtherItem->Reparent( this );
    m_mainSizer->Add( aOtherItem, 1, wxEXPAND, 0 );

    m_mainSizer->AddGrowableRow( 1, 1 );
    m_mainSizer->Layout();
}


REPORTER& INFOBAR_REPORTER::Report( const wxString& aText, SEVERITY aSeverity )
{
    m_message.reset( new wxString( aText ) );
    m_severity = aSeverity;
    m_messageSet = true;

    return *this;
}


bool INFOBAR_REPORTER::HasMessage() const
{
    return m_message && !m_message->IsEmpty();
}


void INFOBAR_REPORTER::Finalize()
{
    // Don't do anything if no message was ever given
    if( !m_infoBar || !m_messageSet )
        return;

    // Short circuit if the message is empty and it is already hidden
    if( !HasMessage() && !m_infoBar->IsShownOnScreen() )
        return;

    int icon = wxICON_NONE;

    switch( m_severity )
    {
    case RPT_SEVERITY_UNDEFINED: icon = wxICON_INFORMATION; break;
    case RPT_SEVERITY_INFO:      icon = wxICON_INFORMATION; break;
    case RPT_SEVERITY_EXCLUSION: icon = wxICON_WARNING;     break;
    case RPT_SEVERITY_ACTION:    icon = wxICON_WARNING;     break;
    case RPT_SEVERITY_WARNING:   icon = wxICON_WARNING;     break;
    case RPT_SEVERITY_ERROR:     icon = wxICON_ERROR;       break;
    case RPT_SEVERITY_IGNORE:    icon = wxICON_INFORMATION; break;
    case RPT_SEVERITY_DEBUG:     icon = wxICON_INFORMATION; break;
    }

    if( m_message->EndsWith( wxS( "\n" ) ) )
        *m_message = m_message->Left( m_message->Length() - 1 );

    if( HasMessage() )
        m_infoBar->QueueShowMessage( *m_message, icon );
    else
        m_infoBar->QueueDismiss();
}
