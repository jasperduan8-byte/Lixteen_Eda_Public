/*
 * Lixteen EDA — Pro Schematic Zero-Modal Floating UI Bars & Smart Paste Dialog
 *   - FloatingSymbolPlaceBar: Tab inline Ref/Value/Footprint/Preset bar during PlaceSymbol
 *   - FloatingTextBar + ShowInPlaceTextEditor: Zero-modal schematic text placement & edit
 *   - ShowSmartPasteDialog: Smart Paste (Ctrl+Shift+V) multiline signal -> label/stub array
 */

#ifndef LIXTEEN_SCH_PRO_UI_H
#define LIXTEEN_SCH_PRO_UI_H

#include <tools/sch_lixteen_inline_bars.h>
#include <tools/sch_lixteen_pro_helpers.h>

#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/radiobox.h>
#include <wx/spinctrl.h>

#include <sch_text.h>

namespace lixteen::sch_ui
{

// ============================================================================
// 1. Floating Symbol Placement Bar (Tab inline edit during PlaceSymbol)
// ============================================================================
class FloatingSymbolPlaceBar : public wxFrame
{
public:
    struct Callbacks
    {
        std::function<void( const wxString& )> onRefChanged;
        std::function<void( const wxString& )> onValueChanged;
        std::function<void( const wxString& )> onFootprintChanged;
        std::function<void( int )>             onUnitChanged;
        std::function<void()>                  onRotate;
        std::function<void()>                  onMirrorX;
        std::function<void()>                  onOpenFullProps;
        std::function<void()>                  onCancel;
    };

    FloatingSymbolPlaceBar( SCH_EDIT_FRAME* aFrame, Callbacks aCallbacks ) :
            wxFrame( wxGetTopLevelParent( aFrame ), wxID_ANY, wxEmptyString, wxDefaultPosition,
                     wxDefaultSize, wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR | wxBORDER_NONE ),
            m_frame( aFrame ),
            m_topParent( wxGetTopLevelParent( aFrame ) ),
            m_callbacks( std::move( aCallbacks ) ),
            m_pal( MakeInlineBarPalette( IsCanvasDarkTheme( aFrame ) ) )
    {
        SetDoubleBuffered( true );
        SetBackgroundColour( m_pal.bg );

        wxPanel* root = new wxPanel( this, wxID_ANY );
        root->SetDoubleBuffered( true );
        root->SetBackgroundColour( m_pal.bg );
        root->Bind( wxEVT_PAINT, [this, root]( wxPaintEvent& )
        {
            wxPaintDC dc( root );
            dc.SetBackground( wxBrush( m_pal.bg ) );
            dc.Clear();
            dc.SetPen( wxPen( m_pal.border, 1 ) );
            dc.SetBrush( *wxTRANSPARENT_BRUSH );
            dc.DrawRectangle( root->GetClientRect() );
        } );

        auto* outer = new wxBoxSizer( wxVERTICAL );
        auto* row1  = new wxBoxSizer( wxHORIZONTAL );

        wxPanel* badge = new wxPanel( root, wxID_ANY );
        badge->SetBackgroundColour( m_pal.accentBg );
        auto* bs = new wxBoxSizer( wxHORIZONTAL );
        wxStaticText* badgeLbl = new wxStaticText( badge, wxID_ANY, wxString::FromUTF8( "放置器件" ) );
        badgeLbl->SetForegroundColour( m_pal.accentFg );
        wxFont bf = badgeLbl->GetFont();
        bf.MakeBold();
        badgeLbl->SetFont( bf );
        bs->Add( badgeLbl, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 8 ) );
        badge->SetSizer( bs );
        row1->Add( badge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP( 5 ) );

        auto addField = [&]( const char* aCap, int aWidthDip ) -> wxTextCtrl*
        {
            wxStaticText* cap = new wxStaticText( root, wxID_ANY, wxString::FromUTF8( aCap ) );
            cap->SetForegroundColour( m_pal.subText );
            row1->Add( cap, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 7 ) );
            auto* ctrl = new wxTextCtrl( root, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                         FromDIP( wxSize( aWidthDip, 24 ) ), wxTE_PROCESS_ENTER );
            ctrl->SetBackgroundColour( m_pal.inputBg );
            ctrl->SetForegroundColour( m_pal.text );
            row1->Add( ctrl, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 3 ) );
            return ctrl;
        };

        m_refCtrl = addField( "位号:", 58 );
        m_valCtrl = addField( "数值:", 96 );
        m_fpCtrl  = addField( "封装:", 118 );

        m_unitCap = new wxStaticText( root, wxID_ANY, wxString::FromUTF8( "单元:" ) );
        m_unitCap->SetForegroundColour( m_pal.subText );
        row1->Add( m_unitCap, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );

        m_unitChoice = new wxChoice( root, wxID_ANY, wxDefaultPosition, FromDIP( wxSize( 68, 25 ) ) );
        row1->Add( m_unitChoice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 3 ) );

        auto makeBtn = [&]( const char* aTxt, const char* aTip, int aMinW ) -> wxButton*
        {
            auto* b = new wxButton( root, wxID_ANY, wxString::FromUTF8( aTxt ), wxDefaultPosition,
                                    FromDIP( wxSize( aMinW, 25 ) ), wxBORDER_SIMPLE );
            b->SetBackgroundColour( m_pal.bg );
            b->SetForegroundColour( m_pal.text );
            b->SetToolTip( wxString::FromUTF8( aTip ) );
            return b;
        };

        wxButton* btnRot   = makeBtn( "↻", "旋转 90° (Space / R)", 30 );
        wxButton* btnMir   = makeBtn( "⇄", "水平翻转 (X)", 30 );
        wxButton* btnProps = makeBtn( "属性", "完整器件属性对话框", 54 );
        wxButton* btnClose = new wxButton( root, wxID_ANY, wxS( "×" ), wxDefaultPosition,
                                           FromDIP( wxSize( 24, 24 ) ), wxBORDER_NONE );
        btnClose->SetBackgroundColour( m_pal.bg );
        btnClose->SetForegroundColour( m_pal.subText );

        row1->Add( btnRot, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );
        row1->Add( btnMir, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 3 ) );
        row1->Add( btnProps, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 3 ) );
        row1->Add( btnClose, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 5 ) );
        outer->Add( row1, 0, wxEXPAND );

        // Optional quick R/C value preset row (dynamically shown for R/C/L symbols)
        m_presetPanel = new wxPanel( root, wxID_ANY );
        m_presetPanel->SetBackgroundColour( m_pal.bg );
        m_presetSizer = new wxBoxSizer( wxHORIZONTAL );
        m_presetPanel->SetSizer( m_presetSizer );
        outer->Add( m_presetPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 4 ) );
        m_presetPanel->Hide();

        LixteenApplyUiFontToWindowTree( root );
        badgeLbl->SetFont( badgeLbl->GetFont().Bold() );
        btnProps->SetMinSize( wxSize( std::max( FromDIP( 54 ), btnProps->GetBestSize().x + FromDIP( 10 ) ), FromDIP( 25 ) ) );

        root->SetSizer( outer );
        auto* frameSizer = new wxBoxSizer( wxVERTICAL );
        frameSizer->Add( root, 1, wxEXPAND );
        SetSizerAndFit( frameSizer );
        ApplyRoundedWindowCorners( this );
        RepositionOverCanvas();

        if( m_topParent )
        {
            m_topParent->Bind( wxEVT_MOVE, &FloatingSymbolPlaceBar::onParentMove, this );
            m_topParent->Bind( wxEVT_SIZE, &FloatingSymbolPlaceBar::onParentSize, this );
        }

        m_refCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& )
        {
            if( !m_suppress && m_callbacks.onRefChanged )
                m_callbacks.onRefChanged( m_refCtrl->GetValue().Trim( true ).Trim( false ) );
        } );
        m_valCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& )
        {
            if( !m_suppress && m_callbacks.onValueChanged )
                m_callbacks.onValueChanged( m_valCtrl->GetValue().Trim( true ).Trim( false ) );
        } );
        m_fpCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& )
        {
            if( !m_suppress && m_callbacks.onFootprintChanged )
                m_callbacks.onFootprintChanged( m_fpCtrl->GetValue().Trim( true ).Trim( false ) );
        } );

        auto fireSymCancelOnce = [this]()
        {
            if( m_cancelDispatched )
                return;
            m_cancelDispatched = true;
            ReturnFocusToCanvas();
            if( m_callbacks.onCancel )
                m_callbacks.onCancel();
        };

        auto bindReturn = [this, fireSymCancelOnce]( wxTextCtrl* aCtrl )
        {
            aCtrl->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& ) { ReturnFocusToCanvas(); } );
            aCtrl->Bind( wxEVT_KEY_DOWN, [fireSymCancelOnce]( wxKeyEvent& aEvt )
            {
                if( aEvt.GetKeyCode() == WXK_ESCAPE )
                {
                    fireSymCancelOnce();
                    return;
                }
                aEvt.Skip();
            } );
        };
        bindReturn( m_refCtrl );
        bindReturn( m_valCtrl );
        bindReturn( m_fpCtrl );

        m_unitChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            if( !m_suppress && m_callbacks.onUnitChanged )
                m_callbacks.onUnitChanged( m_unitChoice->GetSelection() + 1 );
            ReturnFocusToCanvas();
        } );

        btnRot->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( m_callbacks.onRotate )
                m_callbacks.onRotate();
            ReturnFocusToCanvas();
        } );
        btnMir->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( m_callbacks.onMirrorX )
                m_callbacks.onMirrorX();
            ReturnFocusToCanvas();
        } );
        btnProps->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( m_callbacks.onOpenFullProps )
                m_callbacks.onOpenFullProps();
        } );
        btnClose->Bind( wxEVT_BUTTON, [fireSymCancelOnce]( wxCommandEvent& )
        {
            fireSymCancelOnce();
        } );

        Bind( wxEVT_CHAR_HOOK, [this, fireSymCancelOnce]( wxKeyEvent& aEvt )
        {
            const int code = aEvt.GetKeyCode();
            if( code == WXK_ESCAPE )
            {
                fireSymCancelOnce();
                return;
            }
            if( code == WXK_RETURN || code == WXK_NUMPAD_ENTER )
            {
                ReturnFocusToCanvas();
                return;
            }
            aEvt.Skip();
        } );
    }

    ~FloatingSymbolPlaceBar() override
    {
        if( m_topParent )
        {
            m_topParent->Unbind( wxEVT_MOVE, &FloatingSymbolPlaceBar::onParentMove, this );
            m_topParent->Unbind( wxEVT_SIZE, &FloatingSymbolPlaceBar::onParentSize, this );
        }
    }

    void SyncFromSymbol( const SCH_SYMBOL* aSym, const SCH_SHEET_PATH* aSheet )
    {
        if( !aSym )
            return;

        m_suppress = true;
        const wxString ref = aSheet ? aSym->GetRef( aSheet, false ) : aSym->GetField( FIELD_T::REFERENCE )->GetText();
        const wxString val = aSym->GetField( FIELD_T::VALUE ) ? aSym->GetField( FIELD_T::VALUE )->GetText() : wxString();
        const wxString fp  = aSym->GetField( FIELD_T::FOOTPRINT ) ? aSym->GetField( FIELD_T::FOOTPRINT )->GetText() : wxString();

        if( m_refCtrl ) m_refCtrl->ChangeValue( ref );
        if( m_valCtrl ) m_valCtrl->ChangeValue( val );
        if( m_fpCtrl )  m_fpCtrl->ChangeValue( fp );

        const int unitCount = aSym->GetUnitCount();
        const bool multiUnit = unitCount > 1;
        if( m_unitCap ) m_unitCap->Show( multiUnit );
        if( m_unitChoice )
        {
            m_unitChoice->Show( multiUnit );
            if( multiUnit )
            {
                m_unitChoice->Clear();
                for( int u = 1; u <= unitCount; ++u )
                    m_unitChoice->Append( wxString::Format( wxS( "%c" ), static_cast<char>( 'A' + ( u - 1 ) ) ) );
                m_unitChoice->SetSelection( std::clamp( aSym->GetUnit() - 1, 0, unitCount - 1 ) );
            }
        }

        // Populate quick value preset chips for R / C / L parts
        const wxString refUp = ref.Upper();
        std::vector<const char*> presets;
        if( refUp.StartsWith( wxS( "R" ) ) )
            presets = { "0R", "100R", "1k", "4.7k", "10k", "47k", "100k" };
        else if( refUp.StartsWith( wxS( "C" ) ) )
            presets = { "22pF", "100nF", "1uF", "4.7uF", "10uF", "22uF" };
        else if( refUp.StartsWith( wxS( "L" ) ) || refUp.StartsWith( wxS( "FB" ) ) )
            presets = { "1uH", "2.2uH", "4.7uH", "10uH", "22uH" };

        if( m_presetPanel && m_presetSizer )
        {
            m_presetPanel->DestroyChildren();
            m_presetSizer->Clear( false );

            if( !presets.empty() )
            {
                wxStaticText* cap = new wxStaticText( m_presetPanel, wxID_ANY, wxString::FromUTF8( "常用值:" ) );
                cap->SetForegroundColour( m_pal.subText );
                wxFont hf = cap->GetFont();
                hf.SetPointSize( std::max( 8, hf.GetPointSize() - 1 ) );
                cap->SetFont( hf );
                m_presetSizer->Add( cap, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 4 ) );

                for( const char* p : presets )
                {
                    wxString pv = wxString::FromUTF8( p );
                    auto* chip = new wxButton( m_presetPanel, wxID_ANY, pv, wxDefaultPosition,
                                               wxDefaultSize, wxBU_EXACTFIT | wxBORDER_SIMPLE );
                    chip->SetBackgroundColour( m_pal.inputBg );
                    chip->SetForegroundColour( m_pal.text );
                    chip->SetFont( hf );
                    chip->Bind( wxEVT_BUTTON, [this, pv]( wxCommandEvent& )
                    {
                        if( m_valCtrl )
                            m_valCtrl->SetValue( pv );
                        ReturnFocusToCanvas();
                    } );
                    m_presetSizer->Add( chip, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 3 ) );
                }
                m_presetPanel->Show();
            }
            else
            {
                m_presetPanel->Hide();
            }
        }

        m_suppress = false;
        Layout();
        Fit();
        RepositionOverCanvas();
    }

    void ShowWithoutStealingFocus()
    {
        RepositionOverCanvas();
#ifdef __WXMSW__
        if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
        {
            ::ShowWindow( hwnd, SW_SHOWNOACTIVATE );
            return;
        }
#endif
        Show();
        ReturnFocusToCanvas();
    }

    void FocusValueInput()
    {
        if( !IsShown() )
            Show();
        Raise();
#ifdef __WXMSW__
        if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
            ::SetActiveWindow( hwnd );
#endif
        if( m_valCtrl )
        {
            m_valCtrl->SetFocus();
            m_valCtrl->SelectAll();
            wxWeakRef<wxTextCtrl> ref( m_valCtrl );
            CallAfter( [ref]()
            {
                if( auto* tc = ref.get() )
                {
                    tc->SetFocus();
                    tc->SelectAll();
                }
            } );
        }
    }

    void ReturnFocusToCanvas()
    {
#ifdef __WXMSW__
        if( m_topParent )
        {
            if( HWND hwnd = reinterpret_cast<HWND>( m_topParent->GetHWND() ) )
                ::SetActiveWindow( hwnd );
        }
#endif
        if( m_frame && m_frame->GetCanvas() )
            m_frame->GetCanvas()->SetFocus();
    }

    void RepositionOverCanvas()
    {
        if( !m_frame || !m_frame->GetCanvas() )
            return;
        wxWindow*    canvas = m_frame->GetCanvas();
        const wxSize csz    = canvas->GetClientSize();
        const wxSize bsz    = GetSize();
        const int    x      = std::max( FromDIP( 8 ), ( csz.x - bsz.x ) / 2 );
        const int    y      = FromDIP( 10 );
        SetPosition( canvas->ClientToScreen( wxPoint( x, y ) ) );
    }

private:
    void onParentMove( wxMoveEvent& aEvt ) { RepositionOverCanvas(); aEvt.Skip(); }
    void onParentSize( wxSizeEvent& aEvt ) { RepositionOverCanvas(); aEvt.Skip(); }

    SCH_EDIT_FRAME*  m_frame = nullptr;
    wxWindow*        m_topParent = nullptr;
    Callbacks        m_callbacks;
    InlineBarPalette m_pal;
    wxTextCtrl*      m_refCtrl = nullptr;
    wxTextCtrl*      m_valCtrl = nullptr;
    wxTextCtrl*      m_fpCtrl  = nullptr;
    wxStaticText*    m_unitCap = nullptr;
    wxChoice*        m_unitChoice = nullptr;
    wxPanel*         m_presetPanel = nullptr;
    wxBoxSizer*      m_presetSizer = nullptr;
    bool             m_suppress = false;
    bool             m_cancelDispatched = false;
};

// ============================================================================
// 2. Zero-Modal Floating Schematic Text Bar & In-Place Text Editor
// ============================================================================
class FloatingTextBar : public wxFrame
{
public:
    FloatingTextBar( SCH_EDIT_FRAME* aFrame, const wxString& aInitialText, int aInitialSizeMils, bool aBold ) :
            wxFrame( wxGetTopLevelParent( aFrame ), wxID_ANY, wxEmptyString, wxDefaultPosition,
                     wxDefaultSize, wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR | wxBORDER_NONE ),
            m_frame( aFrame ),
            m_topParent( wxGetTopLevelParent( aFrame ) ),
            m_pal( MakeInlineBarPalette( IsCanvasDarkTheme( aFrame ) ) )
    {
        SetDoubleBuffered( true );
        SetBackgroundColour( m_pal.bg );

        wxPanel* root = new wxPanel( this, wxID_ANY );
        root->SetDoubleBuffered( true );
        root->SetBackgroundColour( m_pal.bg );
        root->Bind( wxEVT_PAINT, [this, root]( wxPaintEvent& )
        {
            wxPaintDC dc( root );
            dc.SetBackground( wxBrush( m_pal.bg ) );
            dc.Clear();
            dc.SetPen( wxPen( m_pal.border, 1 ) );
            dc.SetBrush( *wxTRANSPARENT_BRUSH );
            dc.DrawRectangle( root->GetClientRect() );
        } );

        auto* sizer = new wxBoxSizer( wxHORIZONTAL );

        wxPanel* badge = new wxPanel( root, wxID_ANY );
        badge->SetBackgroundColour( m_pal.accentBg );
        auto* bs = new wxBoxSizer( wxHORIZONTAL );
        wxStaticText* badgeLbl = new wxStaticText( badge, wxID_ANY, wxString::FromUTF8( "原理图文本" ) );
        badgeLbl->SetForegroundColour( m_pal.accentFg );
        wxFont bf = badgeLbl->GetFont();
        bf.MakeBold();
        badgeLbl->SetFont( bf );
        bs->Add( badgeLbl, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 8 ) );
        badge->SetSizer( bs );
        sizer->Add( badge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP( 5 ) );

        m_textCtrl = new wxTextCtrl( root, wxID_ANY, aInitialText, wxDefaultPosition,
                                     FromDIP( wxSize( 210, 24 ) ), wxTE_PROCESS_ENTER );
        m_textCtrl->SetBackgroundColour( m_pal.inputBg );
        m_textCtrl->SetForegroundColour( m_pal.text );
        sizer->Add( m_textCtrl, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );

        wxArrayString sizes;
        sizes.Add( wxS( "50 mil" ) );
        sizes.Add( wxS( "65 mil" ) );
        sizes.Add( wxS( "80 mil" ) );
        sizes.Add( wxS( "100 mil" ) );
        sizes.Add( wxS( "140 mil" ) );
        m_sizeMils = { 50, 65, 80, 100, 140 };
        m_sizeChoice = new wxChoice( root, wxID_ANY, wxDefaultPosition, FromDIP( wxSize( 96, 25 ) ), sizes );
        int selIdx = 0;
        for( size_t i = 0; i < m_sizeMils.size(); ++i )
        {
            if( std::abs( m_sizeMils[i] - aInitialSizeMils ) <= 8 )
            {
                selIdx = static_cast<int>( i );
                break;
            }
        }
        m_sizeChoice->SetSelection( selIdx );
        sizer->Add( m_sizeChoice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 5 ) );

        m_boldCheck = new wxCheckBox( root, wxID_ANY, wxString::FromUTF8( "粗体" ) );
        m_boldCheck->SetForegroundColour( m_pal.text );
        m_boldCheck->SetValue( aBold );
        sizer->Add( m_boldCheck, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );

        wxButton* btnRot = new wxButton( root, wxID_ANY, wxString::FromUTF8( "↻" ), wxDefaultPosition,
                                         FromDIP( wxSize( 30, 25 ) ), wxBORDER_SIMPLE );
        btnRot->SetBackgroundColour( m_pal.bg );
        btnRot->SetForegroundColour( m_pal.text );
        btnRot->SetToolTip( wxString::FromUTF8( "旋转 90° (Space)" ) );
        sizer->Add( btnRot, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 5 ) );

        wxStaticText* hint = new wxStaticText( root, wxID_ANY,
                                               wxString::FromUTF8( "单击画布放置 · Tab 改字 · 右键/Esc 退出" ) );
        hint->SetForegroundColour( m_pal.subText );
        wxFont hf = hint->GetFont();
        hf.SetPointSize( std::max( 8, hf.GetPointSize() - 1 ) );
        hint->SetFont( hf );
        sizer->Add( hint, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 8 ) );

        wxButton* btnClose = new wxButton( root, wxID_ANY, wxS( "×" ), wxDefaultPosition,
                                           FromDIP( wxSize( 24, 24 ) ), wxBORDER_NONE );
        btnClose->SetBackgroundColour( m_pal.bg );
        btnClose->SetForegroundColour( m_pal.subText );
        sizer->Add( btnClose, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );

        LixteenApplyUiFontToWindowTree( root );
        badgeLbl->SetFont( badgeLbl->GetFont().Bold() );
        LixteenSetWindowFontRole( hint, LIXTEEN_FONT_ROLE::CAPTION );
        m_sizeChoice->SetMinSize( wxSize( std::max( FromDIP( 96 ), m_sizeChoice->GetBestSize().x + FromDIP( 16 ) ), FromDIP( 25 ) ) );
        m_boldCheck->SetMinSize( wxSize( m_boldCheck->GetBestSize().x + FromDIP( 16 ), -1 ) );

        root->SetSizer( sizer );
        auto* fs = new wxBoxSizer( wxVERTICAL );
        fs->Add( root, 1, wxEXPAND );
        SetSizerAndFit( fs );
        ApplyRoundedWindowCorners( this );
        RepositionOverCanvas();

        if( m_topParent )
        {
            m_topParent->Bind( wxEVT_MOVE, &FloatingTextBar::onParentMove, this );
            m_topParent->Bind( wxEVT_SIZE, &FloatingTextBar::onParentSize, this );
        }

        auto fireStyle = [this]()
        {
            if( OnStyleChanged )
                OnStyleChanged( GetText(), GetSizeMils(), IsBold() );
        };

        m_textCtrl->Bind( wxEVT_TEXT, [fireStyle]( wxCommandEvent& ) { fireStyle(); } );
        m_textCtrl->Bind( wxEVT_TEXT_ENTER, [this, fireStyle]( wxCommandEvent& )
        {
            fireStyle();
            ReturnFocusToCanvas();
        } );
        m_sizeChoice->Bind( wxEVT_CHOICE, [this, fireStyle]( wxCommandEvent& )
        {
            fireStyle();
            ReturnFocusToCanvas();
        } );
        m_boldCheck->Bind( wxEVT_CHECKBOX, [this, fireStyle]( wxCommandEvent& )
        {
            fireStyle();
            ReturnFocusToCanvas();
        } );
        auto fireTxtCancelOnce = [this]()
        {
            if( m_cancelDispatched )
                return;
            m_cancelDispatched = true;
            ReturnFocusToCanvas();
            if( OnCancel )
                OnCancel();
        };

        m_textCtrl->Bind( wxEVT_KEY_DOWN, [this, fireTxtCancelOnce]( wxKeyEvent& aEvt )
        {
            const int code = aEvt.GetKeyCode();
            if( code == WXK_ESCAPE )
            {
                fireTxtCancelOnce();
                return;
            }
            if( code == WXK_TAB )
            {
                ReturnFocusToCanvas();
                return;
            }
            aEvt.Skip();
        } );

        btnRot->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( OnRotate )
                OnRotate();
            ReturnFocusToCanvas();
        } );
        btnClose->Bind( wxEVT_BUTTON, [fireTxtCancelOnce]( wxCommandEvent& )
        {
            fireTxtCancelOnce();
        } );

        Bind( wxEVT_CHAR_HOOK, [this, fireTxtCancelOnce]( wxKeyEvent& aEvt )
        {
            const int code = aEvt.GetKeyCode();
            if( code == WXK_ESCAPE )
            {
                fireTxtCancelOnce();
                return;
            }
            if( code == WXK_RETURN || code == WXK_NUMPAD_ENTER || code == WXK_TAB )
            {
                ReturnFocusToCanvas();
                return;
            }
            aEvt.Skip();
        } );
    }

    ~FloatingTextBar() override
    {
        if( m_topParent )
        {
            m_topParent->Unbind( wxEVT_MOVE, &FloatingTextBar::onParentMove, this );
            m_topParent->Unbind( wxEVT_SIZE, &FloatingTextBar::onParentSize, this );
        }
    }

    wxString GetText() const { return m_textCtrl ? m_textCtrl->GetValue() : wxString(); }
    int      GetSizeMils() const
    {
        int idx = m_sizeChoice ? m_sizeChoice->GetSelection() : 0;
        if( idx >= 0 && idx < static_cast<int>( m_sizeMils.size() ) )
            return m_sizeMils[static_cast<size_t>( idx )];
        return 50;
    }
    bool IsBold() const { return m_boldCheck && m_boldCheck->GetValue(); }

    void FocusAndSelectInput()
    {
        if( !IsShown() )
            Show();
        Raise();
#ifdef __WXMSW__
        if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
            ::SetActiveWindow( hwnd );
#endif
        if( m_textCtrl )
        {
            m_textCtrl->SetFocus();
            m_textCtrl->SelectAll();
            wxWeakRef<wxTextCtrl> ref( m_textCtrl );
            CallAfter( [ref]()
            {
                if( auto* tc = ref.get() )
                {
                    tc->SetFocus();
                    tc->SelectAll();
                }
            } );
        }
    }

    void ReturnFocusToCanvas()
    {
#ifdef __WXMSW__
        if( m_topParent )
        {
            if( HWND hwnd = reinterpret_cast<HWND>( m_topParent->GetHWND() ) )
                ::SetActiveWindow( hwnd );
        }
#endif
        if( m_frame && m_frame->GetCanvas() )
            m_frame->GetCanvas()->SetFocus();
    }

    void RepositionOverCanvas()
    {
        if( !m_frame || !m_frame->GetCanvas() )
            return;
        wxWindow*    canvas = m_frame->GetCanvas();
        const wxSize csz    = canvas->GetClientSize();
        const wxSize bsz    = GetSize();
        const int    x      = std::max( FromDIP( 8 ), ( csz.x - bsz.x ) / 2 );
        const int    y      = FromDIP( 10 );
        SetPosition( canvas->ClientToScreen( wxPoint( x, y ) ) );
    }

    std::function<void( const wxString&, int, bool )> OnStyleChanged;
    std::function<void()>                             OnRotate;
    std::function<void()>                             OnCancel;

private:
    void onParentMove( wxMoveEvent& aEvt ) { RepositionOverCanvas(); aEvt.Skip(); }
    void onParentSize( wxSizeEvent& aEvt ) { RepositionOverCanvas(); aEvt.Skip(); }

    SCH_EDIT_FRAME*  m_frame = nullptr;
    wxWindow*        m_topParent = nullptr;
    InlineBarPalette m_pal;
    wxTextCtrl*      m_textCtrl = nullptr;
    wxChoice*        m_sizeChoice = nullptr;
    wxCheckBox*      m_boldCheck = nullptr;
    std::vector<int> m_sizeMils;
    bool             m_cancelDispatched = false;
};

inline InPlaceEditResult ShowInPlaceTextEditor( SCH_EDIT_FRAME* aFrame, SCH_TEXT* aText )
{
    if( !aFrame || !aText || !aFrame->GetCanvas() )
        return InPlaceEditResult::Cancelled;

    const InlineBarPalette pal      = MakeInlineBarPalette( IsCanvasDarkTheme( aFrame ) );
    const wxString         origText = aText->GetText();

    wxDialog dlg( aFrame, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                  wxBORDER_NONE | wxSTAY_ON_TOP );
    dlg.SetDoubleBuffered( true );
    dlg.SetBackgroundColour( pal.bg );

    wxPanel* root = new wxPanel( &dlg, wxID_ANY );
    root->SetBackgroundColour( pal.bg );
    root->Bind( wxEVT_PAINT, [pal, root]( wxPaintEvent& )
    {
        wxPaintDC dc( root );
        dc.SetBackground( wxBrush( pal.bg ) );
        dc.Clear();
        dc.SetPen( wxPen( pal.accentBg, 2 ) );
        dc.SetBrush( *wxTRANSPARENT_BRUSH );
        dc.DrawRectangle( root->GetClientRect() );
    } );

    auto* sizer = new wxBoxSizer( wxHORIZONTAL );
    auto* input = new wxTextCtrl( root, wxID_ANY, origText, wxDefaultPosition,
                                  dlg.FromDIP( wxSize( 220, -1 ) ), wxTE_PROCESS_ENTER );
    input->SetBackgroundColour( pal.inputBg );
    input->SetForegroundColour( pal.text );
    sizer->Add( input, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, dlg.FromDIP( 5 ) );

    auto* btnOk = new wxButton( root, wxID_ANY, wxString::FromUTF8( "✓" ), wxDefaultPosition,
                                dlg.FromDIP( wxSize( 26, 24 ) ), wxBORDER_NONE );
    btnOk->SetBackgroundColour( pal.accentBg );
    btnOk->SetForegroundColour( pal.accentFg );
    sizer->Add( btnOk, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP( 4 ) );

    auto* btnMore = new wxButton( root, wxID_ANY, wxString::FromUTF8( "⚙" ), wxDefaultPosition,
                                  dlg.FromDIP( wxSize( 26, 24 ) ), wxBORDER_NONE );
    btnMore->SetBackgroundColour( pal.bg );
    btnMore->SetForegroundColour( pal.subText );
    btnMore->SetToolTip( wxString::FromUTF8( "打开完整文本属性对话框" ) );
    sizer->Add( btnMore, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, dlg.FromDIP( 4 ) );

    root->SetSizer( sizer );
    auto* ds = new wxBoxSizer( wxVERTICAL );
    ds->Add( root, 1, wxEXPAND );
    dlg.SetSizerAndFit( ds );
    ApplyRoundedWindowCorners( &dlg );

    wxWindow*      canvas = aFrame->GetCanvas();
    KIGFX::VIEW*   view   = aFrame->GetCanvas()->GetView();
    const VECTOR2D scr    = view->ToScreen( VECTOR2D( aText->GetPosition() ) );
    const wxSize   csz    = canvas->GetClientSize();
    const wxSize   dsz    = dlg.GetSize();
    int cx = std::clamp( static_cast<int>( scr.x ) - dlg.FromDIP( 14 ), dlg.FromDIP( 6 ),
                         std::max( dlg.FromDIP( 6 ), csz.x - dsz.x - dlg.FromDIP( 6 ) ) );
    int cy = static_cast<int>( scr.y ) - dsz.y - dlg.FromDIP( 6 );
    if( cy < dlg.FromDIP( 8 ) )
        cy = static_cast<int>( scr.y ) + dlg.FromDIP( 10 );
    cy = std::clamp( cy, dlg.FromDIP( 6 ), std::max( dlg.FromDIP( 6 ), csz.y - dsz.y - dlg.FromDIP( 6 ) ) );
    dlg.SetPosition( canvas->ClientToScreen( wxPoint( cx, cy ) ) );

    InPlaceEditResult result = InPlaceEditResult::Cancelled;
    bool              closed = false;
    auto finishModal = [&]( InPlaceEditResult aRes )
    {
        if( closed )
            return;
        closed = true;
        result = aRes;
        if( dlg.IsModal() )
            dlg.EndModal( aRes == InPlaceEditResult::Committed ? wxID_OK : wxID_CANCEL );
    };

    input->Bind( wxEVT_TEXT_ENTER, [&]( wxCommandEvent& ) { finishModal( InPlaceEditResult::Committed ); } );
    btnOk->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& ) { finishModal( InPlaceEditResult::Committed ); } );
    btnMore->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& ) { finishModal( InPlaceEditResult::OpenFullProperties ); } );
    dlg.Bind( wxEVT_CHAR_HOOK, [&]( wxKeyEvent& aEvt )
    {
        if( aEvt.GetKeyCode() == WXK_ESCAPE )
        {
            finishModal( InPlaceEditResult::Cancelled );
            return;
        }
        aEvt.Skip();
    } );

    bool    armed = false;
    wxTimer armTimer( &dlg );
    dlg.Bind( wxEVT_TIMER, [&]( wxTimerEvent& ) { armed = true; }, armTimer.GetId() );
    armTimer.StartOnce( 160 );
    dlg.Bind( wxEVT_ACTIVATE, [&]( wxActivateEvent& aEvt )
    {
        if( !aEvt.GetActive() && armed )
            finishModal( InPlaceEditResult::Committed );
        aEvt.Skip();
    } );

    input->SetFocus();
    input->SelectAll();
    dlg.ShowModal();

    if( result == InPlaceEditResult::Committed )
    {
        const wxString newTxt = input->GetValue();
        if( !newTxt.IsEmpty() && newTxt != origText )
        {
            SCH_COMMIT commit( aFrame );
            commit.Modify( aText, aFrame->GetScreen() );
            aText->SetText( newTxt );
            commit.Push( _( "Edit Text" ) );
            aFrame->GetCanvas()->Refresh();
        }
    }

    return result;
}

// ============================================================================
// 3. Smart Paste Dialog (Ctrl+Shift+V)
// ============================================================================
struct SmartPasteDialogResult
{
    bool                            confirmed = false;
    std::vector<std::string>        signals;
    lixteen::cad::SmartPasteOptions options;
};

inline SmartPasteDialogResult ShowSmartPasteDialog( SCH_EDIT_FRAME* aFrame )
{
    SmartPasteDialogResult out;
    if( !aFrame )
        return out;

    wxString clipText;
    if( wxTheClipboard->Open() )
    {
        if( wxTheClipboard->IsSupported( wxDF_TEXT ) )
        {
            wxTextDataObject data;
            wxTheClipboard->GetData( data );
            clipText = data.GetText();
        }
        wxTheClipboard->Close();
    }

    const InlineBarPalette pal = MakeInlineBarPalette( IsCanvasDarkTheme( aFrame ) );

    wxDialog dlg( aFrame, wxID_ANY, wxString::FromUTF8( "智能粘贴网络阵列 (Smart Paste · Ctrl+Shift+V)" ),
                  wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER );
    dlg.SetBackgroundColour( pal.bg );

    auto* mainSizer = new wxBoxSizer( wxVERTICAL );

    auto* tip = new wxStaticText(
            &dlg, wxID_ANY,
            wxString::FromUTF8( "粘贴多行信号名、表格/数据手册引脚表，或简写范围（如 DATA[0..7]、SPI1_CS0..3）：" ) );
    tip->SetForegroundColour( pal.subText );
    mainSizer->Add( tip, 0, wxALL, dlg.FromDIP( 10 ) );

    auto* textBox = new wxTextCtrl( &dlg, wxID_ANY, clipText, wxDefaultPosition,
                                    dlg.FromDIP( wxSize( 440, 140 ) ),
                                    wxTE_MULTILINE | wxTE_DONTWRAP );
    textBox->SetBackgroundColour( pal.inputBg );
    textBox->SetForegroundColour( pal.text );
    mainSizer->Add( textBox, 1, wxEXPAND | wxLEFT | wxRIGHT, dlg.FromDIP( 10 ) );

    auto* previewLbl = new wxStaticText( &dlg, wxID_ANY, wxEmptyString );
    previewLbl->SetForegroundColour( pal.accentBg );
    mainSizer->Add( previewLbl, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP( 10 ) );

    auto* optRow1 = new wxBoxSizer( wxHORIZONTAL );
    wxArrayString modes;
    modes.Add( wxString::FromUTF8( "自动引线 + 全局网络标号 (推荐)" ) );
    modes.Add( wxString::FromUTF8( "仅放置全局网络标号" ) );
    auto* modeChoice = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, modes );
    modeChoice->SetSelection( 0 );

    wxArrayString pitches;
    pitches.Add( wxString::FromUTF8( "间距 100 mil (标准IC引脚)" ) );
    pitches.Add( wxString::FromUTF8( "间距 200 mil (宽松)" ) );
    auto* pitchChoice = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, pitches );
    pitchChoice->SetSelection( 0 );

    optRow1->Add( modeChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP( 8 ) );
    optRow1->Add( pitchChoice, 0, wxALIGN_CENTER_VERTICAL );
    mainSizer->Add( optRow1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP( 10 ) );

    auto* optRow2 = new wxBoxSizer( wxHORIZONTAL );
    wxArrayString sides;
    sides.Add( wxString::FromUTF8( "引线向右 (适配IC右侧引脚)" ) );
    sides.Add( wxString::FromUTF8( "引线向左 (适配IC左侧引脚)" ) );
    auto* sideChoice = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, sides );
    sideChoice->SetSelection( 0 );

    auto* chkStripPin = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "自动去除前导引脚号" ) );
    chkStripPin->SetForegroundColour( pal.text );
    chkStripPin->SetValue( true );

    auto* chkExpand = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "展开 [0..7] 范围" ) );
    chkExpand->SetForegroundColour( pal.text );
    chkExpand->SetValue( true );

    optRow2->Add( sideChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP( 8 ) );
    optRow2->Add( chkStripPin, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP( 8 ) );
    optRow2->Add( chkExpand, 0, wxALIGN_CENTER_VERTICAL );
    mainSizer->Add( optRow2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP( 8 ) );

    auto* btnRow = new wxBoxSizer( wxHORIZONTAL );
    btnRow->AddStretchSpacer();
    auto* btnCancel = new wxButton( &dlg, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
    auto* btnOk     = new wxButton( &dlg, wxID_OK, wxString::FromUTF8( "生成并跟随光标放置" ) );
    btnOk->SetDefault();
    btnRow->Add( btnCancel, 0, wxRIGHT, dlg.FromDIP( 8 ) );
    btnRow->Add( btnOk, 0 );
    mainSizer->Add( btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP( 10 ) );

    auto refreshPreview = [&]()
    {
        const std::string raw = textBox->GetValue().ToUTF8().data();
        const auto sigs = lixteen::cad::ParseSmartPasteSignalList(
                raw, chkStripPin->GetValue(), chkExpand->GetValue() );
        if( sigs.empty() )
        {
            previewLbl->SetLabel( wxString::FromUTF8( "未识别到有效网络名（请在上方粘贴或输入信号列表）" ) );
            btnOk->Enable( false );
        }
        else
        {
            wxString sample;
            for( size_t i = 0; i < sigs.size() && i < 6; ++i )
            {
                if( i > 0 ) sample += wxS( ", " );
                sample += wxString::FromUTF8( sigs[i] );
            }
            if( sigs.size() > 6 )
                sample += wxS( " ..." );
            previewLbl->SetLabel( wxString::Format(
                    wxString::FromUTF8( "✓ 已识别 %zu 个全局网络：%s" ), sigs.size(), sample ) );
            btnOk->Enable( true );
        }
        dlg.Layout();
    };

    textBox->Bind( wxEVT_TEXT, [&]( wxCommandEvent& ) { refreshPreview(); } );
    chkStripPin->Bind( wxEVT_CHECKBOX, [&]( wxCommandEvent& ) { refreshPreview(); } );
    chkExpand->Bind( wxEVT_CHECKBOX, [&]( wxCommandEvent& ) { refreshPreview(); } );

    refreshPreview();
    dlg.SetSizerAndFit( mainSizer );
    dlg.CentreOnParent();

    if( dlg.ShowModal() == wxID_OK )
    {
        const std::string raw = textBox->GetValue().ToUTF8().data();
        out.signals = lixteen::cad::ParseSmartPasteSignalList(
                raw, chkStripPin->GetValue(), chkExpand->GetValue() );
        if( !out.signals.empty() )
        {
            out.confirmed              = true;
            out.options.mode           = ( modeChoice->GetSelection() == 0 )
                                                 ? lixteen::cad::SmartPasteMode::WireStubsWithNetLabels
                                                 : lixteen::cad::SmartPasteMode::NetLabelsOnly;
            out.options.pitch_iu       = ( pitchChoice->GetSelection() == 0 )
                                                 ? schIUScale.MilsToIU( 100 )
                                                 : schIUScale.MilsToIU( 200 );
            out.options.stub_length_iu = schIUScale.MilsToIU( 200 );
            out.options.stub_to_right  = ( sideChoice->GetSelection() == 0 );
            out.options.strip_pin_nums = chkStripPin->GetValue();
            out.options.expand_ranges  = chkExpand->GetValue();
        }
    }

    return out;
}

}  // namespace lixteen::sch_ui

#endif  // LIXTEEN_SCH_PRO_UI_H
