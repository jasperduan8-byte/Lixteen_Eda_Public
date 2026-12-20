/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2007 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

#include <confirm.h>
#include <lixteen_theme_bridge.h>

#include <wx/app.h>
#include <wx/checkbox.h>
#include <wx/choicdlg.h>
#include <wx/control.h>
#include <wx/crt.h>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/dialog.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/richmsgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/stockitem.h>
#include <wx/textctrl.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include <algorithm>
#include <cctype>
#include <functional>
#include <memory>
#include <vector>

static const wxChar traceConfirm[] = wxT( "KICAD_CONFIRM" );

namespace
{

enum class ConfirmTone
{
    Warning,
    Error,
    Question,
    Info
};

enum class ConfirmButtonTone
{
    Neutral,
    Primary,
    DangerSoft
};

wxString StripMnemonicAndExtractAccel( const wxString& aRaw, int& aOutKey )
{
    aOutKey = 0;
    wxString clean;
    clean.Alloc( aRaw.length() );
    for( size_t i = 0; i < aRaw.length(); ++i )
    {
        if( aRaw[i] == wxS( '&' ) && i + 1 < aRaw.length() )
        {
            if( aRaw[i + 1] == wxS( '&' ) )
            {
                clean += wxS( '&' );
                ++i;
            }
            else
            {
                const wxUniChar ch = aRaw[i + 1];
                if( aOutKey == 0 )
                {
                    aOutKey = std::toupper( static_cast<int>( ch.GetValue() ) );
                }
                clean += ch;
                ++i;
            }
        }
        else
        {
            clean += aRaw[i];
        }
    }
    return clean;
}

class ConfirmIconBadge final : public wxControl
{
public:
    ConfirmIconBadge( wxWindow* aParent, ConfirmTone aTone ) :
            wxControl( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER ),
            m_tone( aTone )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        const int sz = FromDIP( 38 );
        SetMinSize( wxSize( sz, sz ) );
        SetMaxSize( wxSize( sz, sz ) );
        Bind( wxEVT_PAINT, &ConfirmIconBadge::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
        {
            return;
        }
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        wxColour bgCol = pal.accentBlueSoftBg;
        wxColour fgCol = pal.accentBlue;
        switch( m_tone )
        {
        case ConfirmTone::Warning:
            bgCol = pal.accentAmberSoftBg;
            fgCol = pal.accentAmber;
            break;
        case ConfirmTone::Error:
            bgCol = pal.accentRedSoftBg;
            fgCol = pal.accentRed;
            break;
        case ConfirmTone::Info:
            bgCol = pal.accentTealSoftBg;
            fgCol = pal.accentTeal;
            break;
        case ConfirmTone::Question:
            bgCol = pal.accentBlueSoftBg;
            fgCol = pal.accentBlue;
            break;
        }

        const double pad = FromDIP( 2 );
        const double d   = std::min( sz.x, sz.y ) - 2.0 * pad;
        gc->SetBrush( gc->CreateBrush( wxBrush( bgCol ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( fgCol, 1.3 ) ) );
        gc->DrawEllipse( pad, pad, d, d );

        const double cx = sz.x * 0.5;
        const double cy = sz.y * 0.5;
        gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( fgCol, 2.2 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );

        if( m_tone == ConfirmTone::Warning )
        {
            gc->StrokeLine( cx, cy - FromDIP( 7 ), cx, cy + FromDIP( 2 ) );
            gc->SetBrush( gc->CreateBrush( wxBrush( fgCol ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawEllipse( cx - FromDIP( 1.5 ), cy + FromDIP( 5 ), FromDIP( 3 ), FromDIP( 3 ) );
        }
        else if( m_tone == ConfirmTone::Error )
        {
            const double r = FromDIP( 5 );
            gc->StrokeLine( cx - r, cy - r, cx + r, cy + r );
            gc->StrokeLine( cx + r, cy - r, cx - r, cy + r );
        }
        else if( m_tone == ConfirmTone::Info )
        {
            gc->SetBrush( gc->CreateBrush( wxBrush( fgCol ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawEllipse( cx - FromDIP( 1.5 ), cy - FromDIP( 7 ), FromDIP( 3 ), FromDIP( 3 ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( fgCol, 2.2 ).Cap( wxCAP_ROUND ) ) );
            gc->StrokeLine( cx, cy - FromDIP( 1 ), cx, cy + FromDIP( 7 ) );
        }
        else
        {
            wxGraphicsPath path = gc->CreatePath();
            const double   r    = FromDIP( 4 );
            constexpr double kPi = 3.14159265358979323846;
            path.MoveToPoint( cx - r, cy - FromDIP( 3.5 ) );
            path.AddArc( cx, cy - FromDIP( 3.5 ), r, kPi, kPi * 0.25, true );
            path.AddLineToPoint( cx, cy + FromDIP( 2.5 ) );
            gc->StrokePath( path );
            gc->SetBrush( gc->CreateBrush( wxBrush( fgCol ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawEllipse( cx - FromDIP( 1.5 ), cy + FromDIP( 5.5 ), FromDIP( 3 ), FromDIP( 3 ) );
        }
    }

    ConfirmTone m_tone = ConfirmTone::Question;
};

class ConfirmActionButton final : public wxControl
{
public:
    ConfirmActionButton( wxWindow* aParent,
                         wxWindowID aId,
                         const wxString& aLabel,
                         ConfirmButtonTone aTone,
                         std::function<void()> aOnClick ) :
            wxControl( aParent, aId, wxDefaultPosition, wxDefaultSize, wxNO_BORDER ),
            m_label( aLabel ),
            m_tone( aTone ),
            m_onClick( std::move( aOnClick ) )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetCursor( wxCursor( wxCURSOR_HAND ) );
        Bind( wxEVT_PAINT, &ConfirmActionButton::onPaint, this );
        Bind( wxEVT_ENTER_WINDOW, [this]( wxMouseEvent& ) { m_hover = true; Refresh(); } );
        Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& ) { m_hover = false; m_down = false; Refresh(); } );
        Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& ) { m_down = true; Refresh(); } );
        Bind( wxEVT_LEFT_UP, [this]( wxMouseEvent& e )
        {
            const bool inside = wxRect( GetClientSize() ).Contains( e.GetPosition() );
            const bool fire   = m_down && inside;
            m_down            = false;
            Refresh();
            if( fire && m_onClick )
                m_onClick();
        } );
    }

    ConfirmButtonTone GetTone() const { return m_tone; }

protected:
    wxSize DoGetBestSize() const override
    {
        wxClientDC dc( const_cast<ConfirmActionButton*>( this ) );
        wxFont     f = GetFont();
        if( !f.IsOk() )
            f = *wxNORMAL_FONT;
        f.SetPointSize( std::max( 10, f.GetPointSize() + 1 ) );
        f.SetWeight( wxFONTWEIGHT_BOLD );
        dc.SetFont( f );
        int w = 0, h = 0;
        dc.GetTextExtent( m_label, &w, &h );
        return wxSize( std::max( FromDIP( 96 ), w + FromDIP( 32 ) ), FromDIP( 36 ) );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        wxColour fill   = pal.btnCapsuleBg;
        wxColour border = pal.btnCapsuleBorder;
        wxColour fg     = pal.textPrimary;

        if( m_tone == ConfirmButtonTone::Primary )
        {
            fill   = pal.accentBlue;
            border = pal.accentBlue;
            fg     = *wxWHITE;
            if( m_down )
                fill = pal.accentBlue.ChangeLightness( 84 );
            else if( m_hover )
                fill = pal.accentBlue.ChangeLightness( 112 );
        }
        else if( m_tone == ConfirmButtonTone::DangerSoft )
        {
            fill   = m_down ? pal.btnPressBg : ( m_hover ? pal.accentRedSoftBg.ChangeLightness( 94 ) : pal.accentRedSoftBg );
            border = pal.accentRed;
            fg     = pal.accentRedSoftFg;
        }
        else
        {
            if( m_down )
                fill = pal.btnPressBg;
            else if( m_hover )
                fill = pal.btnHoverBg;
        }

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        const double rad = FromDIP( 7 );

        if( m_tone == ConfirmButtonTone::Primary )
        {
            if( !pal.dark && !m_down )
            {
                gc->SetBrush( wxBrush( wxColour( fill.Red(), fill.Green(), fill.Blue(), 38 ) ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( 0.5, 1.4, sz.x - 1.0, sz.y - 1.5, rad );
            }
            gc->SetBrush( gc->CreateLinearGradientBrush(
                    0.5, 0.5, 0.5, sz.y - 0.5,
                    fill.ChangeLightness( m_down ? 96 : 112 ),
                    fill.ChangeLightness( m_down ? 104 : 93 ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.5, rad );
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( wxPen( wxColour( 255, 255, 255, m_down ? 24 : 64 ), 1.0 ) );
            gc->DrawRoundedRectangle( 1.0, 1.0, sz.x - 2.0, sz.y - 2.5, std::max( 2.0, rad - 0.5 ) );
        }
        else if( m_tone == ConfirmButtonTone::DangerSoft )
        {
            gc->SetBrush( gc->CreateBrush( wxBrush( fill ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.0, rad );
        }
        else
        {
            if( !pal.dark && !m_down )
            {
                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( wxPen( wxColour( 0, 0, 0, 16 ), 1.0 ) );
                gc->DrawRoundedRectangle( 0.5, 1.3, sz.x - 1.0, sz.y - 1.5, rad );
            }
            gc->SetBrush( gc->CreateBrush( wxBrush( fill ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( border, 1.0 ) ) );
            gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.5, rad );
        }

        wxFont f = GetFont();
        if( !f.IsOk() )
            f = *wxNORMAL_FONT;
        f.SetPointSize( std::max( 10, f.GetPointSize() + 1 ) );
        f.SetWeight( wxFONTWEIGHT_BOLD );
        gc->SetFont( f, fg );
        double tw = 0.0, th = 0.0;
        gc->GetTextExtent( m_label, &tw, &th );
        gc->DrawText( m_label, ( sz.x - tw ) * 0.5, ( sz.y - th ) * 0.5 );
    }

    wxString              m_label;
    ConfirmButtonTone     m_tone = ConfirmButtonTone::Neutral;
    std::function<void()> m_onClick;
    bool                  m_hover = false;
    bool                  m_down  = false;
};

wxWindow* SafeDialogParent( wxWindow* aParent )
{
    if( aParent )
    {
        if( wxWindow* top = wxGetTopLevelParent( aParent ) )
            return top;
    }
    return wxTheApp ? wxTheApp->GetTopWindow() : nullptr;
}

class LIXTEEN_CONFIRM_DIALOG final : public wxDialog
{
public:
    struct Spec
    {
        wxString    title;
        wxString    message;
        wxString    extendedMessage;
        wxString    yesOrOkLabel;
        wxString    noLabel;
        wxString    cancelLabel;
        ConfirmTone tone          = ConfirmTone::Question;
        bool        hasYesNo      = false;
        bool        hasCancel     = false;
        bool        dangerNoBtn   = false;
        bool        showApplyAll  = false;
        wxString    applyAllLabel;
        bool        applyAllInit  = false;
        bool        stayOnTop     = false;
        int         defaultRetId  = wxID_OK;
        int         cancelRetId   = wxID_CANCEL;
    };

    LIXTEEN_CONFIRM_DIALOG( wxWindow* aParent, const Spec& aSpec ) :
            wxDialog( SafeDialogParent( aParent ), wxID_ANY, aSpec.title,
                      wxDefaultPosition, wxDefaultSize,
                      wxDEFAULT_DIALOG_STYLE | ( aSpec.stayOnTop ? wxSTAY_ON_TOP : 0 ) ),
            m_spec( aSpec )
    {
        SetName( wxS( "LixteenCustomStyledDialog" ) );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        SetBackgroundColour( pal.chromeBg );
        SetForegroundColour( pal.textPrimary );

        auto* root = new wxBoxSizer( wxVERTICAL );
        auto* body = new wxBoxSizer( wxHORIZONTAL );

        auto* badge = new ConfirmIconBadge( this, m_spec.tone );
        body->Add( badge, 0, wxTOP | wxRIGHT, FromDIP( 14 ) );

        auto* textCol = new wxBoxSizer( wxVERTICAL );

        auto* msgLbl = new wxStaticText( this, wxID_ANY, m_spec.message );
        wxFont mf = msgLbl->GetFont();
        mf.SetPointSize( std::max( 12, mf.GetPointSize() + 3 ) );
        mf.SetWeight( wxFONTWEIGHT_BOLD );
        msgLbl->SetFont( mf );
        msgLbl->SetForegroundColour( pal.textPrimary );
        msgLbl->SetBackgroundColour( pal.chromeBg );
        msgLbl->Wrap( FromDIP( 420 ) );
        textCol->Add( msgLbl, 0, wxEXPAND | wxBOTTOM,
                      m_spec.extendedMessage.IsEmpty() ? FromDIP( 4 ) : FromDIP( 8 ) );

        if( !m_spec.extendedMessage.IsEmpty() )
        {
            wxString trimmedExt = m_spec.extendedMessage;
            trimmedExt.Trim( true ).Trim( false );
            if( trimmedExt.Length() > 260 )
            {
                m_detailBox = new wxTextCtrl(
                        this, wxID_ANY, trimmedExt, wxDefaultPosition,
                        wxSize( FromDIP( 420 ), FromDIP( 110 ) ),
                        wxTE_MULTILINE | wxTE_READONLY | wxBORDER_NONE );
                m_detailBox->SetBackgroundColour( pal.surfaceBg );
                m_detailBox->SetForegroundColour( pal.textPrimary );
                textCol->Add( m_detailBox, 1, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );
            }
            else
            {
                auto* extLbl = new wxStaticText( this, wxID_ANY, trimmedExt );
                wxFont ef = extLbl->GetFont();
                ef.SetPointSize( std::max( 10, ef.GetPointSize() + 1 ) );
                ef.SetWeight( wxFONTWEIGHT_SEMIBOLD );
                extLbl->SetFont( ef );
                extLbl->SetForegroundColour( pal.textSecondary );
                extLbl->SetBackgroundColour( pal.chromeBg );
                extLbl->Wrap( FromDIP( 440 ) );
                textCol->Add( extLbl, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );
            }
        }

        if( m_spec.showApplyAll )
        {
            int unusedKey = 0;
            m_applyAllCheck = new wxCheckBox(
                    this, wxID_ANY,
                    StripMnemonicAndExtractAccel(
                            m_spec.applyAllLabel.IsEmpty() ? _( "&Apply to all" )
                                                           : m_spec.applyAllLabel,
                            unusedKey ) );
            m_applyAllCheck->SetValue( m_spec.applyAllInit );
            wxFont af = m_applyAllCheck->GetFont();
            af.SetPointSize( std::max( 10, af.GetPointSize() + 1 ) );
            af.SetWeight( wxFONTWEIGHT_BOLD );
            m_applyAllCheck->SetFont( af );
            m_applyAllCheck->SetForegroundColour( pal.textPrimary );
            m_applyAllCheck->SetBackgroundColour( pal.chromeBg );
            textCol->Add( m_applyAllCheck, 0, wxTOP, FromDIP( 4 ) );
        }

        body->Add( textCol, 1, wxEXPAND );
        root->Add( body, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 18 ) );

        auto* divider = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxNO_BORDER );
        divider->SetName( wxS( "LixteenHairline" ) );
        divider->SetBackgroundColour( pal.hairline );
        root->Add( divider, 0, wxEXPAND | wxTOP | wxLEFT | wxRIGHT, FromDIP( 14 ) );

        auto* btnRow = new wxBoxSizer( wxHORIZONTAL );
        btnRow->AddStretchSpacer( 1 );

        auto addActionBtn = [&]( int aRetId, const wxString& aRawLbl, ConfirmButtonTone aTone )
        {
            int            accel = 0;
            const wxString clean = StripMnemonicAndExtractAccel( aRawLbl, accel );
            auto*          btn   = new ConfirmActionButton(
                    this, aRetId, clean, aTone,
                    [this, aRetId]() { finishWithCode( aRetId ); } );
            btnRow->Add( btn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 8 ) );
            m_buttons.push_back( { aRetId, accel, btn } );
        };

        if( m_spec.hasYesNo )
        {
            addActionBtn( wxID_YES,
                          m_spec.yesOrOkLabel.IsEmpty() ? _( "&Yes" ) : m_spec.yesOrOkLabel,
                          ConfirmButtonTone::Primary );
            addActionBtn( wxID_NO,
                          m_spec.noLabel.IsEmpty() ? _( "&No" ) : m_spec.noLabel,
                          m_spec.dangerNoBtn ? ConfirmButtonTone::DangerSoft
                                             : ConfirmButtonTone::Neutral );
            if( m_spec.hasCancel )
            {
                addActionBtn( wxID_CANCEL,
                              m_spec.cancelLabel.IsEmpty() ? _( "取消" ) : m_spec.cancelLabel,
                              ConfirmButtonTone::Neutral );
            }
        }
        else
        {
            addActionBtn( wxID_OK,
                          m_spec.yesOrOkLabel.IsEmpty() ? _( "确定" ) : m_spec.yesOrOkLabel,
                          ConfirmButtonTone::Primary );
            if( m_spec.hasCancel )
            {
                addActionBtn( wxID_CANCEL,
                              m_spec.cancelLabel.IsEmpty() ? _( "取消" ) : m_spec.cancelLabel,
                              ConfirmButtonTone::Neutral );
            }
        }

        root->Add( btnRow, 0, wxEXPAND | wxALL, FromDIP( 14 ) );

        SetSizerAndFit( root );
        CentreOnParent();
        LixteenApplyWindowChromeTheme( this );
        LixteenSyncMswControlSubtree( this );

        Bind( wxEVT_CHAR_HOOK, &LIXTEEN_CONFIRM_DIALOG::onCharHook, this );
        Bind( wxEVT_CLOSE_WINDOW, [this]( wxCloseEvent& ) { finishWithCode( m_spec.cancelRetId ); } );
    }

    bool IsApplyAllChecked() const
    {
        return m_applyAllCheck && m_applyAllCheck->GetValue();
    }

    size_t ButtonCount() const { return m_buttons.size(); }

private:
    void finishWithCode( int aCode )
    {
        if( IsModal() )
            EndModal( aCode );
        else
            Show( false );
    }

    void onCharHook( wxKeyEvent& aEvent )
    {
        const int code = aEvent.GetKeyCode();
        if( code == WXK_RETURN || code == WXK_NUMPAD_ENTER )
        {
            finishWithCode( m_spec.defaultRetId );
            return;
        }
        if( code == WXK_ESCAPE )
        {
            finishWithCode( m_spec.cancelRetId );
            return;
        }
        if( code >= 'A' && code <= 'Z' )
        {
            for( const auto& entry : m_buttons )
            {
                if( entry.accelKey == code )
                {
                    finishWithCode( entry.retId );
                    return;
                }
            }
        }
        aEvent.Skip();
    }

    struct BtnEntry
    {
        int                  retId    = wxID_OK;
        int                  accelKey = 0;
        ConfirmActionButton* btn      = nullptr;
    };

    Spec                  m_spec;
    wxCheckBox*           m_applyAllCheck = nullptr;
    wxTextCtrl*           m_detailBox     = nullptr;
    std::vector<BtnEntry> m_buttons;
};

}  // namespace


bool AskOverrideLock( wxWindow* aParent, const wxString& aMessage )
{
    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title           = _( "File Open Warning" );
    spec.message         = aMessage;
    spec.extendedMessage = _( "Interleaved saves may produce very unexpected results." );
    spec.yesOrOkLabel    = _( "&Cancel" );
    spec.noLabel         = _( "&Open Anyway" );
    spec.hasYesNo        = true;
    spec.hasCancel       = false;
    spec.tone            = ConfirmTone::Warning;
    spec.defaultRetId    = wxID_YES;
    spec.cancelRetId     = wxID_YES;

    LIXTEEN_CONFIRM_DIALOG dlg( aParent, spec );
    return dlg.ShowModal() == wxID_NO;
}


int UnsavedChangesDialog( wxWindow* parent, const wxString& aMessage, bool* aApplyToAll )
{
    static bool s_apply_to_all = false;

    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title           = _( "Save Changes?" );
    spec.message         = aMessage;
    spec.extendedMessage = _( "If you don't save, all your changes will be permanently lost." );
    spec.yesOrOkLabel    = _( "&Save" );
    spec.noLabel         = _( "&Discard Changes" );
    spec.cancelLabel     = _( "取消" );
    spec.hasYesNo        = true;
    spec.hasCancel       = true;
    spec.dangerNoBtn     = true;
    spec.tone            = ConfirmTone::Warning;
    spec.showApplyAll    = ( aApplyToAll != nullptr );
    spec.applyAllLabel   = _( "&Apply to all" );
    spec.applyAllInit    = s_apply_to_all;
    spec.defaultRetId    = wxID_YES;
    spec.cancelRetId     = wxID_CANCEL;

    LIXTEEN_CONFIRM_DIALOG dlg( parent, spec );
    const int              ret = dlg.ShowModal();

    if( aApplyToAll )
    {
        *aApplyToAll   = dlg.IsApplyAllChecked();
        s_apply_to_all = dlg.IsApplyAllChecked();
    }

    return ret;
}


int UnsavedChangesDialog( wxWindow* parent, const wxString& aMessage )
{
    return UnsavedChangesDialog( parent, aMessage, nullptr );
}


bool ConfirmRevertDialog( wxWindow* parent, const wxString& aMessage )
{
    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title           = _( "确认恢复" );
    spec.message         = aMessage;
    spec.extendedMessage = _( "Your current changes will be permanently lost." );
    spec.yesOrOkLabel    = _( "&Revert" );
    spec.cancelLabel     = _( "&Cancel" );
    spec.hasYesNo        = false;
    spec.hasCancel       = true;
    spec.tone            = ConfirmTone::Warning;
    spec.defaultRetId    = wxID_OK;
    spec.cancelRetId     = wxID_CANCEL;

    LIXTEEN_CONFIRM_DIALOG dlg( parent, spec );
    return dlg.ShowModal() == wxID_OK;
}


static int g_lastUnsavedChangesResult = -1;

bool HandleUnsavedChanges( wxWindow* aParent, const wxString& aMessage,
                           const std::function<bool()>& aSaveFunction )
{
    g_lastUnsavedChangesResult = UnsavedChangesDialog( aParent, aMessage );
    switch( g_lastUnsavedChangesResult )
    {
    case wxID_YES:    return aSaveFunction();
    case wxID_NO:     return true;
    default:
    case wxID_CANCEL: return false;
    }
}

int GetLastUnsavedChangesResponse()
{
    return g_lastUnsavedChangesResult;
}


int OKOrCancelDialog( wxWindow* aParent, const wxString& aWarning, const wxString& aMessage,
                      const wxString& aDetailedMessage, const wxString& aOKLabel,
                      const wxString& aCancelLabel, bool* aApplyToAll )
{
    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title           = aWarning;
    spec.message         = aMessage;
    spec.extendedMessage = aDetailedMessage;
    spec.yesOrOkLabel    = aOKLabel.IsEmpty() ? _( "&OK" ) : aOKLabel;
    spec.cancelLabel     = aCancelLabel.IsEmpty() ? _( "&Cancel" ) : aCancelLabel;
    spec.hasYesNo        = false;
    spec.hasCancel       = true;
    spec.tone            = ConfirmTone::Warning;
    spec.showApplyAll    = ( aApplyToAll != nullptr );
    spec.applyAllLabel   = _( "&Apply to all" );
    spec.applyAllInit    = true;
    spec.defaultRetId    = wxID_OK;
    spec.cancelRetId     = wxID_CANCEL;

    LIXTEEN_CONFIRM_DIALOG dlg( aParent, spec );
    const int              ret = dlg.ShowModal();

    if( aApplyToAll )
        *aApplyToAll = dlg.IsApplyAllChecked();

    return ret;
}


void DisplayError( wxWindow* aParent, const wxString& aText )
{
    if( !wxTheApp || !wxTheApp->IsMainLoopRunning() )
    {
        wxLogError( "%s", aText );
        return;
    }

    if( !wxTheApp->IsGUI() )
    {
        wxFprintf( stderr, aText );
        return;
    }

    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title        = _( "Error" );
    spec.message      = aText;
    spec.yesOrOkLabel = _( "确定" );
    spec.hasYesNo     = false;
    spec.hasCancel    = false;
    spec.tone         = ConfirmTone::Error;
    spec.stayOnTop    = true;
    spec.defaultRetId = wxID_OK;
    spec.cancelRetId  = wxID_OK;

    LIXTEEN_CONFIRM_DIALOG dlg( aParent, spec );
    dlg.ShowModal();
}


void DisplayErrorMessage( wxWindow* aParent, const wxString& aText, const wxString& aExtraInfo )
{
    if( !wxTheApp || !wxTheApp->IsMainLoopRunning() )
    {
        wxLogError( "%s %s", aText, aExtraInfo );
        return;
    }

    if( !wxTheApp->IsGUI() )
    {
        wxFprintf( stderr, aText );
        return;
    }

    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title           = _( "Error" );
    spec.message         = aText;
    spec.extendedMessage = aExtraInfo;
    spec.yesOrOkLabel    = _( "确定" );
    spec.hasYesNo        = false;
    spec.hasCancel       = false;
    spec.tone            = ConfirmTone::Error;
    spec.stayOnTop       = true;
    spec.defaultRetId    = wxID_OK;
    spec.cancelRetId     = wxID_OK;

    LIXTEEN_CONFIRM_DIALOG dlg( aParent, spec );
    dlg.ShowModal();
}


void DisplayInfoMessage( wxWindow* aParent, const wxString& aMessage, const wxString& aExtraInfo )
{
    if( !wxTheApp || !wxTheApp->GetTopWindow() )
    {
        wxLogTrace( traceConfirm, wxS( "%s %s" ), aMessage, aExtraInfo );
        return;
    }

    if( !wxTheApp->IsGUI() )
    {
        wxFprintf( stdout, "%s %s", aMessage, aExtraInfo );
        return;
    }

    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title           = _( "Information" );
    spec.message         = aMessage;
    spec.extendedMessage = aExtraInfo;
    spec.yesOrOkLabel    = _( "确定" );
    spec.hasYesNo        = false;
    spec.hasCancel       = false;
    spec.tone            = ConfirmTone::Info;
    spec.stayOnTop       = true;
    spec.defaultRetId    = wxID_OK;
    spec.cancelRetId     = wxID_OK;

    LIXTEEN_CONFIRM_DIALOG dlg( aParent, spec );
    dlg.ShowModal();
}


bool IsOK( wxWindow* aParent, const wxString& aMessage )
{
    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title        = _( "Confirmation" );
    spec.message      = aMessage;
    spec.yesOrOkLabel = _( "&Yes" );
    spec.cancelLabel  = _( "&No" );
    spec.hasYesNo     = false;
    spec.hasCancel    = true;
    spec.tone         = ConfirmTone::Question;
    spec.stayOnTop    = true;
    spec.defaultRetId = wxID_OK;
    spec.cancelRetId  = wxID_CANCEL;

    LIXTEEN_CONFIRM_DIALOG dlg( aParent, spec );
    return dlg.ShowModal() == wxID_OK;
}


int SelectSingleOption( wxWindow* aParent, const wxString& aTitle,
                        const wxString& aMessage, const wxArrayString& aOptions )
{
    wxSingleChoiceDialog dlg( SafeDialogParent( aParent ), aMessage, aTitle, aOptions );
    LixteenApplyWindowChromeTheme( &dlg );
    LixteenApplyRecursiveDialogTheme( &dlg, true );

    if( dlg.ShowModal() != wxID_OK )
        return -1;

    return dlg.GetSelection();
}


int LixteenShowMessageBox( const wxString& aMessage,
                           const wxString& aCaption,
                           long            aStyle,
                           wxWindow*       aParent )
{
    const bool isYesNo     = ( aStyle & wxYES_NO ) != 0;
    const bool hasCancel   = ( aStyle & wxCANCEL ) != 0;
    const bool isError     = ( aStyle & wxICON_ERROR ) != 0;
    const bool isWarning   = ( aStyle & ( wxICON_WARNING | wxICON_EXCLAMATION ) ) != 0;
    const bool isQuestion  = ( aStyle & wxICON_QUESTION ) != 0;

    if( !wxTheApp || !wxTheApp->IsGUI() || !wxTheApp->IsMainLoopRunning() )
    {
        if( isError )
            wxLogError( "%s: %s", aCaption, aMessage );
        else if( isWarning )
            wxLogWarning( "%s: %s", aCaption, aMessage );
        else
            wxLogMessage( "%s: %s", aCaption, aMessage );

        if( isYesNo )
            return ( aStyle & wxNO_DEFAULT ) ? wxNO : wxYES;
        return wxOK;
    }

    LIXTEEN_CONFIRM_DIALOG::Spec spec;
    spec.title = aCaption.IsEmpty() ? wxString::FromUTF8( "Lixteen EDA" ) : aCaption;
    spec.message = aMessage;

    if( isError )
        spec.tone = ConfirmTone::Error;
    else if( isWarning )
        spec.tone = ConfirmTone::Warning;
    else if( isQuestion || isYesNo )
        spec.tone = ConfirmTone::Question;
    else
        spec.tone = ConfirmTone::Info;

    spec.stayOnTop = true;

    if( isYesNo )
    {
        spec.hasYesNo     = true;
        spec.hasCancel    = hasCancel;
        spec.yesOrOkLabel = wxString::FromUTF8( "是(&Y)" );
        spec.noLabel      = wxString::FromUTF8( "否(&N)" );
        spec.cancelLabel  = wxString::FromUTF8( "取消" );
        spec.defaultRetId = ( aStyle & wxNO_DEFAULT ) ? wxID_NO : wxID_YES;
        spec.cancelRetId  = hasCancel ? wxID_CANCEL : wxID_NO;
    }
    else
    {
        spec.hasYesNo     = false;
        spec.hasCancel    = hasCancel;
        spec.yesOrOkLabel = wxString::FromUTF8( "确定" );
        spec.cancelLabel  = wxString::FromUTF8( "取消" );
        spec.defaultRetId = ( hasCancel && ( aStyle & wxCANCEL_DEFAULT ) ) ? wxID_CANCEL : wxID_OK;
        spec.cancelRetId  = hasCancel ? wxID_CANCEL : wxID_OK;
    }

    LIXTEEN_CONFIRM_DIALOG dlg( aParent, spec );
    const int ret = dlg.ShowModal();

    if( ret == wxID_YES )
        return wxYES;
    if( ret == wxID_NO )
        return wxNO;
    if( ret == wxID_CANCEL )
        return hasCancel ? wxCANCEL : ( isYesNo ? wxNO : wxOK );
    return isYesNo ? wxYES : wxOK;
}


