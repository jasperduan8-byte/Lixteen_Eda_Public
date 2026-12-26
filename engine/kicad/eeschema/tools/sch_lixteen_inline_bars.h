/*
 * Lixteen EDA — AD-inspired Floating Inline Input Bars & In-Place Label Editor for Schematic.
 * Provides zero-friction Net Label typing, in-place label editing on canvas, and guided
 * 2-click Differential Pair placement without blocking modal property dialogs.
 */

#ifndef LIXTEEN_SCH_INLINE_BARS_H
#define LIXTEEN_SCH_INLINE_BARS_H

#include <lixteen/pcb/drc_rule_studio.h>
#include <lixteen_ui_fonts.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/dcclient.h>
#include <wx/dialog.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/weakref.h>

#ifdef __WXMSW__
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>
#include <vector>

#include <sch_draw_panel.h>
#include <sch_commit.h>
#include <sch_edit_frame.h>
#include <sch_label.h>
#include <sch_screen.h>
#include <sch_symbol.h>
#include <schematic.h>
#include <settings/color_settings.h>
#include <string_utils.h>
#include <tool/tool_event.h>
#include <tool/tool_manager.h>
#include <view/view.h>
#include <tools/sch_lixteen_pro_helpers.h>

namespace lixteen::sch_ui
{

struct DeferredDestroyFrameDeleter
{
    void operator()( wxFrame* aFrame ) const noexcept
    {
        if( aFrame )
        {
            aFrame->Hide();
            aFrame->Destroy();
        }
    }
};

template<typename T>
using DeferredDestroyFramePtr = std::unique_ptr<T, DeferredDestroyFrameDeleter>;

struct FloatingBarAliveGuard
{
    std::shared_ptr<bool> flag = std::make_shared<bool>( true );
    ~FloatingBarAliveGuard()
    {
        if( flag )
            *flag = false;
    }
};

inline void ApplyRoundedWindowCorners( wxWindow* aWin )
{
#ifdef __WXMSW__
    if( !aWin )
        return;

    HWND hwnd = reinterpret_cast<HWND>( aWin->GetHWND() );
    if( !hwnd )
        return;

    using DwmSetAttrFn = HRESULT( WINAPI* )( HWND, DWORD, LPCVOID, DWORD );
    static DwmSetAttrFn s_fn = []() -> DwmSetAttrFn
    {
        HMODULE mod = ::GetModuleHandleW( L"dwmapi.dll" );
        if( !mod )
            mod = ::LoadLibraryW( L"dwmapi.dll" );
        return mod ? reinterpret_cast<DwmSetAttrFn>(
                             reinterpret_cast<void*>( ::GetProcAddress( mod, "DwmSetWindowAttribute" ) ) )
                   : nullptr;
    }();

    if( s_fn )
    {
        constexpr DWORD kDwmwaWindowCornerPreference = 33;
        constexpr DWORD kDwmwcpRound = 2;
        s_fn( hwnd, kDwmwaWindowCornerPreference, &kDwmwcpRound, sizeof( kDwmwcpRound ) );
    }
#else
    (void) aWin;
#endif
}

inline bool IsCanvasDarkTheme( SCH_EDIT_FRAME* aFrame )
{
    if( !aFrame )
        return false;

    if( COLOR_SETTINGS* cs = aFrame->GetColorSettings() )
    {
        const COLOR4D bg = cs->GetColor( LAYER_SCHEMATIC_BACKGROUND );
        const double  luma = 0.299 * bg.r + 0.587 * bg.g + 0.114 * bg.b;
        return luma < 0.45;
    }
    return false;
}

struct InlineBarPalette
{
    wxColour bg;
    wxColour border;
    wxColour inputBg;
    wxColour text;
    wxColour subText;
    wxColour accentBg;
    wxColour accentFg;
    wxColour dangerBg;
    wxColour dangerFg;
    wxColour okBg;
    wxColour okFg;
};

inline InlineBarPalette MakeInlineBarPalette( bool aDark )
{
    if( aDark )
    {
        return {
            wxColour( 32, 36, 44 ),
            wxColour( 70, 78, 92 ),
            wxColour( 22, 25, 31 ),
            wxColour( 236, 240, 246 ),
            wxColour( 154, 164, 180 ),
            wxColour( 37, 99, 235 ),
            wxColour( 255, 255, 255 ),
            wxColour( 220, 38, 38 ),
            wxColour( 255, 255, 255 ),
            wxColour( 22, 163, 74 ),
            wxColour( 255, 255, 255 )
        };
    }

    return {
        wxColour( 252, 253, 255 ),
        wxColour( 203, 213, 225 ),
        wxColour( 255, 255, 255 ),
        wxColour( 20, 26, 36 ),
        wxColour( 100, 112, 130 ),
        wxColour( 0, 113, 227 ),
        wxColour( 255, 255, 255 ),
        wxColour( 220, 38, 38 ),
        wxColour( 255, 255, 255 ),
        wxColour( 22, 163, 74 ),
        wxColour( 255, 255, 255 )
    };
}

inline wxArrayString CollectExistingNetNames( SCH_EDIT_FRAME* aFrame )
{
    wxArrayString result;
    if( !aFrame )
        return result;

    std::set<wxString> names;
    SCH_SCREENS        allScreens( aFrame->Schematic().Root() );

    for( SCH_SCREEN* scr = allScreens.GetFirst(); scr; scr = allScreens.GetNext() )
    {
        for( SCH_ITEM* it : scr->Items() )
        {
            if( !it )
                continue;

            const KICAD_T t = it->Type();
            if( t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T )
            {
                const wxString s = UnescapeString( static_cast<const SCH_LABEL_BASE*>( it )->GetText() ).Trim( true ).Trim( false );
                if( !s.IsEmpty() )
                    names.insert( s );
            }
            else if( t == SCH_SYMBOL_T )
            {
                const SCH_SYMBOL* sym = static_cast<const SCH_SYMBOL*>( it );
                if( sym->IsPower() )
                {
                    if( const SCH_FIELD* val = sym->GetField( FIELD_T::VALUE ) )
                    {
                        const wxString s = UnescapeString( val->GetText() ).Trim( true ).Trim( false );
                        if( !s.IsEmpty() )
                            names.insert( s );
                    }
                }
            }
        }
    }

    for( const wxString& n : names )
        result.Add( n );

    return result;
}

inline wxString ToggleDiffSuffix( const wxString& aName )
{
    wxString s = aName;
    s.Trim( true ).Trim( false );
    if( s.IsEmpty() )
        return wxS( "DIFF1_P" );

    if( s.EndsWith( wxS( "_P" ) ) )
        return s.Left( s.length() - 2 ) + wxS( "_N" );
    if( s.EndsWith( wxS( "_N" ) ) )
        return s.Left( s.length() - 2 ) + wxS( "_P" );
    if( s.EndsWith( wxS( "_p" ) ) )
        return s.Left( s.length() - 2 ) + wxS( "_n" );
    if( s.EndsWith( wxS( "_n" ) ) )
        return s.Left( s.length() - 2 ) + wxS( "_p" );
    if( s.EndsWith( wxS( "+" ) ) )
        return s.Left( s.length() - 1 ) + wxS( "-" );
    if( s.EndsWith( wxS( "-" ) ) )
        return s.Left( s.length() - 1 ) + wxS( "+" );
    if( s.length() >= 3 && s.EndsWith( wxS( "DP" ) ) )
        return s.Left( s.length() - 2 ) + wxS( "DN" );
    if( s.length() >= 3 && s.EndsWith( wxS( "DN" ) ) )
        return s.Left( s.length() - 2 ) + wxS( "DP" );

    return s + wxS( "_P" );
}

inline wxString SmartNextLabelName( const wxString& aName )
{
    wxString s = aName;
    s.Trim( true ).Trim( false );
    if( s.IsEmpty() )
        return wxS( "NET1" );

    // Auto-pair differential suffixes first (_P <-> _N, + <-> -, DP <-> DN)
    if( s.EndsWith( wxS( "_P" ) ) || s.EndsWith( wxS( "_p" ) )
        || s.EndsWith( wxS( "+" ) )
        || ( s.length() >= 3 && s.EndsWith( wxS( "DP" ) ) ) )
    {
        return ToggleDiffSuffix( s );
    }

    // If finishing a negative side (e.g. TX0_N -> TX1_P), increment base number and flip back to _P
    if( s.EndsWith( wxS( "_N" ) ) || s.EndsWith( wxS( "_n" ) ) || s.EndsWith( wxS( "-" ) ) )
    {
        wxString suffix = s.EndsWith( wxS( "-" ) ) ? wxS( "+" )
                                                   : ( s.EndsWith( wxS( "_n" ) ) ? wxS( "_p" ) : wxS( "_P" ) );
        wxString base = s.Left( s.length() - ( s.EndsWith( wxS( "-" ) ) ? 1 : 2 ) );
        size_t   pos = base.length();
        while( pos > 0 && base[pos - 1] >= '0' && base[pos - 1] <= '9' )
            --pos;
        if( pos < base.length() )
        {
            wxString prefix = base.Left( pos );
            wxString digits = base.Mid( pos );
            long     num = 0;
            if( digits.ToLong( &num ) )
            {
                wxString fmt = wxString::Format( wxS( "%%0%zuld" ), digits.length() );
                return prefix + wxString::Format( fmt, num + 1 ) + suffix;
            }
        }
        return ToggleDiffSuffix( s );
    }

    // Standard trailing number increment (NET1 -> NET2, D0 -> D1, GPIO07 -> GPIO08)
    size_t pos = s.length();
    while( pos > 0 && s[pos - 1] >= '0' && s[pos - 1] <= '9' )
        --pos;

    if( pos < s.length() )
    {
        wxString prefix = s.Left( pos );
        wxString digits = s.Mid( pos );
        long     num = 0;
        if( digits.ToLong( &num ) )
        {
            wxString fmt = wxString::Format( wxS( "%%0%zuld" ), digits.length() );
            return prefix + wxString::Format( fmt, num + 1 );
        }
    }

    // Non-numeric rail/signal name (e.g. VCC_3V3, SDA): repeat cleanly on next click
    return s;
}

struct DiffPairNameCheckResult
{
    bool                  hasUserNet = false;
    bool                  validSuffix = false;
    int                   polarity = 0; // +1 positive, -1 negative, 0 invalid
    wxString              leafName;
    std::vector<wxString> expectedComplements;
};

inline DiffPairNameCheckResult ValidateDiffPairNetName( const wxString& aRawNetName )
{
    DiffPairNameCheckResult res;
    wxString                s = aRawNetName;
    s.Trim( true ).Trim( false );
    if( s.IsEmpty() )
        return res;

    const int slash = s.Find( '/', true );
    if( slash != wxNOT_FOUND )
        s = s.Mid( slash + 1 );

    if( s.IsEmpty() || s.StartsWith( wxS( "Net-(" ) ) || s.StartsWith( wxS( "unconnected-(" ) ) )
        return res;

    res.hasUserNet = true;
    res.leafName = s;

    auto matchCase = []( const wxString& aOrig, const wxString& aUpperRepl ) -> wxString
    {
        wxString r = aUpperRepl;
        if( aOrig == aOrig.Lower() && aOrig != aOrig.Upper() )
            r = r.Lower();
        return r;
    };

    const wxString origS = s;
    size_t         coreLen = s.length();
    while( coreLen > 1 )
    {
        const wxUniChar c = s[coreLen - 1];
        if( ( c >= '0' && c <= '9' ) || c == '_' )
            --coreLen;
        else
            break;
    }
    const wxString core     = s.Left( coreLen );
    const wxString trailing = s.Mid( coreLen );
    const wxString up       = core.Upper();
    const size_t   n        = core.length();

    auto addMulti = [&]( size_t aLen, int aPol, std::initializer_list<const wxChar*> aCompls ) -> bool
    {
        if( n <= aLen )
            return false;
        const wxString stem = core.Left( n - aLen );
        const wxString origSuf = core.Right( aLen );
        res.validSuffix = true;
        res.polarity = aPol;
        for( const wxChar* c : aCompls )
            res.expectedComplements.push_back( stem + matchCase( origSuf, wxString( c ) ) + trailing );
        return true;
    };

    // 1. Explicit multi-character differential endings (case-insensitive)
    if( up.EndsWith( wxS( "_POS" ) ) && addMulti( 4, +1, { wxS( "_NEG" ) } ) ) return res;
    if( up.EndsWith( wxS( "_NEG" ) ) && addMulti( 4, -1, { wxS( "_POS" ) } ) ) return res;
    if( up.EndsWith( wxS( "_DP" ) )  && addMulti( 3, +1, { wxS( "_DN" ), wxS( "_DM" ) } ) ) return res;
    if( up.EndsWith( wxS( "_DN" ) )  && addMulti( 3, -1, { wxS( "_DP" ) } ) ) return res;
    if( up.EndsWith( wxS( "_DM" ) )  && addMulti( 3, -1, { wxS( "_DP" ) } ) ) return res;
    if( up.EndsWith( wxS( "_P" ) )   && addMulti( 2, +1, { wxS( "_N" ), wxS( "_M" ) } ) ) return res;
    if( up.EndsWith( wxS( "_N" ) )   && addMulti( 2, -1, { wxS( "_P" ) } ) ) return res;
    if( up.EndsWith( wxS( "_M" ) )   && addMulti( 2, -1, { wxS( "_P" ) } ) ) return res;
    if( up.EndsWith( wxS( "_H" ) )   && addMulti( 2, +1, { wxS( "_L" ) } ) ) return res;
    if( up.EndsWith( wxS( "_L" ) )   && addMulti( 2, -1, { wxS( "_H" ) } ) ) return res;
    if( up.EndsWith( wxS( "_+" ) )   && addMulti( 2, +1, { wxS( "_-" ) } ) ) return res;
    if( up.EndsWith( wxS( "_-" ) )   && addMulti( 2, -1, { wxS( "_+" ) } ) ) return res;

    // 2. Standard 2-char compact suffixes (USBDP/USBDM, DP/DN/DM, CANH/CANL)
    if( up.EndsWith( wxS( "DP" ) ) && n >= 2 )
    {
        const wxString stem = core.Left( n - 2 );
        const wxString orig = core.Right( 2 );
        res.validSuffix = true;
        res.polarity = +1;
        res.expectedComplements.push_back( stem + matchCase( orig, wxS( "DN" ) ) + trailing );
        res.expectedComplements.push_back( stem + matchCase( orig, wxS( "DM" ) ) + trailing );
        return res;
    }
    if( ( up.EndsWith( wxS( "DN" ) ) || up.EndsWith( wxS( "DM" ) ) ) && n >= 2 )
    {
        const wxString stem = core.Left( n - 2 );
        const wxString orig = core.Right( 2 );
        res.validSuffix = true;
        res.polarity = -1;
        res.expectedComplements.push_back( stem + matchCase( orig, wxS( "DP" ) ) + trailing );
        return res;
    }
    if( up.EndsWith( wxS( "CANH" ) ) && n >= 4 )
    {
        res.validSuffix = true;
        res.polarity = +1;
        res.expectedComplements.push_back( core.Left( n - 4 ) + matchCase( core.Right( 4 ), wxS( "CANL" ) ) + trailing );
        return res;
    }
    if( up.EndsWith( wxS( "CANL" ) ) && n >= 4 )
    {
        res.validSuffix = true;
        res.polarity = -1;
        res.expectedComplements.push_back( core.Left( n - 4 ) + matchCase( core.Right( 4 ), wxS( "CANH" ) ) + trailing );
        return res;
    }

    // 3. Single-character +/- at end (USB_D+ / USB_D-)
    if( origS.length() >= 2 && origS[origS.length() - 1] == '+' )
    {
        res.validSuffix = true;
        res.polarity = +1;
        res.expectedComplements.push_back( origS.Left( origS.length() - 1 ) + wxS( "-" ) );
        return res;
    }
    if( origS.length() >= 2 && origS[origS.length() - 1] == '-' )
    {
        res.validSuffix = true;
        res.polarity = -1;
        res.expectedComplements.push_back( origS.Left( origS.length() - 1 ) + wxS( "+" ) );
        return res;
    }

    // 4. Compact uppercase P/N/M at end preceded by digit or signal-pair stem (D0P/D0N/D0M, TXP/TXM, CLKP/CLKN)
    if( n >= 2 )
    {
        const wxUniChar last = core[n - 1];
        const wxUniChar prev = up[n - 2];
        const bool      goodPrev = ( prev >= '0' && prev <= '9' ) || prev == '_' || prev == '-'
                                   || prev == 'D' || prev == 'X' || prev == 'K' || prev == 'Q'
                                   || prev == 'S' || prev == 'I' || prev == 'O';
        if( goodPrev && last == 'P' )
        {
            res.validSuffix = true;
            res.polarity = +1;
            res.expectedComplements.push_back( core.Left( n - 1 ) + wxS( "N" ) + trailing );
            res.expectedComplements.push_back( core.Left( n - 1 ) + wxS( "M" ) + trailing );
            return res;
        }
        if( goodPrev && ( last == 'N' || ( last == 'M' && ( ( prev >= '0' && prev <= '9' ) || prev == '_' || prev == '-' || prev == 'D' || prev == 'X' ) ) ) )
        {
            res.validSuffix = true;
            res.polarity = -1;
            res.expectedComplements.push_back( core.Left( n - 1 ) + wxS( "P" ) + trailing );
            return res;
        }
    }

    // 5. Smart same-format P/N detection anywhere in name (prefix, middle, or suffix:
    //    e.g. USB_DP_R <-> USB_DN_R, PCIE_TXP_C <-> PCIE_TXN_C, MIPI_P0_A <-> MIPI_N0_A, P_CLK <-> N_CLK;
    //    strictly requires identical format — D_P will NOT match DN!)
    const lixteen::pcb::SmartDiffPairMatch smart =
            lixteen::pcb::AnalyzeSmartDiffPairName( origS.ToStdString() );
    if( smart.is_candidate && !smart.candidate_complements.empty() )
    {
        res.validSuffix = true;
        res.polarity    = smart.polarity;
        for( const std::string& comp : smart.candidate_complements )
            res.expectedComplements.push_back( wxString::FromUTF8( comp ) );
    }

    return res;
}

inline wxString ExtractDiffBaseName( const wxString& aNetName, bool* aOutWasNegative = nullptr )
{
    if( aOutWasNegative )
        *aOutWasNegative = false;

    wxString s = aNetName;
    s.Trim( true ).Trim( false );
    if( s.IsEmpty() )
        return wxEmptyString;

    // Strip sheet prefix if hierarchical (/USB_D_P -> USB_D_P)
    const int slash = s.Find( '/', true );
    if( slash != wxNOT_FOUND )
        s = s.Mid( slash + 1 );

    if( s.StartsWith( wxS( "Net-(" ) ) || s.StartsWith( wxS( "unconnected-(" ) ) )
        return wxEmptyString;

    if( s.EndsWith( wxS( "_P" ) ) || s.EndsWith( wxS( "_p" ) ) )
        return s.Left( s.length() - 2 );
    if( s.EndsWith( wxS( "_N" ) ) || s.EndsWith( wxS( "_n" ) ) )
    {
        if( aOutWasNegative )
            *aOutWasNegative = true;
        return s.Left( s.length() - 2 );
    }
    if( s.EndsWith( wxS( "+" ) ) )
        return s.Left( s.length() - 1 );
    if( s.EndsWith( wxS( "-" ) ) )
    {
        if( aOutWasNegative )
            *aOutWasNegative = true;
        return s.Left( s.length() - 1 );
    }
    if( s.length() >= 3 && s.EndsWith( wxS( "DP" ) ) )
        return s.Left( s.length() - 1 ); // USB_DP -> USB_D
    if( s.length() >= 3 && s.EndsWith( wxS( "DN" ) ) )
    {
        if( aOutWasNegative )
            *aOutWasNegative = true;
        return s.Left( s.length() - 1 ); // USB_DN -> USB_D
    }

    return s;
}

inline wxString IncrementBaseName( const wxString& aBase )
{
    wxString s = aBase;
    s.Trim( true ).Trim( false );
    if( s.IsEmpty() )
        return wxS( "DIFF1" );

    size_t pos = s.length();
    while( pos > 0 && s[pos - 1] >= '0' && s[pos - 1] <= '9' )
        --pos;

    if( pos < s.length() )
    {
        wxString prefix = s.Left( pos );
        wxString digits = s.Mid( pos );
        long     num = 0;
        if( digits.ToLong( &num ) )
        {
            wxString fmt = wxString::Format( wxS( "%%0%zuld" ), digits.length() );
            return prefix + wxString::Format( fmt, num + 1 );
        }
    }

    return s + wxS( "2" );
}

// ============================================================================
// Floating Inline Net Label Placement Bar (AD-style instant type + 1-click drop)
// ============================================================================
class FloatingNetLabelBar : public wxFrame
{
public:
    FloatingNetLabelBar( SCH_EDIT_FRAME* aFrame, const wxString& aBadgeTitle,
                         const wxString& aInitialText, const wxArrayString& aChoices ) :
            wxFrame( wxGetTopLevelParent( aFrame ), wxID_ANY, wxEmptyString, wxDefaultPosition,
                     wxDefaultSize, wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR | wxBORDER_NONE ),
            m_frame( aFrame ),
            m_dark( IsCanvasDarkTheme( aFrame ) ),
            m_pal( MakeInlineBarPalette( m_dark ) ),
            m_netCounts( lixteen::sch_pro::CollectProjectNetOccurrenceCounts( aFrame ) )
    {
        for( const wxString& c : aChoices )
            m_allNetsUtf8.push_back( c.ToUTF8().data() );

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
            const wxSize sz = root->GetClientSize();
            dc.SetPen( wxPen( m_pal.border, 1 ) );
            dc.SetBrush( *wxTRANSPARENT_BRUSH );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );
        } );

        auto* outerSizer = new wxBoxSizer( wxVERTICAL );
        auto* sizer = new wxBoxSizer( wxHORIZONTAL );

        // Accent pill badge
        wxPanel* badge = new wxPanel( root, wxID_ANY );
        badge->SetBackgroundColour( m_pal.accentBg );
        auto* badgeSizer = new wxBoxSizer( wxHORIZONTAL );
        wxStaticText* badgeLbl = new wxStaticText( badge, wxID_ANY, aBadgeTitle );
        badgeLbl->SetForegroundColour( m_pal.accentFg );
        wxFont bf = badgeLbl->GetFont();
        bf.MakeBold();
        badgeLbl->SetFont( bf );
        badgeSizer->Add( badgeLbl, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 8 ) );
        badge->SetSizer( badgeSizer );
        sizer->Add( badge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

        // Editable autocomplete net name combobox
        m_combo = new wxComboBox( root, wxID_ANY, aInitialText, wxDefaultPosition,
                                  FromDIP( wxSize( 185, -1 ) ), aChoices,
                                  wxCB_DROPDOWN | wxTE_PROCESS_ENTER );
        m_combo->SetBackgroundColour( m_pal.inputBg );
        m_combo->SetForegroundColour( m_pal.text );
        sizer->Add( m_combo, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

        // Quick ±P/N flip button
        wxButton* btnPn = new wxButton( root, wxID_ANY, wxString::FromUTF8( "±P/N" ),
                                        wxDefaultPosition, FromDIP( wxSize( 58, 25 ) ),
                                        wxBORDER_SIMPLE );
        btnPn->SetToolTip( wxString::FromUTF8( "一键切换 _P / _N 差分后缀" ) );
        btnPn->SetBackgroundColour( m_pal.bg );
        btnPn->SetForegroundColour( m_pal.text );
        sizer->Add( btnPn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

        // Direct-click bare pin auto-stub toggle + length selector
        m_autoStubChk = new wxCheckBox( root, wxID_ANY, wxString::FromUTF8( "引脚自动引线" ) );
        m_autoStubChk->SetForegroundColour( m_pal.text );
        m_autoStubChk->SetValue( s_autoPinStubEnabled );
        m_autoStubChk->SetToolTip( wxString::FromUTF8( "直接点击未连接引脚时，自动向外拉出短导线并放置网络标号" ) );
        sizer->Add( m_autoStubChk, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );

        wxArrayString stubLens;
        stubLens.Add( wxS( "100mil" ) );
        stubLens.Add( wxS( "150mil" ) );
        stubLens.Add( wxS( "200mil" ) );
        m_stubLenChoice = new wxChoice( root, wxID_ANY, wxDefaultPosition, FromDIP( wxSize( 96, 25 ) ), stubLens );
        int stubIdx = ( s_autoPinStubMils <= 100 ) ? 0 : ( s_autoPinStubMils >= 200 ? 2 : 1 );
        m_stubLenChoice->SetSelection( stubIdx );
        m_stubLenChoice->Enable( s_autoPinStubEnabled );
        sizer->Add( m_stubLenChoice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 3 ) );

        // Rotate 90 button
        wxButton* btnRot = new wxButton( root, wxID_ANY, wxString::FromUTF8( "↻" ),
                                         wxDefaultPosition, FromDIP( wxSize( 30, 25 ) ),
                                         wxBORDER_SIMPLE );
        btnRot->SetToolTip( wxString::FromUTF8( "旋转 90° (Space)" ) );
        btnRot->SetBackgroundColour( m_pal.bg );
        btnRot->SetForegroundColour( m_pal.text );
        sizer->Add( btnRot, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

        // Full properties button
        wxButton* btnProps = new wxButton( root, wxID_ANY, wxString::FromUTF8( "属性" ),
                                           wxDefaultPosition, FromDIP( wxSize( 54, 25 ) ),
                                           wxBORDER_SIMPLE );
        btnProps->SetToolTip( wxString::FromUTF8( "打开完整标号属性设置（字号/颜色/样式）" ) );
        btnProps->SetBackgroundColour( m_pal.bg );
        btnProps->SetForegroundColour( m_pal.text );
        sizer->Add( btnProps, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

        // Subtle live hint
        wxStaticText* hint = new wxStaticText(
                root, wxID_ANY,
                wxString::FromUTF8( "跨页全局直连 · 单击导线/引脚放置 · Tab改名 · 右键/Esc退出" ) );
        hint->SetForegroundColour( m_pal.subText );
        wxFont hf = hint->GetFont();
        hf.SetPointSize( std::max( 8, hf.GetPointSize() - 1 ) );
        hint->SetFont( hf );
        sizer->Add( hint, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 6 ) );

        // Close button
        wxButton* btnClose = new wxButton( root, wxID_ANY, wxS( "×" ),
                                           wxDefaultPosition, FromDIP( wxSize( 24, 24 ) ),
                                           wxBORDER_NONE );
        btnClose->SetBackgroundColour( m_pal.bg );
        btnClose->SetForegroundColour( m_pal.subText );
        sizer->Add( btnClose, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        outerSizer->Add( sizer, 0, wxEXPAND );

        // Dynamic fuzzy autocomplete chips + live Typo Guard row (hidden until needed)
        m_suggestPanel = new wxPanel( root, wxID_ANY );
        m_suggestPanel->SetBackgroundColour( m_pal.bg );
        m_suggestSizer = new wxBoxSizer( wxHORIZONTAL );
        m_suggestPanel->SetSizer( m_suggestSizer );
        m_suggestPanel->Hide();
        outerSizer->Add( m_suggestPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 5 ) );

        LixteenApplyUiFontToWindowTree( root );
        badgeLbl->SetFont( badgeLbl->GetFont().Bold() );
        LixteenSetWindowFontRole( hint, LIXTEEN_FONT_ROLE::CAPTION );
        m_autoStubChk->SetMinSize( wxSize( m_autoStubChk->GetBestSize().x + FromDIP( 16 ), -1 ) );
        m_stubLenChoice->SetMinSize( wxSize( std::max( FromDIP( 96 ), m_stubLenChoice->GetBestSize().x + FromDIP( 16 ) ), FromDIP( 25 ) ) );
        btnPn->SetMinSize( wxSize( std::max( FromDIP( 58 ), btnPn->GetBestSize().x + FromDIP( 10 ) ), FromDIP( 25 ) ) );
        btnProps->SetMinSize( wxSize( std::max( FromDIP( 54 ), btnProps->GetBestSize().x + FromDIP( 10 ) ), FromDIP( 25 ) ) );

        root->SetSizer( outerSizer );
        auto* frameSizer = new wxBoxSizer( wxVERTICAL );
        frameSizer->Add( root, 1, wxEXPAND );
        SetSizerAndFit( frameSizer );

        ApplyRoundedWindowCorners( this );
        RepositionOverCanvas();

        m_topParent = wxGetTopLevelParent( aFrame );
        if( m_topParent )
        {
            m_topParent->Bind( wxEVT_MOVE, &FloatingNetLabelBar::onParentMove, this );
            m_topParent->Bind( wxEVT_SIZE, &FloatingNetLabelBar::onParentSize, this );
        }

        m_combo->Bind( wxEVT_TEXT, [this]( wxCommandEvent& )
        {
            if( m_suppressChange )
                return;
            m_userEdited = true;
            updateSuggestionsRow( GetText() );
            if( OnTextChanged )
                OnTextChanged( GetText() );
        } );

        m_combo->Bind( wxEVT_COMBOBOX, [this]( wxCommandEvent& )
        {
            if( m_suppressChange )
                return;
            m_userEdited = true;
            updateSuggestionsRow( GetText() );
            if( OnTextChanged )
                OnTextChanged( GetText() );
        } );

        m_combo->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& )
        {
            if( OnConfirmToCanvas )
                OnConfirmToCanvas( GetText() );
        } );

        m_autoStubChk->Bind( wxEVT_CHECKBOX, [this]( wxCommandEvent& )
        {
            s_autoPinStubEnabled = m_autoStubChk->GetValue();
            if( m_stubLenChoice )
                m_stubLenChoice->Enable( s_autoPinStubEnabled );
            ReturnFocusToCanvas();
        } );

        m_stubLenChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            static constexpr int kLens[3] = { 100, 150, 200 };
            const int idx = std::clamp( m_stubLenChoice->GetSelection(), 0, 2 );
            s_autoPinStubMils = kLens[idx];
            ReturnFocusToCanvas();
        } );

        auto fireCancelOnce = [this]()
        {
            if( m_cancelDispatched )
                return;
            m_cancelDispatched = true;
            ReturnFocusToCanvas();
            if( OnCancel )
                OnCancel();
        };

        m_combo->Bind( wxEVT_KEY_DOWN, [fireCancelOnce]( wxKeyEvent& aEvt )
        {
            if( aEvt.GetKeyCode() == WXK_ESCAPE )
            {
                fireCancelOnce();
                return;
            }
            aEvt.Skip();
        } );

        Bind( wxEVT_CHAR_HOOK, [this, fireCancelOnce]( wxKeyEvent& aEvt )
        {
            const int code = aEvt.GetKeyCode();
            if( code == WXK_ESCAPE )
            {
                fireCancelOnce();
                return;
            }
            if( code == WXK_RETURN || code == WXK_NUMPAD_ENTER )
            {
                if( OnConfirmToCanvas )
                    OnConfirmToCanvas( GetText() );
                return;
            }
            if( code == WXK_TAB )
            {
                if( OnConfirmToCanvas )
                    OnConfirmToCanvas( GetText() );
                return;
            }
            aEvt.Skip();
        } );

        btnPn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            SetTextSilent( ToggleDiffSuffix( GetText() ), true );
            m_userEdited = true;
            if( OnTextChanged )
                OnTextChanged( GetText() );
            FocusAndSelectInput();
        } );

        btnRot->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( OnRotate )
                OnRotate();
            ReturnFocusToCanvas();
        } );

        btnProps->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( OnOpenFullProps )
                OnOpenFullProps();
        } );

        btnClose->Bind( wxEVT_BUTTON, [fireCancelOnce]( wxCommandEvent& )
        {
            fireCancelOnce();
        } );
    }

    ~FloatingNetLabelBar() override
    {
        if( m_topParent )
        {
            m_topParent->Unbind( wxEVT_MOVE, &FloatingNetLabelBar::onParentMove, this );
            m_topParent->Unbind( wxEVT_SIZE, &FloatingNetLabelBar::onParentSize, this );
        }
    }

    wxString GetText() const
    {
        return m_combo ? m_combo->GetValue().Trim( true ).Trim( false ) : wxString();
    }

    bool WasUserEdited() const { return m_userEdited; }
    void ResetUserEdited() { m_userEdited = false; }
    bool GetAutoPinStubEnabled() const { return s_autoPinStubEnabled; }
    int  GetAutoPinStubLengthMils() const { return s_autoPinStubMils; }

    void RefreshProjectNets( const wxArrayString& aChoices )
    {
        m_allNetsUtf8.clear();
        for( const wxString& c : aChoices )
            m_allNetsUtf8.push_back( c.ToUTF8().data() );
        m_netCounts = lixteen::sch_pro::CollectProjectNetOccurrenceCounts( m_frame );
    }

    void SetTextSilent( const wxString& aText, bool aSelectAll = false )
    {
        if( !m_combo )
            return;
        m_suppressChange = true;
        m_combo->ChangeValue( aText );
        if( aSelectAll )
            m_combo->SelectAll();
        m_suppressChange = false;
        updateSuggestionsRow( wxEmptyString );
    }

    void ShowWithoutStealingFocus()
    {
        RepositionOverCanvas();
#ifdef __WXMSW__
        if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
        {
            ::ShowWindow( hwnd, SW_SHOWNOACTIVATE );
            ReturnFocusToCanvas();
            return;
        }
#endif
        ShowWithoutActivating();
        ReturnFocusToCanvas();
    }

    void FocusAndSeedChar( wxUniChar aCh )
    {
        const wxString seeded( aCh );
        SetTextSilent( seeded, false );
        m_userEdited = true;
        updateSuggestionsRow( seeded );
        if( OnTextChanged )
            OnTextChanged( seeded );

        if( !IsShown() )
            Show();
        Raise();
#ifdef __WXMSW__
        if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
            ::SetActiveWindow( hwnd );
#endif
        if( m_combo )
        {
            m_combo->SetFocus();
            m_combo->SetInsertionPointEnd();
            wxWeakRef<wxComboBox> comboRef( m_combo );
            CallAfter( [comboRef]()
            {
                if( auto* cb = comboRef.get() )
                {
                    cb->SetFocus();
                    cb->SetInsertionPointEnd();
                }
            } );
        }
    }

    void FocusAndSelectInput()
    {
        if( !IsShown() )
            Show();
        Raise();
#ifdef __WXMSW__
        if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
            ::SetActiveWindow( hwnd );
#endif
        if( m_combo )
        {
            m_combo->SetFocus();
            m_combo->SelectAll();
            wxWeakRef<wxComboBox> comboRef( m_combo );
            CallAfter( [comboRef]()
            {
                if( auto* cb = comboRef.get() )
                {
                    cb->SetFocus();
                    cb->SelectAll();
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
        wxWindow*      canvas = m_frame->GetCanvas();
        const wxSize   csz = canvas->GetClientSize();
        const wxSize   bsz = GetSize();
        const int      x = std::max( FromDIP( 8 ), ( csz.x - bsz.x ) / 2 );
        const int      y = FromDIP( 10 );
        const wxPoint  screenPt = canvas->ClientToScreen( wxPoint( x, y ) );
        SetPosition( screenPt );
    }

    std::function<void( const wxString& )> OnTextChanged;
    std::function<void( const wxString& )> OnConfirmToCanvas;
    std::function<void()>                  OnRotate;
    std::function<void()>                  OnOpenFullProps;
    std::function<void()>                  OnCancel;

private:
    void updateSuggestionsRow( const wxString& aQuery )
    {
        if( !m_suggestPanel || !m_suggestSizer )
            return;

        m_suggestPanel->DestroyChildren();
        m_suggestSizer->Clear( false );

        const std::string qUtf8 = aQuery.ToUTF8().data();
        bool              anyShown = false;

        wxFont chipFont = GetFont();
        chipFont.SetPointSize( std::max( 8, chipFont.GetPointSize() - 1 ) );

        // 1. Live Typo Guard suggestion (highest priority)
        if( !qUtf8.empty() )
        {
            const auto typo = lixteen::cad::DetectNetTypoSuggestion( qUtf8, m_netCounts, 2 );
            if( typo.has_suggestion )
            {
                const wxString sugWx = wxString::FromUTF8( typo.suggested_net );
                auto* btnTypo = new wxButton(
                        m_suggestPanel, wxID_ANY,
                        wxString::Format( wxString::FromUTF8( "⚠ 疑似拼写错 → 改用 %s (%d处)" ),
                                          sugWx, typo.suggested_count ),
                        wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT | wxBORDER_NONE );
                btnTypo->SetBackgroundColour( wxColour( 217, 119, 6 ) );
                btnTypo->SetForegroundColour( *wxWHITE );
                btnTypo->SetFont( chipFont );
                btnTypo->Bind( wxEVT_BUTTON, [this, sugWx]( wxCommandEvent& )
                {
                    SetTextSilent( sugWx, false );
                    m_userEdited = true;
                    if( OnConfirmToCanvas )
                        OnConfirmToCanvas( sugWx );
                } );
                m_suggestSizer->Add( btnTypo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
                anyShown = true;
            }

            // 2. Real-time fuzzy substring/subsequence net autocomplete chips
            const auto hits = lixteen::cad::FilterFuzzyNetNames( m_allNetsUtf8, qUtf8, 5 );
            if( !hits.empty() && !( hits.size() == 1 && hits[0] == qUtf8 ) )
            {
                auto* cap = new wxStaticText( m_suggestPanel, wxID_ANY, wxString::FromUTF8( "匹配网络:" ) );
                cap->SetForegroundColour( m_pal.subText );
                cap->SetFont( chipFont );
                m_suggestSizer->Add( cap, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

                for( const std::string& h : hits )
                {
                    if( h == qUtf8 )
                        continue;
                    const wxString hw = wxString::FromUTF8( h );
                    auto* chip = new wxButton( m_suggestPanel, wxID_ANY, hw, wxDefaultPosition,
                                               wxDefaultSize, wxBU_EXACTFIT | wxBORDER_SIMPLE );
                    chip->SetBackgroundColour( m_pal.inputBg );
                    chip->SetForegroundColour( m_pal.accentBg );
                    chip->SetFont( chipFont );
                    chip->Bind( wxEVT_BUTTON, [this, hw]( wxCommandEvent& )
                    {
                        SetTextSilent( hw, false );
                        m_userEdited = true;
                        if( OnConfirmToCanvas )
                            OnConfirmToCanvas( hw );
                    } );
                    m_suggestSizer->Add( chip, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
                    anyShown = true;
                }
            }
        }

        m_suggestPanel->Show( anyShown );
        Layout();
        Fit();
        RepositionOverCanvas();
    }

    void onParentMove( wxMoveEvent& aEvt )
    {
        RepositionOverCanvas();
        aEvt.Skip();
    }
    void onParentSize( wxSizeEvent& aEvt )
    {
        RepositionOverCanvas();
        aEvt.Skip();
    }

    static inline bool s_autoPinStubEnabled = true;
    static inline int  s_autoPinStubMils    = 150;

    SCH_EDIT_FRAME*                      m_frame;
    wxWindow*                            m_topParent = nullptr;
    bool                                 m_dark;
    InlineBarPalette                     m_pal;
    std::vector<std::string>             m_allNetsUtf8;
    std::unordered_map<std::string, int> m_netCounts;
    wxComboBox*                          m_combo = nullptr;
    wxCheckBox*                          m_autoStubChk = nullptr;
    wxChoice*                            m_stubLenChoice = nullptr;
    wxPanel*                             m_suggestPanel = nullptr;
    wxBoxSizer*                          m_suggestSizer = nullptr;
    bool                                 m_suppressChange = false;
    bool                                 m_userEdited = false;
    bool                                 m_cancelDispatched = false;
};

// ============================================================================
// Floating Differential Pair Directive Bar (Pure Marker + Real-Time Naming Check)
// ============================================================================
class FloatingDiffPairBar : public wxFrame
{
public:
    enum class StatusKind
    {
        Neutral,
        OkPaired,
        InfoValid,
        Warning,
        Error
    };

    FloatingDiffPairBar( SCH_EDIT_FRAME* aFrame, const wxString& aInitialClass ) :
            wxFrame( wxGetTopLevelParent( aFrame ), wxID_ANY, wxEmptyString, wxDefaultPosition,
                     wxDefaultSize, wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR | wxBORDER_NONE ),
            m_frame( aFrame ),
            m_dark( IsCanvasDarkTheme( aFrame ) ),
            m_pal( MakeInlineBarPalette( m_dark ) )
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
            const wxSize sz = root->GetClientSize();
            dc.SetPen( wxPen( m_pal.border, 1 ) );
            dc.SetBrush( *wxTRANSPARENT_BRUSH );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );
        } );

        auto* sizer = new wxBoxSizer( wxHORIZONTAL );

        // Dynamic Validation Status Pill
        m_statusBadge = new wxPanel( root, wxID_ANY );
        m_statusBadge->SetBackgroundColour( m_pal.dangerBg );
        auto* statusSizer = new wxBoxSizer( wxHORIZONTAL );
        m_statusLabel = new wxStaticText(
                m_statusBadge, wxID_ANY,
                wxString::FromUTF8( "差分对标志 · 点击导线放置（自动校验 _P/_N、_P/_M、+/- 命名）" ) );
        m_statusLabel->SetForegroundColour( m_pal.dangerFg );
        wxFont sf = m_statusLabel->GetFont();
        sf.MakeBold();
        m_statusLabel->SetFont( sf );
        statusSizer->Add( m_statusLabel, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 9 ) );
        m_statusBadge->SetSizer( statusSizer );
        sizer->Add( m_statusBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

        // Netclass impedance dropdown
        wxStaticText* clsCap = new wxStaticText( root, wxID_ANY, wxString::FromUTF8( "阻抗类:" ) );
        clsCap->SetForegroundColour( m_pal.subText );
        sizer->Add( clsCap, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 8 ) );

        m_classCodes = { wxS( "DIFF_90R" ), wxS( "DIFF_100R" ), wxS( "DIFF_85R" ),
                         wxS( "DIFF_120R" ), wxS( "DIFF_PAIR" ) };
        wxArrayString clsLabels;
        clsLabels.Add( wxString::FromUTF8( "90Ω USB (DIFF_90R)" ) );
        clsLabels.Add( wxString::FromUTF8( "100Ω MIPI/ETH/HDMI (DIFF_100R)" ) );
        clsLabels.Add( wxString::FromUTF8( "85Ω PCIe (DIFF_85R)" ) );
        clsLabels.Add( wxString::FromUTF8( "120Ω CAN/485 (DIFF_120R)" ) );
        clsLabels.Add( wxString::FromUTF8( "通用差分 (DIFF_PAIR)" ) );

        m_classChoice = new wxChoice( root, wxID_ANY, wxDefaultPosition,
                                      FromDIP( wxSize( 264, -1 ) ), clsLabels );
        int selIdx = 1; // Default 100Ω
        for( size_t i = 0; i < m_classCodes.size(); ++i )
        {
            if( m_classCodes[i].IsSameAs( aInitialClass, false ) )
            {
                selIdx = static_cast<int>( i );
                break;
            }
        }
        m_classChoice->SetSelection( selIdx );
        sizer->Add( m_classChoice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

        // Subtle hint
        wxStaticText* hint = new wxStaticText(
                root, wxID_ANY, wxString::FromUTF8( "Space 换方位 · 右键/Esc 退出" ) );
        hint->SetForegroundColour( m_pal.subText );
        wxFont hf = hint->GetFont();
        hf.SetPointSize( std::max( 8, hf.GetPointSize() - 1 ) );
        hint->SetFont( hf );
        sizer->Add( hint, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 8 ) );

        // Close button
        wxButton* btnClose = new wxButton( root, wxID_ANY, wxS( "×" ),
                                           wxDefaultPosition, FromDIP( wxSize( 24, 24 ) ),
                                           wxBORDER_NONE );
        btnClose->SetBackgroundColour( m_pal.bg );
        btnClose->SetForegroundColour( m_pal.subText );
        sizer->Add( btnClose, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 6 ) );

        LixteenApplyUiFontToWindowTree( root );
        m_statusLabel->SetFont( m_statusLabel->GetFont().Bold() );
        LixteenSetWindowFontRole( hint, LIXTEEN_FONT_ROLE::CAPTION );
        m_classChoice->SetMinSize( wxSize( std::max( FromDIP( 264 ), m_classChoice->GetBestSize().x + FromDIP( 18 ) ), -1 ) );

        root->SetSizer( sizer );
        auto* frameSizer = new wxBoxSizer( wxVERTICAL );
        frameSizer->Add( root, 1, wxEXPAND );
        SetSizerAndFit( frameSizer );

        ApplyRoundedWindowCorners( this );
        RepositionOverCanvas();

        m_topParent = wxGetTopLevelParent( aFrame );
        if( m_topParent )
        {
            m_topParent->Bind( wxEVT_MOVE, &FloatingDiffPairBar::onParentMove, this );
            m_topParent->Bind( wxEVT_SIZE, &FloatingDiffPairBar::onParentSize, this );
        }

        m_classChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            if( OnConfigChanged )
                OnConfigChanged();
            ReturnFocusToCanvas();
        } );
        auto fireDiffCancelOnce = [this]()
        {
            if( m_cancelDispatched )
                return;
            m_cancelDispatched = true;
            ReturnFocusToCanvas();
            if( OnCancel )
                OnCancel();
        };
        btnClose->Bind( wxEVT_BUTTON, [fireDiffCancelOnce]( wxCommandEvent& )
        {
            fireDiffCancelOnce();
        } );

        Bind( wxEVT_CHAR_HOOK, [this, fireDiffCancelOnce]( wxKeyEvent& aEvt )
        {
            const int code = aEvt.GetKeyCode();
            if( code == WXK_ESCAPE )
            {
                fireDiffCancelOnce();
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

    ~FloatingDiffPairBar() override
    {
        if( m_topParent )
        {
            m_topParent->Unbind( wxEVT_MOVE, &FloatingDiffPairBar::onParentMove, this );
            m_topParent->Unbind( wxEVT_SIZE, &FloatingDiffPairBar::onParentSize, this );
        }
    }

    wxString GetNetclass() const
    {
        if( !m_classChoice )
            return wxS( "DIFF_100R" );
        int idx = m_classChoice->GetSelection();
        if( idx >= 0 && idx < static_cast<int>( m_classCodes.size() ) )
            return m_classCodes[static_cast<size_t>( idx )];
        return wxS( "DIFF_100R" );
    }

    void SetValidationStatus( StatusKind aKind, const wxString& aText )
    {
        if( !m_statusBadge || !m_statusLabel )
            return;

        wxColour bg = m_pal.dangerBg;
        wxColour fg = m_pal.dangerFg;
        switch( aKind )
        {
        case StatusKind::Neutral:
            bg = m_pal.dangerBg;
            fg = m_pal.dangerFg;
            break;
        case StatusKind::OkPaired:
            bg = m_pal.okBg;
            fg = m_pal.okFg;
            break;
        case StatusKind::InfoValid:
            bg = m_pal.accentBg;
            fg = m_pal.accentFg;
            break;
        case StatusKind::Warning:
            bg = wxColour( 217, 119, 6 ); // crisp amber
            fg = wxColour( 255, 255, 255 );
            break;
        case StatusKind::Error:
            bg = m_pal.dangerBg;
            fg = m_pal.dangerFg;
            break;
        }

        m_statusBadge->SetBackgroundColour( bg );
        m_statusLabel->SetForegroundColour( fg );
        m_statusLabel->SetLabel( aText );
        m_statusBadge->Layout();
        Layout();
        Fit();
        RepositionOverCanvas();
        Refresh();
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
        wxWindow*     canvas = m_frame->GetCanvas();
        const wxSize  csz = canvas->GetClientSize();
        const wxSize  bsz = GetSize();
        const int     x = std::max( FromDIP( 8 ), ( csz.x - bsz.x ) / 2 );
        const int     y = FromDIP( 10 );
        const wxPoint screenPt = canvas->ClientToScreen( wxPoint( x, y ) );
        SetPosition( screenPt );
    }

    std::function<void()> OnConfigChanged;
    std::function<void()> OnCancel;

private:
    void onParentMove( wxMoveEvent& aEvt )
    {
        RepositionOverCanvas();
        aEvt.Skip();
    }
    void onParentSize( wxSizeEvent& aEvt )
    {
        RepositionOverCanvas();
        aEvt.Skip();
    }

    SCH_EDIT_FRAME*       m_frame;
    wxWindow*             m_topParent = nullptr;
    bool                  m_dark;
    InlineBarPalette      m_pal;
    wxPanel*              m_statusBadge = nullptr;
    wxStaticText*         m_statusLabel = nullptr;
    wxChoice*             m_classChoice = nullptr;
    std::vector<wxString> m_classCodes;
    bool                  m_cancelDispatched = false;
};

// ============================================================================
// AD-Style In-Place Canvas Editor for Existing Net Labels (Click/Double-Click)
// ============================================================================
enum class InPlaceEditResult
{
    Cancelled,
    Committed,
    OpenFullProperties
};

inline InPlaceEditResult ShowInPlaceNetLabelEditor( SCH_EDIT_FRAME* aFrame, SCH_LABEL_BASE* aLabel,
                                                    int aDefaultScope = 0 )
{
    if( !aFrame || !aLabel || !aFrame->GetCanvas() )
        return InPlaceEditResult::Cancelled;

    const bool             dark      = IsCanvasDarkTheme( aFrame );
    const InlineBarPalette pal       = MakeInlineBarPalette( dark );
    const wxString         origText  = UnescapeString( aLabel->GetText() ).Trim( true ).Trim( false );
    const wxArrayString    choices   = CollectExistingNetNames( aFrame );
    const auto             counts    = lixteen::sch_pro::CollectProjectNetOccurrenceCounts( aFrame );
    const auto [sheetCnt, projCnt]   = lixteen::sch_pro::CountMatchingNetLabels( aFrame, origText );

    wxDialog dlg( aFrame, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                  wxBORDER_NONE | wxSTAY_ON_TOP );
    dlg.SetDoubleBuffered( true );
    dlg.SetBackgroundColour( pal.bg );

    wxPanel* root = new wxPanel( &dlg, wxID_ANY );
    root->SetDoubleBuffered( true );
    root->SetBackgroundColour( pal.bg );
    root->Bind( wxEVT_PAINT, [pal, root]( wxPaintEvent& )
    {
        wxPaintDC dc( root );
        dc.SetBackground( wxBrush( pal.bg ) );
        dc.Clear();
        const wxSize sz = root->GetClientSize();
        dc.SetPen( wxPen( pal.accentBg, 2 ) );
        dc.SetBrush( *wxTRANSPARENT_BRUSH );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );
    } );

    auto* outerSizer = new wxBoxSizer( wxVERTICAL );
    auto* sizer = new wxBoxSizer( wxHORIZONTAL );

    wxComboBox* combo = new wxComboBox( root, wxID_ANY, origText, wxDefaultPosition,
                                        dlg.FromDIP( wxSize( 205, -1 ) ), choices,
                                        wxCB_DROPDOWN | wxTE_PROCESS_ENTER );
    combo->SetBackgroundColour( pal.inputBg );
    combo->SetForegroundColour( pal.text );
    sizer->Add( combo, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, dlg.FromDIP( 5 ) );

    wxButton* btnOk = new wxButton( root, wxID_ANY, wxString::FromUTF8( "✓" ),
                                    wxDefaultPosition, dlg.FromDIP( wxSize( 26, 24 ) ),
                                    wxBORDER_NONE );
    btnOk->SetBackgroundColour( pal.accentBg );
    btnOk->SetForegroundColour( pal.accentFg );
    btnOk->SetToolTip( wxString::FromUTF8( "确认修改 (Enter)" ) );
    sizer->Add( btnOk, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP( 4 ) );

    wxButton* btnMore = new wxButton( root, wxID_ANY, wxString::FromUTF8( "⚙" ),
                                      wxDefaultPosition, dlg.FromDIP( wxSize( 26, 24 ) ),
                                      wxBORDER_NONE );
    btnMore->SetBackgroundColour( pal.bg );
    btnMore->SetForegroundColour( pal.subText );
    btnMore->SetToolTip( wxString::FromUTF8( "打开完整标号属性对话框" ) );
    sizer->Add( btnMore, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, dlg.FromDIP( 4 ) );
    outerSizer->Add( sizer, 0, wxEXPAND );

    // Scope Selector row (仅此处 | 本页同名 | 全工程同名)
    int selectedScope = std::clamp( aDefaultScope, 0, 2 );
    if( projCnt <= 1 && selectedScope > 0 )
        selectedScope = 0;

    wxButton* scopeBtns[3] = { nullptr, nullptr, nullptr };
    auto styleScopeBtns = [&]()
    {
        for( int i = 0; i < 3; ++i )
        {
            if( !scopeBtns[i] )
                continue;
            const bool active = ( i == selectedScope );
            scopeBtns[i]->SetBackgroundColour( active ? pal.accentBg : pal.inputBg );
            scopeBtns[i]->SetForegroundColour( active ? pal.accentFg : pal.subText );
        }
    };

    if( projCnt > 1 || aDefaultScope > 0 )
    {
        auto* scopeRow = new wxBoxSizer( wxHORIZONTAL );
        wxFont sf = dlg.GetFont();
        sf.SetPointSize( std::max( 8, sf.GetPointSize() - 1 ) );

        const wxString labels[3] = {
            wxString::FromUTF8( "仅此处" ),
            wxString::Format( wxString::FromUTF8( "本页同名(%d)" ), std::max( 1, sheetCnt ) ),
            wxString::Format( wxString::FromUTF8( "全工程同名(%d)" ), std::max( 1, projCnt ) )
        };
        for( int i = 0; i < 3; ++i )
        {
            scopeBtns[i] = new wxButton( root, wxID_ANY, labels[i], wxDefaultPosition,
                                         wxDefaultSize, wxBU_EXACTFIT | wxBORDER_NONE );
            scopeBtns[i]->SetFont( sf );
            scopeBtns[i]->Bind( wxEVT_BUTTON, [&, i]( wxCommandEvent& )
            {
                selectedScope = i;
                styleScopeBtns();
                combo->SetFocus();
            } );
            scopeRow->Add( scopeBtns[i], 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP( 4 ) );
        }
        styleScopeBtns();
        outerSizer->Add( scopeRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP( 5 ) );
    }

    // Live Typo Guard banner (appears dynamically when typing a singleton near-duplicate net)
    wxButton* btnTypoFix = new wxButton( root, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                         wxDefaultSize, wxBU_EXACTFIT | wxBORDER_NONE );
    btnTypoFix->SetBackgroundColour( wxColour( 217, 119, 6 ) );
    btnTypoFix->SetForegroundColour( *wxWHITE );
    wxFont tf = dlg.GetFont();
    tf.SetPointSize( std::max( 8, tf.GetPointSize() - 1 ) );
    btnTypoFix->SetFont( tf );
    btnTypoFix->Hide();
    outerSizer->Add( btnTypoFix, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP( 5 ) );

    wxString currentTypoSuggestion;
    auto updateTypoBanner = [&]()
    {
        const wxString cur = combo->GetValue().Trim( true ).Trim( false );
        const auto sug = lixteen::cad::DetectNetTypoSuggestion( cur.ToUTF8().data(), counts, 2 );
        if( sug.has_suggestion )
        {
            currentTypoSuggestion = wxString::FromUTF8( sug.suggested_net );
            btnTypoFix->SetLabel( wxString::Format(
                    wxString::FromUTF8( "⚠ 疑似拼写错 → 一键改为 %s (%d处)" ),
                    currentTypoSuggestion, sug.suggested_count ) );
            btnTypoFix->Show();
        }
        else
        {
            currentTypoSuggestion.Clear();
            btnTypoFix->Hide();
        }
        root->Layout();
        dlg.Fit();
    };

    root->SetSizer( outerSizer );
    auto* dlgSizer = new wxBoxSizer( wxVERTICAL );
    dlgSizer->Add( root, 1, wxEXPAND );
    dlg.SetSizerAndFit( dlgSizer );
    ApplyRoundedWindowCorners( &dlg );

    // Position right over the label on screen
    wxWindow*     canvas = aFrame->GetCanvas();
    KIGFX::VIEW*  view = aFrame->GetCanvas()->GetView();
    const VECTOR2D scr = view->ToScreen( VECTOR2D( aLabel->GetPosition() ) );
    const wxSize   csz = canvas->GetClientSize();
    const wxSize   dsz = dlg.GetSize();
    int            cx = static_cast<int>( scr.x ) - dlg.FromDIP( 14 );
    int            cy = static_cast<int>( scr.y ) - dsz.y - dlg.FromDIP( 6 );
    if( cy < dlg.FromDIP( 8 ) )
        cy = static_cast<int>( scr.y ) + dlg.FromDIP( 10 );
    cx = std::clamp( cx, dlg.FromDIP( 6 ), std::max( dlg.FromDIP( 6 ), csz.x - dsz.x - dlg.FromDIP( 6 ) ) );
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

    combo->Bind( wxEVT_TEXT, [&]( wxCommandEvent& ) { updateTypoBanner(); } );
    btnTypoFix->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        if( !currentTypoSuggestion.IsEmpty() )
        {
            combo->SetValue( currentTypoSuggestion );
            finishModal( InPlaceEditResult::Committed );
        }
    } );
    combo->Bind( wxEVT_TEXT_ENTER, [&]( wxCommandEvent& )
    {
        finishModal( InPlaceEditResult::Committed );
    } );
    btnOk->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        finishModal( InPlaceEditResult::Committed );
    } );
    btnMore->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        finishModal( InPlaceEditResult::OpenFullProperties );
    } );
    dlg.Bind( wxEVT_CHAR_HOOK, [&]( wxKeyEvent& aEvt )
    {
        const int code = aEvt.GetKeyCode();
        if( code == WXK_ESCAPE )
        {
            finishModal( InPlaceEditResult::Cancelled );
            return;
        }
        if( code == WXK_RETURN || code == WXK_NUMPAD_ENTER )
        {
            finishModal( InPlaceEditResult::Committed );
            return;
        }
        aEvt.Skip();
    } );
    // Clicking outside commits like AD / Figma / Excel (ignore initial activation race)
    bool armedDeactivate = false;
#ifndef __WXMSW__
    bool comboDropdownOpen = false;
    if( combo )
    {
        combo->Bind( wxEVT_COMBOBOX_DROPDOWN, [&]( wxCommandEvent& aEvt )
        {
            comboDropdownOpen = true;
            aEvt.Skip();
        } );
        combo->Bind( wxEVT_COMBOBOX_CLOSEUP, [&]( wxCommandEvent& aEvt )
        {
            comboDropdownOpen = false;
            aEvt.Skip();
        } );
    }
#endif
    wxTimer armTimer( &dlg );
    dlg.Bind( wxEVT_TIMER, [&]( wxTimerEvent& ) { armedDeactivate = true; }, armTimer.GetId() );
    armTimer.StartOnce( 160 );
    dlg.Bind( wxEVT_ACTIVATE, [&]( wxActivateEvent& aEvt )
    {
        bool dropdownOpen = false;
#ifdef __WXMSW__
        if( combo && combo->GetHWND() )
            dropdownOpen = ( ::SendMessage( reinterpret_cast<HWND>( combo->GetHWND() ),
                                            CB_GETDROPPEDSTATE, 0, 0 ) != 0 );
#else
        dropdownOpen = comboDropdownOpen;
#endif
        if( !aEvt.GetActive() && armedDeactivate && !dropdownOpen )
            finishModal( InPlaceEditResult::Committed );
        aEvt.Skip();
    } );

    updateTypoBanner();
    combo->SetFocus();
    combo->SelectAll();
    dlg.ShowModal();

    if( result == InPlaceEditResult::Committed )
    {
        const wxString newText = combo->GetValue().Trim( true ).Trim( false );
        if( !newText.IsEmpty() && newText != origText )
        {
            const int renamed = lixteen::sch_pro::RenameNetLabelsInScope(
                    aFrame, aLabel, newText, selectedScope );
            if( renamed > 1 )
            {
                aFrame->SetStatusText( wxString::Format(
                        wxString::FromUTF8( "✓ 已同步重命名 %d 处网络标号：%s → %s（单次 Ctrl+Z 可撤销）" ),
                        renamed, origText, newText ) );
            }
        }
    }

    return result;
}

/**
 * Floating top-center AD-style Direct Power Port bar:
 * Lets the engineer place VCC / GND / +3V3 / +5V / Arrow / Wave / Circle / Signal GND / Earth
 * directly on the canvas with ZERO modal library popups, pressing Tab at any time to rename
 * the power rail or switch port style live on the cursor.
 */
class FloatingPowerPortBar : public wxFrame
{
public:
    enum PowerStyle : int
    {
        STYLE_BAR = 0,
        STYLE_GND = 1,
        STYLE_ARROW = 2,
        STYLE_WAVE = 3,
        STYLE_CIRCLE = 4,
        STYLE_SIGNAL_GND = 5,
        STYLE_EARTH = 6,
        STYLE_PWR_FLAG = 7
    };

    struct Callbacks
    {
        std::function<void( const wxString& )> onNetChanged;
        std::function<void( int )>             onStyleChanged;
        std::function<void()>                  onRotate;
        std::function<void()>                  onOpenLibrary;
        std::function<void()>                  onCancel;
    };

    FloatingPowerPortBar( SCH_EDIT_FRAME* aFrame,
                          const wxString& aInitialNet,
                          int aInitialStyle,
                          Callbacks aCallbacks ) :
            wxFrame( wxGetTopLevelParent( aFrame ), wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                     wxFRAME_NO_TASKBAR | wxFRAME_FLOAT_ON_PARENT | wxBORDER_NONE ),
            m_frame( aFrame ),
            m_topParent( wxGetTopLevelParent( aFrame ) ),
            m_callbacks( std::move( aCallbacks ) ),
            m_pal( MakeInlineBarPalette( IsCanvasDarkTheme( aFrame ) ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetBackgroundColour( m_pal.bg );

        wxPanel* root = new wxPanel( this, wxID_ANY );
        root->SetBackgroundColour( m_pal.bg );

        auto* sizer = new wxBoxSizer( wxHORIZONTAL );

        wxStaticText* pill = new wxStaticText( root, wxID_ANY, wxString::FromUTF8( " 电源端口 " ) );
        pill->SetBackgroundColour( wxColour( 200, 48, 42 ) );
        pill->SetForegroundColour( *wxWHITE );
        wxFont f = pill->GetFont();
        f.MakeBold();
        pill->SetFont( f );
        sizer->Add( pill, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

        wxStaticText* lblNet = new wxStaticText( root, wxID_ANY, wxString::FromUTF8( "网络:" ) );
        lblNet->SetForegroundColour( m_pal.subText );
        sizer->Add( lblNet, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 8 ) );

        wxArrayString choices;
        static const char* kPresets[] = {
            "VCC", "GND", "+3V3", "+5V", "+12V", "-5V", "+1V8", "VBAT", "VBUS", "SGND", "EARTH", "AGND", "DGND"
        };
        std::set<wxString> seen;
        for( const char* p : kPresets )
        {
            wxString s = wxString::FromUTF8( p );
            if( seen.insert( s ).second )
                choices.Add( s );
        }
        for( const wxString& n : CollectExistingNetNames( aFrame ) )
        {
            if( seen.insert( n ).second )
                choices.Add( n );
        }

        m_netCombo = new wxComboBox( root, wxID_ANY, aInitialNet, wxDefaultPosition,
                                     FromDIP( wxSize( 128, 24 ) ), choices,
                                     wxCB_DROPDOWN | wxTE_PROCESS_ENTER );
        m_netCombo->SetBackgroundColour( m_pal.inputBg );
        m_netCombo->SetForegroundColour( m_pal.text );
        m_netCombo->SetToolTip( wxString::FromUTF8( "输入任意电源/地网络名（Tab 快捷聚焦 · Enter 返回画布）" ) );
        sizer->Add( m_netCombo, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

        wxStaticText* lblStyle = new wxStaticText( root, wxID_ANY, wxString::FromUTF8( "样式:" ) );
        lblStyle->SetForegroundColour( m_pal.subText );
        sizer->Add( lblStyle, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 8 ) );

        wxArrayString styles;
        styles.Add( wxString::FromUTF8( "Bar 横杠 (┳)" ) );
        styles.Add( wxString::FromUTF8( "GND 三横线" ) );
        styles.Add( wxString::FromUTF8( "箭头型 (↑)" ) );
        styles.Add( wxString::FromUTF8( "波纹型 (~)" ) );
        styles.Add( wxString::FromUTF8( "环型 (○)" ) );
        styles.Add( wxString::FromUTF8( "信号地 (▽)" ) );
        styles.Add( wxString::FromUTF8( "大地 (⏚)" ) );
        styles.Add( wxString::FromUTF8( "PWR_FLAG" ) );

        m_styleChoice = new wxChoice( root, wxID_ANY, wxDefaultPosition,
                                      FromDIP( wxSize( 148, 25 ) ), styles );
        m_styleChoice->SetSelection( std::clamp( aInitialStyle, 0, 7 ) );
        m_styleChoice->SetBackgroundColour( m_pal.inputBg );
        m_styleChoice->SetForegroundColour( m_pal.text );
        sizer->Add( m_styleChoice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

        auto makeBtn = [&]( const char* aTxt, const char* aTip ) -> wxButton*
        {
            wxButton* b = new wxButton( root, wxID_ANY, wxString::FromUTF8( aTxt ),
                                        wxDefaultPosition, wxDefaultSize,
                                        wxBU_EXACTFIT | wxBORDER_NONE );
            b->SetMinSize( FromDIP( wxSize( 28, 24 ) ) );
            b->SetBackgroundColour( m_pal.inputBg );
            b->SetForegroundColour( m_pal.text );
            b->SetToolTip( wxString::FromUTF8( aTip ) );
            return b;
        };

        wxButton* btnRot = makeBtn( " ↻ ", "旋转 90° (Space / R)" );
        wxButton* btnLib = makeBtn( " 库... ", "打开完整电源符号库" );
        wxButton* btnEsc = makeBtn( " 完成 (Esc) ", "结束电源放置 (Esc / 右键)" );

        sizer->Add( btnRot, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );
        sizer->Add( btnLib, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );
        sizer->Add( btnEsc, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 6 ) );

        LixteenApplyUiFontToWindowTree( root );
        m_styleChoice->SetMinSize( wxSize( std::max( FromDIP( 148 ), m_styleChoice->GetBestSize().x + FromDIP( 16 ) ), FromDIP( 25 ) ) );

        root->SetSizer( sizer );
        auto* frameSizer = new wxBoxSizer( wxVERTICAL );
        frameSizer->Add( root, 1, wxEXPAND | wxALL, 1 );
        SetSizerAndFit( frameSizer );
        ApplyRoundedWindowCorners( this );
        Reposition();

        root->Bind( wxEVT_PAINT, [this, root]( wxPaintEvent& )
        {
            wxPaintDC dc( root );
            dc.SetBrush( wxBrush( m_pal.bg ) );
            dc.SetPen( wxPen( m_pal.border, 1 ) );
            dc.DrawRectangle( root->GetClientRect() );
        } );

        m_netCombo->Bind( wxEVT_TEXT, [this]( wxCommandEvent& aEvt )
        {
            if( !m_suppressEvents && m_callbacks.onNetChanged )
                m_callbacks.onNetChanged( m_netCombo->GetValue() );
            aEvt.Skip();
        } );
        m_netCombo->Bind( wxEVT_COMBOBOX, [this]( wxCommandEvent& aEvt )
        {
            if( !m_suppressEvents && m_callbacks.onNetChanged )
                m_callbacks.onNetChanged( m_netCombo->GetValue() );
            ReturnFocusToCanvas();
            aEvt.Skip();
        } );
        m_netCombo->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& )
        {
            ReturnFocusToCanvas();
        } );
        m_styleChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            if( !m_suppressEvents && m_callbacks.onStyleChanged )
                m_callbacks.onStyleChanged( m_styleChoice->GetSelection() );
            ReturnFocusToCanvas();
        } );

        btnRot->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( m_callbacks.onRotate )
                m_callbacks.onRotate();
            ReturnFocusToCanvas();
        } );
        btnLib->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( m_callbacks.onOpenLibrary )
                m_callbacks.onOpenLibrary();
        } );
        auto firePwrCancelOnce = [this]()
        {
            if( m_cancelDispatched )
                return;
            m_cancelDispatched = true;
            ReturnFocusToCanvas();
            if( m_callbacks.onCancel )
                m_callbacks.onCancel();
        };

        m_netCombo->Bind( wxEVT_KEY_DOWN, [firePwrCancelOnce]( wxKeyEvent& aEvt )
        {
            if( aEvt.GetKeyCode() == WXK_ESCAPE )
            {
                firePwrCancelOnce();
                return;
            }
            aEvt.Skip();
        } );

        btnEsc->Bind( wxEVT_BUTTON, [firePwrCancelOnce]( wxCommandEvent& )
        {
            firePwrCancelOnce();
        } );

        Bind( wxEVT_CHAR_HOOK, [this, firePwrCancelOnce]( wxKeyEvent& aEvt )
        {
            const int code = aEvt.GetKeyCode();
            if( code == WXK_ESCAPE )
            {
                firePwrCancelOnce();
                return;
            }
            if( code == WXK_RETURN || code == WXK_NUMPAD_ENTER || code == WXK_TAB )
            {
                ReturnFocusToCanvas();
                return;
            }
            aEvt.Skip();
        } );

        if( m_topParent )
        {
            m_topParent->Bind( wxEVT_MOVE, &FloatingPowerPortBar::onParentMovedOrSized, this );
            m_topParent->Bind( wxEVT_SIZE, &FloatingPowerPortBar::onParentSized, this );
        }
    }

    ~FloatingPowerPortBar() override
    {
        if( m_topParent )
        {
            m_topParent->Unbind( wxEVT_MOVE, &FloatingPowerPortBar::onParentMovedOrSized, this );
            m_topParent->Unbind( wxEVT_SIZE, &FloatingPowerPortBar::onParentSized, this );
        }
    }

    bool Show( bool aShow = true ) override
    {
#ifdef __WXMSW__
        if( !aShow )
        {
            if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
                ::ShowWindow( hwnd, SW_HIDE );
        }
#endif
        return wxFrame::Show( aShow );
    }

    void ShowWithoutStealingFocus()
    {
        Reposition();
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

    void FocusAndSelectInput()
    {
        if( !m_netCombo )
            return;
        Show();
        Raise();
#ifdef __WXMSW__
        if( HWND hwnd = reinterpret_cast<HWND>( GetHWND() ) )
            ::SetActiveWindow( hwnd );
#endif
        m_netCombo->SetFocus();
        m_netCombo->SelectAll();
        wxWeakRef<wxComboBox> comboRef( m_netCombo );
        CallAfter( [comboRef]()
        {
            if( auto* cb = comboRef.get() )
            {
                cb->SetFocus();
                cb->SelectAll();
            }
        } );
    }

    void ReturnFocusToCanvas()
    {
        if( m_frame && m_frame->GetCanvas() )
        {
#ifdef __WXMSW__
            if( wxWindow* tlw = wxGetTopLevelParent( m_frame ) )
            {
                if( HWND hwnd = reinterpret_cast<HWND>( tlw->GetHWND() ) )
                    ::SetActiveWindow( hwnd );
            }
#endif
            m_frame->GetCanvas()->SetFocus();
        }
    }

    void SyncState( const wxString& aNet, int aStyle )
    {
        m_suppressEvents = true;
        if( m_netCombo && m_netCombo->GetValue() != aNet )
            m_netCombo->SetValue( aNet );
        if( m_styleChoice && aStyle >= 0 && aStyle < static_cast<int>( m_styleChoice->GetCount() ) )
            m_styleChoice->SetSelection( aStyle );
        m_suppressEvents = false;
    }

    wxString GetNetName() const
    {
        return m_netCombo ? m_netCombo->GetValue().Trim( true ).Trim( false ) : wxString( wxS( "VCC" ) );
    }

    int GetStyle() const
    {
        return m_styleChoice ? m_styleChoice->GetSelection() : STYLE_BAR;
    }

    void Reposition()
    {
        if( !m_frame || !m_frame->GetCanvas() )
            return;
        wxWindow*    canvas = m_frame->GetCanvas();
        const wxSize csz = canvas->GetClientSize();
        const wxSize bsz = GetSize();
        const int    x = std::max( FromDIP( 8 ), ( csz.x - bsz.x ) / 2 );
        const int    y = FromDIP( 10 );
        SetPosition( canvas->ClientToScreen( wxPoint( x, y ) ) );
    }

private:
    void onParentMovedOrSized( wxMoveEvent& aEvt )
    {
        Reposition();
        aEvt.Skip();
    }

    void onParentSized( wxSizeEvent& aEvt )
    {
        Reposition();
        aEvt.Skip();
    }

    SCH_EDIT_FRAME*  m_frame = nullptr;
    wxWindow*        m_topParent = nullptr;
    Callbacks        m_callbacks;
    InlineBarPalette m_pal;
    wxComboBox*      m_netCombo = nullptr;
    wxChoice*        m_styleChoice = nullptr;
    bool             m_suppressEvents = false;
    bool             m_cancelDispatched = false;
};

} // namespace lixteen::sch_ui

#endif // LIXTEEN_SCH_INLINE_BARS_H
