/*
 * Lixteen EDA — Sequoia PCB Appearance "Nets & Netclasses" Modern Widgets
 */

#include "appearance_nets_widgets.h"

#include <dialogs/dialog_color_picker.h>
#include <lixteen_theme_bridge.h>
#include <netclass.h>
#include <widgets/ui_common.h>

#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <wx/graphics.h>
#include <wx/weakref.h>

#include <algorithm>
#include <cmath>
#include <map>

using KIGFX::COLOR4D;

namespace
{

inline bool HasEffectiveColor( const COLOR4D& aCol )
{
    return aCol != COLOR4D::UNSPECIFIED && aCol.a > 0.01;
}

void DrawStyleAColorDot( wxGraphicsContext& aGc, double aCx, double aCy, double aRadius,
                         const COLOR4D& aColor, bool aHovered, bool aInherited,
                         const LIXTEEN_UI_PALETTE& aPal )
{
    aGc.SetAntialiasMode( wxANTIALIAS_DEFAULT );
    const double r = aHovered ? ( aRadius + 0.75 ) : aRadius;

    if( HasEffectiveColor( aColor ) )
    {
        const wxColour fillCol = aColor.ToColour();
        if( aInherited )
        {
            // Inherited from netclass: soft translucent fill + vivid color ring
            wxColour softFill( fillCol.Red(), fillCol.Green(), fillCol.Blue(), 195 );
            aGc.SetBrush( wxBrush( softFill ) );
            aGc.SetPen( wxPen( fillCol, 1.35 ) );
        }
        else
        {
            // Explicit net/netclass highlight color: crisp solid dot with contrast hairline
            aGc.SetBrush( wxBrush( fillCol ) );
            const wxColour edge = aPal.dark ? wxColour( 255, 255, 255, 65 )
                                            : wxColour( 0, 0, 0, 48 );
            aGc.SetPen( wxPen( aHovered ? aPal.accentBlue : edge, aHovered ? 1.5 : 1.0 ) );
        }
        aGc.DrawEllipse( aCx - r, aCy - r, r * 2.0, r * 2.0 );
    }
    else
    {
        // Unset color: clean minimal hollow ring (NO checkerboard!)
        const wxColour ringCol = aHovered
                                         ? aPal.accentBlue
                                         : ( aPal.dark ? wxColour( 118, 128, 148, 180 )
                                                       : wxColour( 175, 184, 198, 210 ) );
        aGc.SetBrush( *wxTRANSPARENT_BRUSH );
        aGc.SetPen( wxPen( ringCol, aHovered ? 1.65 : 1.35 ) );
        aGc.DrawEllipse( aCx - r, aCy - r, r * 2.0, r * 2.0 );
    }
}

void DrawHighlightedText( wxDC& aDc, const wxString& aText, const wxString& aQueryClean,
                          int aX, int aY, int aMaxW, const wxFont& aNormFont,
                          const wxFont& aBoldFont, const wxColour& aBaseFg,
                          const wxColour& aMatchFg )
{
    if( aMaxW <= 4 || aText.IsEmpty() )
        return;

    aDc.SetClippingRegion( aX, aY - 2, aMaxW, aDc.GetCharHeight() + 6 );

    int matchPos = wxNOT_FOUND;
    int matchLen = 0;

    if( !aQueryClean.IsEmpty() )
    {
        const wxString lowerText = aText.Lower();
        const wxString lowerQ    = aQueryClean.Lower();
        matchPos                 = lowerText.Find( lowerQ );
        if( matchPos != wxNOT_FOUND )
            matchLen = static_cast<int>( aQueryClean.length() );
    }

    if( matchPos == wxNOT_FOUND || matchLen <= 0 )
    {
        aDc.SetFont( aNormFont );
        aDc.SetTextForeground( aBaseFg );
        aDc.DrawText( aText, aX, aY );
    }
    else
    {
        const wxString pre  = aText.Left( matchPos );
        const wxString mid  = aText.Mid( matchPos, matchLen );
        const wxString post = aText.Mid( matchPos + matchLen );

        int curX = aX;
        if( !pre.IsEmpty() )
        {
            aDc.SetFont( aNormFont );
            aDc.SetTextForeground( aBaseFg );
            aDc.DrawText( pre, curX, aY );
            curX += aDc.GetTextExtent( pre ).x;
        }
        if( !mid.IsEmpty() )
        {
            aDc.SetFont( aBoldFont );
            aDc.SetTextForeground( aMatchFg );
            aDc.DrawText( mid, curX, aY );
            curX += aDc.GetTextExtent( mid ).x;
        }
        if( !post.IsEmpty() )
        {
            aDc.SetFont( aNormFont );
            aDc.SetTextForeground( aBaseFg );
            aDc.DrawText( post, curX, aY );
        }
    }

    aDc.DestroyClippingRegion();
}

wxString StripWildcardsForHighlight( const wxString& aQuery )
{
    wxString s = aQuery;
    s.Trim( true ).Trim( false );
    s.Replace( wxS( "*" ), wxEmptyString );
    s.Replace( wxS( "?" ), wxEmptyString );
    return s;
}

bool FuzzySubsequenceMatch( const wxString& aLowerQuery, const wxString& aLowerTarget )
{
    if( aLowerQuery.IsEmpty() )
        return true;

    size_t qi = 0;
    for( size_t ti = 0; ti < aLowerTarget.length() && qi < aLowerQuery.length(); ++ti )
    {
        if( aLowerTarget[ti] == aLowerQuery[qi] )
            ++qi;
    }
    return qi == aLowerQuery.length();
}

wxPoint ClampPopupToDisplay( const wxPoint& aDesired, const wxSize& aPopupSize )
{
    int dispIdx = wxDisplay::GetFromPoint( aDesired );
    if( dispIdx == wxNOT_FOUND )
        dispIdx = 0;

    wxRect area = wxDisplay( dispIdx ).GetClientArea();
    int    x    = aDesired.x;
    int    y    = aDesired.y;

    if( x + aPopupSize.x > area.GetRight() - 6 )
        x = std::max( area.GetLeft() + 6, area.GetRight() - aPopupSize.x - 6 );
    if( x < area.GetLeft() + 6 )
        x = area.GetLeft() + 6;

    if( y + aPopupSize.y > area.GetBottom() - 6 )
        y = std::max( area.GetTop() + 6, area.GetBottom() - aPopupSize.y - 6 );
    if( y < area.GetTop() + 6 )
        y = area.GetTop() + 6;

    return wxPoint( x, y );
}


class LixteenNetColorPopup final : public wxPopupTransientWindow
{
public:
    LixteenNetColorPopup( wxWindow*                                    aParent,
                          const wxString&                              aTitle,
                          const COLOR4D&                               aCurrentColor,
                          const COLOR4D&                               aCanvasBg,
                          std::function<void( const COLOR4D& )>        aOnPick ) :
            wxPopupTransientWindow( aParent, wxBORDER_NONE ),
            m_ownerRef( aParent ),
            m_title( aTitle ),
            m_current( aCurrentColor ),
            m_canvasBg( aCanvasBg ),
            m_onPick( std::move( aOnPick ) )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetSize( FromDIP( wxSize( 220, 174 ) ) );

        Bind( wxEVT_PAINT, &LixteenNetColorPopup::onPaint, this );
        Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
        Bind( wxEVT_MOTION, &LixteenNetColorPopup::onMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& )
        {
            if( m_hoverPreset != -1 || m_hoverClear || m_hoverMore )
            {
                m_hoverPreset = -1;
                m_hoverClear  = false;
                m_hoverMore   = false;
                Refresh( false );
            }
        } );
        Bind( wxEVT_LEFT_DOWN, &LixteenNetColorPopup::onLeftDown, this );
        Bind( wxEVT_KEY_DOWN, [this]( wxKeyEvent& aEvt )
        {
            if( aEvt.GetKeyCode() == WXK_ESCAPE )
            {
                closeAndDestroy();
                return;
            }
            aEvt.Skip();
        } );
    }

    void OnDismiss() override
    {
        wxPopupTransientWindow::OnDismiss();
        closeAndDestroy();
    }

private:
    void closeAndDestroy()
    {
        if( m_closing )
            return;
        m_closing = true;
        if( IsShown() )
            Dismiss();
        Hide();
        CallAfter( [this]() { Destroy(); } );
    }
    wxRect presetRect( int aIdx ) const
    {
        const int cols   = 6;
        const int col    = aIdx % cols;
        const int row    = aIdx / cols;
        const int startX = FromDIP( 12 );
        const int startY = FromDIP( 32 );
        const int stepX  = FromDIP( 33 );
        const int stepY  = FromDIP( 31 );
        const int side   = FromDIP( 24 );
        return wxRect( startX + col * stepX, startY + row * stepY, side, side );
    }

    wxRect clearBtnRect() const
    {
        const wxSize sz = GetClientSize();
        const int    y  = FromDIP( 132 );
        const int    h  = FromDIP( 28 );
        const int    m  = FromDIP( 10 );
        const int    g  = FromDIP( 6 );
        const int    w  = ( sz.x - m * 2 - g ) / 2;
        return wxRect( m, y, w, h );
    }

    wxRect moreBtnRect() const
    {
        const wxRect c = clearBtnRect();
        return wxRect( c.GetRight() + FromDIP( 6 ) + 1, c.y, c.width, c.height );
    }

    void onMotion( wxMouseEvent& aEvt )
    {
        const wxPoint pt = aEvt.GetPosition();
        int           hp = -1;
        const auto&   ps = LixteenGetNetPresetColors();
        for( int i = 0; i < static_cast<int>( ps.size() ); ++i )
        {
            if( presetRect( i ).Contains( pt ) )
            {
                hp = i;
                break;
            }
        }
        const bool hc = clearBtnRect().Contains( pt );
        const bool hm = moreBtnRect().Contains( pt );

        if( hp != m_hoverPreset || hc != m_hoverClear || hm != m_hoverMore )
        {
            m_hoverPreset = hp;
            m_hoverClear  = hc;
            m_hoverMore   = hm;
            SetCursor( wxCursor( ( hp >= 0 || hc || hm ) ? wxCURSOR_HAND : wxCURSOR_ARROW ) );
            Refresh( false );
        }
    }

    void onLeftDown( wxMouseEvent& aEvt )
    {
        const wxPoint pt = aEvt.GetPosition();
        const auto&   ps = LixteenGetNetPresetColors();

        for( int i = 0; i < static_cast<int>( ps.size() ); ++i )
        {
            if( presetRect( i ).Contains( pt ) )
            {
                auto    cb  = std::move( m_onPick );
                COLOR4D col = COLOR4D( ps[static_cast<size_t>( i )] );
                closeAndDestroy();
                if( cb )
                    cb( col );
                return;
            }
        }

        if( clearBtnRect().Contains( pt ) )
        {
            auto cb = std::move( m_onPick );
            closeAndDestroy();
            if( cb )
                cb( COLOR4D::UNSPECIFIED );
            return;
        }

        if( moreBtnRect().Contains( pt ) )
        {
            auto                cb        = std::move( m_onPick );
            COLOR4D             curCol    = m_current;
            wxWeakRef<wxWindow> weakOwner = m_ownerRef;
            wxWindow*           owner     = weakOwner.get();
            closeAndDestroy();
            if( owner && cb )
            {
                owner->CallAfter( [weakOwner, curCol, cb = std::move( cb )]()
                {
                    wxWindow* liveOwner = weakOwner.get();
                    if( !liveOwner || liveOwner->IsBeingDeleted() )
                        return;
                    wxWindow*           top = wxGetTopLevelParent( liveOwner );
                    DIALOG_COLOR_PICKER dlg( top ? top : liveOwner, curCol, true, nullptr,
                                             COLOR4D::UNSPECIFIED );
                    LixteenApplyRecursiveDialogTheme( &dlg, true );
                    if( dlg.ShowModal() == wxID_OK && weakOwner.get() && !weakOwner->IsBeingDeleted() )
                        cb( dlg.GetColor() );
                } );
            }
            return;
        }
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const wxSize              sz  = GetClientSize();
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

        dc.SetBrush( wxBrush( pal.cardBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( dc ) } )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( wxBrush( pal.cardBg ) );
            gc->SetPen( wxPen( pal.hairline, 1.0 ) );
            gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP( 8 ) );

            const auto& ps = LixteenGetNetPresetColors();
            for( int i = 0; i < static_cast<int>( ps.size() ); ++i )
            {
                const wxRect rc = presetRect( i );
                const double cx = rc.x + rc.width * 0.5;
                const double cy = rc.y + rc.height * 0.5;
                const double r  = FromDIP( 10 ) + ( i == m_hoverPreset ? 1.0 : 0.0 );

                const wxColour c = ps[static_cast<size_t>( i )];
                const bool     isCur =
                        HasEffectiveColor( m_current )
                        && std::abs( static_cast<int>( m_current.ToColour().Red() ) - c.Red() ) <= 4
                        && std::abs( static_cast<int>( m_current.ToColour().Green() ) - c.Green() ) <= 4
                        && std::abs( static_cast<int>( m_current.ToColour().Blue() ) - c.Blue() ) <= 4;

                if( isCur || i == m_hoverPreset )
                {
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->SetPen( wxPen( pal.accentBlue, 1.8 ) );
                    gc->DrawEllipse( cx - r - 2.2, cy - r - 2.2, ( r + 2.2 ) * 2.0, ( r + 2.2 ) * 2.0 );
                }

                gc->SetBrush( wxBrush( c ) );
                gc->SetPen( wxPen( pal.dark ? wxColour( 255, 255, 255, 55 )
                                            : wxColour( 0, 0, 0, 38 ),
                                   1.0 ) );
                gc->DrawEllipse( cx - r, cy - r, r * 2.0, r * 2.0 );
            }

            auto drawBtnBg = [&]( const wxRect& aRc, bool aHover, bool aDanger )
            {
                gc->SetBrush( wxBrush( aHover ? ( aDanger ? pal.accentRedSoftBg : pal.btnHoverBg )
                                              : pal.btnCapsuleBg ) );
                gc->SetPen( wxPen( aHover ? ( aDanger ? pal.accentRed : pal.accentBlue )
                                          : pal.btnCapsuleBorder,
                                   1.0 ) );
                gc->DrawRoundedRectangle( aRc.x + 0.5, aRc.y + 0.5, aRc.width - 1.0,
                                          aRc.height - 1.0, FromDIP( 6 ) );
            };

            drawBtnBg( clearBtnRect(), m_hoverClear, true );
            drawBtnBg( moreBtnRect(), m_hoverMore, false );
        }

        // Title
        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
        dc.SetFont( LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) ) );
        dc.SetTextForeground( pal.textPrimary );
        dc.DrawText( m_title, FromDIP( 12 ), FromDIP( 9 ) );

        // Button labels
        dc.SetFont( LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD ) ) );
        auto drawCentered = [&]( const wxRect& aRc, const wxString& aTxt, const wxColour& aFg )
        {
            dc.SetTextForeground( aFg );
            const wxSize ext = dc.GetTextExtent( aTxt );
            dc.DrawText( aTxt, aRc.x + ( aRc.width - ext.x ) / 2, aRc.y + ( aRc.height - ext.y ) / 2 );
        };
        drawCentered( clearBtnRect(), wxString::FromUTF8( "清除颜色" ),
                      m_hoverClear ? pal.accentRed : pal.textSecondary );
        drawCentered( moreBtnRect(), wxString::FromUTF8( "更多颜色..." ),
                      m_hoverMore ? pal.accentBlue : pal.textPrimary );
    }

    wxWeakRef<wxWindow>                   m_ownerRef;
    wxString                              m_title;
    COLOR4D                               m_current;
    COLOR4D                               m_canvasBg;
    std::function<void( const COLOR4D& )> m_onPick;
    int                                   m_hoverPreset = -1;
    bool                                  m_hoverClear  = false;
    bool                                  m_hoverMore   = false;
    bool                                  m_closing     = false;
};

} // namespace


// ============================================================================
// Free helpers
// ============================================================================

bool LixteenNetWildcardMatch( const wxString& aPattern, const wxString& aText )
{
    const wxString pat = aPattern.Lower();
    const wxString txt = aText.Lower();

    size_t p        = 0;
    size_t t        = 0;
    size_t starIdx  = wxString::npos;
    size_t matchIdx = 0;

    while( t < txt.length() )
    {
        if( p < pat.length() && ( pat[p] == wxT( '?' ) || pat[p] == txt[t] ) )
        {
            ++p;
            ++t;
        }
        else if( p < pat.length() && pat[p] == wxT( '*' ) )
        {
            starIdx  = p++;
            matchIdx = t;
        }
        else if( starIdx != wxString::npos )
        {
            p = starIdx + 1;
            t = ++matchIdx;
        }
        else
        {
            return false;
        }
    }

    while( p < pat.length() && pat[p] == wxT( '*' ) )
        ++p;

    return p == pat.length();
}


wxString LixteenSuggestPrefixForNet( const wxString& aNetName )
{
    wxString s = aNetName;
    s.Trim( true ).Trim( false );
    if( s.IsEmpty() )
        return wxS( "*" );

    // Strip leading slash for hierarchical net names when computing stem
    const bool leadingSlash = s.StartsWith( wxS( "/" ) );
    wxString   core         = leadingSlash ? s.Mid( 1 ) : s;

    const int firstUs = core.Find( wxT( '_' ) );
    if( firstUs != wxNOT_FOUND && firstUs >= 2 )
    {
        const int secondUs = core.Mid( firstUs + 1 ).Find( wxT( '_' ) );
        if( secondUs != wxNOT_FOUND && secondUs >= 1 )
            return ( leadingSlash ? wxS( "/" ) : wxEmptyString ) + core.Left( firstUs + 1 + secondUs + 1 ) + wxS( "*" );
        return ( leadingSlash ? wxS( "/" ) : wxEmptyString ) + core.Left( firstUs + 1 ) + wxS( "*" );
    }

    // Fallback for alphanumeric auto-nets like 13N3702 -> 13N37*
    if( core.length() >= 6 )
        return ( leadingSlash ? wxS( "/" ) : wxEmptyString ) + core.Left( 5 ) + wxS( "*" );

    if( core.length() >= 3 )
        return ( leadingSlash ? wxS( "/" ) : wxEmptyString ) + core.Left( 3 ) + wxS( "*" );

    return s + wxS( "*" );
}


void LixteenSuggestNetclassFromNames( const std::vector<wxString>& aNames,
                                      wxString&                    aOutClassName,
                                      wxString&                    aOutWildcard )
{
    aOutClassName.clear();
    aOutWildcard.clear();

    if( aNames.empty() )
    {
        aOutClassName = wxEmptyString;
        aOutWildcard  = wxS( "*" );
        return;
    }

    if( aNames.size() == 1 )
    {
        wxString base = aNames[0];
        if( base.StartsWith( wxS( "/" ) ) )
            base = base.Mid( 1 );

        // Strip trailing _P/_N/digits for clean group name
        while( base.length() > 3
               && ( wxIsdigit( base.Last() ) || base.Last() == wxT( '_' ) || base.Last() == wxT( '-' ) ) )
        {
            base.RemoveLast();
        }
        base.Replace( wxS( "/" ), wxS( "_" ) );
        aOutClassName = base.IsEmpty() ? wxString::FromUTF8( "Custom_Class" ) : ( base + wxS( "_Class" ) );
        aOutWildcard  = LixteenSuggestPrefixForNet( aNames[0] );
        return;
    }

    wxString pref = aNames[0];
    for( size_t i = 1; i < aNames.size(); ++i )
    {
        size_t len = 0;
        const size_t maxLen = std::min( pref.length(), aNames[i].length() );
        while( len < maxLen && pref[len] == aNames[i][len] )
            ++len;
        pref = pref.Left( len );
        if( pref.IsEmpty() )
            break;
    }

    wxString clean = pref;
    while( !clean.IsEmpty()
           && ( clean.StartsWith( wxS( "/" ) ) || clean.StartsWith( wxS( "_" ) ) || clean.StartsWith( wxS( "-" ) ) ) )
    {
        clean = clean.Mid( 1 );
    }
    while( !clean.IsEmpty()
           && ( clean.Last() == wxT( '_' ) || clean.Last() == wxT( '-' ) || clean.Last() == wxT( '/' )
                || clean.Last() == wxT( '.' ) ) )
    {
        clean.RemoveLast();
    }
    clean.Replace( wxS( "/" ), wxS( "_" ) );

    if( clean.length() >= 2 )
    {
        aOutClassName = clean;
        aOutWildcard  = pref + wxS( "*" );
    }
    else
    {
        aOutClassName = wxString::FromUTF8( "Custom_NetClass" );
        aOutWildcard  = LixteenSuggestPrefixForNet( aNames[0] );
    }
}


const std::vector<wxColour>& LixteenGetNetPresetColors()
{
    static const std::vector<wxColour> s_presets = {
        wxColour( 239, 68, 68 ),   // Red
        wxColour( 249, 115, 22 ),  // Orange
        wxColour( 245, 158, 11 ),  // Amber
        wxColour( 234, 179, 8 ),   // Yellow
        wxColour( 132, 204, 22 ),  // Lime
        wxColour( 34, 197, 94 ),   // Green
        wxColour( 16, 185, 129 ),  // Emerald
        wxColour( 6, 182, 212 ),   // Cyan
        wxColour( 14, 165, 233 ),  // Sky
        wxColour( 59, 130, 246 ),  // Blue
        wxColour( 99, 102, 241 ),  // Indigo
        wxColour( 168, 85, 247 ),  // Purple
        wxColour( 236, 72, 153 ),  // Pink
        wxColour( 244, 63, 94 ),   // Rose
        wxColour( 251, 113, 133 ), // Coral
        wxColour( 56, 189, 248 ),  // Light Sky
        wxColour( 74, 222, 128 ),  // Mint
        wxColour( 250, 204, 21 )   // Bright Gold
    };
    return s_presets;
}


void LixteenShowNetColorPopup( wxWindow*                                    aParent,
                               const wxPoint&                               aScreenPos,
                               const wxString&                              aTitle,
                               const COLOR4D&                               aCurrentColor,
                               const COLOR4D&                               aCanvasBg,
                               std::function<void( const COLOR4D& )>        aOnPick )
{
    if( !aParent )
        return;

    auto* pop = new LixteenNetColorPopup( aParent, aTitle, aCurrentColor, aCanvasBg, std::move( aOnPick ) );
    const wxPoint pos = ClampPopupToDisplay( aScreenPos, pop->GetSize() );
    pop->SetPosition( pos );
    pop->Popup();
}


// ============================================================================
// LixteenNetColorDotSwatch
// ============================================================================

LixteenNetColorDotSwatch::LixteenNetColorDotSwatch(
        wxWindow*                                    aParent,
        const COLOR4D&                               aColor,
        const COLOR4D&                               aCanvasBg,
        const wxString&                              aPopupTitle,
        std::function<void( const COLOR4D& )>        aOnChanged ) :
        wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
        m_color( aColor ),
        m_canvasBg( aCanvasBg ),
        m_popupTitle( aPopupTitle ),
        m_onChanged( std::move( aOnChanged ) )
{
    SetName( wxS( "LixteenSkipTheme" ) );
    SetBackgroundStyle( wxBG_STYLE_PAINT );
    const int side = FromDIP( 18 );
    SetMinSize( wxSize( side, side ) );
    SetMaxSize( wxSize( side, side ) );
    SetCursor( wxCursor( wxCURSOR_HAND ) );
    m_surfaceBg = aParent ? aParent->GetBackgroundColour() : LixteenGetActiveUiPalette().surfaceBg;

    Bind( wxEVT_PAINT, &LixteenNetColorDotSwatch::onPaint, this );
    Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    Bind( wxEVT_ENTER_WINDOW, [this]( wxMouseEvent& aEvt )
    {
        m_hovered = true;
        Refresh( false );
        aEvt.Skip();
    } );
    Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& aEvt )
    {
        m_hovered = false;
        Refresh( false );
        aEvt.Skip();
    } );
    Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& )
    {
        OpenColorPickerPopup();
    } );
}


void LixteenNetColorDotSwatch::SetSwatchColor( const COLOR4D& aColor, bool aNotify )
{
    m_color = aColor;
    Refresh( false );
    if( aNotify && m_onChanged )
        m_onChanged( m_color );
}


void LixteenNetColorDotSwatch::SetSurfaceBg( const wxColour& aBg )
{
    m_surfaceBg = aBg;
    SetBackgroundColour( aBg );
    Refresh( false );
}


void LixteenNetColorDotSwatch::OpenColorPickerPopup()
{
    const wxPoint                        scr = ClientToScreen( wxPoint( GetSize().x + FromDIP( 4 ), 0 ) );
    wxWeakRef<LixteenNetColorDotSwatch>  selfRef( this );
    LixteenShowNetColorPopup( this, scr, m_popupTitle, m_color, m_canvasBg,
                              [selfRef]( const COLOR4D& aPicked )
                              {
                                  if( selfRef )
                                      selfRef->SetSwatchColor( aPicked, true );
                              } );
}


void LixteenNetColorDotSwatch::onPaint( wxPaintEvent& )
{
    wxAutoBufferedPaintDC     dc( this );
    const wxSize              sz  = GetClientSize();
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    const wxColour bg = m_surfaceBg.IsOk() ? m_surfaceBg : pal.surfaceBg;
    dc.SetBrush( wxBrush( bg ) );
    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.DrawRectangle( 0, 0, sz.x, sz.y );

    if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( dc ) } )
    {
        const double cx = sz.x * 0.5;
        const double cy = sz.y * 0.5;
        const double r  = FromDIP( 50 ) / 10.0; // 5.0 DIP radius = 10 DIP diameter
        DrawStyleAColorDot( *gc, cx, cy, r, m_color, m_hovered, false, pal );
    }
}


// ============================================================================
// LixteenMiniSegmentedControl
// ============================================================================

LixteenMiniSegmentedControl::LixteenMiniSegmentedControl(
        wxWindow*                  aParent,
        std::vector<wxString>      aLabels,
        std::function<void( int )> aOnSelect ) :
        wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                 wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE ),
        m_labels( std::move( aLabels ) ),
        m_onSelect( std::move( aOnSelect ) )
{
    SetName( wxS( "LixteenSkipTheme" ) );
    SetBackgroundStyle( wxBG_STYLE_PAINT );
    const int h = FromDIP( 24 );
    SetMinSize( wxSize( FromDIP( 110 ), h ) );
    SetMaxSize( wxSize( -1, h ) );
    SetCursor( wxCursor( wxCURSOR_HAND ) );
    m_surfaceBg = aParent ? aParent->GetBackgroundColour() : LixteenGetActiveUiPalette().surfaceBg;

    Bind( wxEVT_PAINT, &LixteenMiniSegmentedControl::onPaint, this );
    Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    Bind( wxEVT_MOTION, [this]( wxMouseEvent& aEvt )
    {
        const int h = hitSegment( aEvt.GetPosition() );
        if( h != m_hoverIndex )
        {
            m_hoverIndex = h;
            Refresh( false );
        }
    } );
    Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& )
    {
        if( m_hoverIndex != -1 )
        {
            m_hoverIndex = -1;
            Refresh( false );
        }
    } );
    Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& aEvt )
    {
        const int idx = hitSegment( aEvt.GetPosition() );
        if( idx >= 0 && idx != m_selected )
        {
            m_selected = idx;
            Refresh( false );
            if( m_onSelect )
                m_onSelect( idx );
        }
    } );
}


void LixteenMiniSegmentedControl::SetLabels( std::vector<wxString> aLabels )
{
    m_labels = std::move( aLabels );
    if( m_selected >= static_cast<int>( m_labels.size() ) )
        m_selected = std::max( 0, static_cast<int>( m_labels.size() ) - 1 );
    Refresh( false );
}


void LixteenMiniSegmentedControl::SetSelectedIndex( int aIdx, bool aNotify )
{
    if( aIdx < 0 || aIdx >= static_cast<int>( m_labels.size() ) )
        return;

    if( m_selected != aIdx )
    {
        m_selected = aIdx;
        Refresh( false );
        if( aNotify && m_onSelect )
            m_onSelect( m_selected );
    }
}


void LixteenMiniSegmentedControl::SetSurfaceBg( const wxColour& aBg )
{
    m_surfaceBg = aBg;
    SetBackgroundColour( aBg );
    Refresh( false );
}


int LixteenMiniSegmentedControl::hitSegment( const wxPoint& aPt ) const
{
    const wxSize sz = GetClientSize();
    if( m_labels.empty() || sz.x <= 4 || aPt.x < 0 || aPt.x >= sz.x )
        return -1;
    const int n = static_cast<int>( m_labels.size() );
    return std::clamp( ( aPt.x * n ) / std::max( 1, sz.x ), 0, n - 1 );
}


void LixteenMiniSegmentedControl::onPaint( wxPaintEvent& )
{
    wxAutoBufferedPaintDC     dc( this );
    const wxSize              sz  = GetClientSize();
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    const wxColour bg = m_surfaceBg.IsOk() ? m_surfaceBg : pal.surfaceBg;
    dc.SetBrush( wxBrush( bg ) );
    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.DrawRectangle( 0, 0, sz.x, sz.y );

    if( m_labels.empty() || sz.x <= 12 || sz.y <= 10 )
        return;

    const int    n    = static_cast<int>( m_labels.size() );
    const double segW = static_cast<double>( sz.x ) / static_cast<double>( n );
    const double rad  = FromDIP( 6 );
    const double pad  = FromDIP( 2 );

    if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( dc ) } )
    {
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( wxBrush( pal.pillSlotBg ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( 0.0, 0.0, sz.x, sz.y, rad );

        if( m_hoverIndex >= 0 && m_hoverIndex < n && m_hoverIndex != m_selected )
        {
            const double hx = segW * m_hoverIndex + pad;
            gc->SetBrush( wxBrush( pal.btnHoverBg ) );
            gc->DrawRoundedRectangle( hx, pad, std::max( 4.0, segW - pad * 2.0 ),
                                      sz.y - pad * 2.0, std::max( 3.0, rad - 1.5 ) );
        }

        const double ax = segW * m_selected + pad;
        const double aw = std::max( 4.0, segW - pad * 2.0 );
        const double ah = sz.y - pad * 2.0;
        const double ar = std::max( 3.0, rad - 1.5 );
        gc->SetBrush( wxBrush( pal.pillActiveBg ) );
        gc->SetPen( wxPen( pal.dark ? wxColour( 255, 255, 255, 26 ) : wxColour( 0, 0, 0, 18 ), 1.0 ) );
        gc->DrawRoundedRectangle( ax, pad, aw, ah, ar );
    }

    const wxFont normF = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
    const wxFont boldF = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) );
    dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );

    for( int i = 0; i < n; ++i )
    {
        const bool active = ( i == m_selected );
        const bool hover  = ( i == m_hoverIndex );
        dc.SetFont( active ? boldF : normF );
        dc.SetTextForeground( active ? pal.accentBlue : ( hover ? pal.textPrimary : pal.textSecondary ) );
        const int segX  = static_cast<int>( std::lround( segW * i ) );
        const int segIw = static_cast<int>( std::lround( segW ) );
        const wxSize ext = dc.GetTextExtent( m_labels[static_cast<size_t>( i )] );
        dc.SetClippingRegion( segX + 2, 0, std::max( 2, segIw - 4 ), sz.y );
        dc.DrawText( m_labels[static_cast<size_t>( i )],
                     segX + std::max( 2, ( segIw - ext.x ) / 2 ),
                     ( sz.y - ext.y ) / 2 );
        dc.DestroyClippingRegion();
    }
}


// ============================================================================
// LixteenMiniActionButton
// ============================================================================

LixteenMiniActionButton::LixteenMiniActionButton(
        wxWindow*             aParent,
        const wxString&       aLabel,
        bool                  aPrimary,
        std::function<void()> aOnClick ) :
        wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
        m_label( aLabel ),
        m_primary( aPrimary ),
        m_onClick( std::move( aOnClick ) )
{
    SetName( wxS( "LixteenSkipTheme" ) );
    SetBackgroundStyle( wxBG_STYLE_PAINT );
    SetCursor( wxCursor( wxCURSOR_HAND ) );
    m_surfaceBg = aParent ? aParent->GetBackgroundColour() : LixteenGetActiveUiPalette().surfaceBg;
    updateMinWidth();

    Bind( wxEVT_PAINT, &LixteenMiniActionButton::onPaint, this );
    Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    Bind( wxEVT_ENTER_WINDOW, [this]( wxMouseEvent& aEvt )
    {
        m_hover = true;
        Refresh( false );
        aEvt.Skip();
    } );
    Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& aEvt )
    {
        m_hover = false;
        if( !HasCapture() )
            m_pressed = false;
        Refresh( false );
        aEvt.Skip();
    } );
    Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& )
    {
        m_pressed = true;
        if( !HasCapture() )
            CaptureMouse();
        Refresh( false );
    } );
    Bind( wxEVT_LEFT_UP, [this]( wxMouseEvent& aEvt )
    {
        const bool wasPressed = m_pressed;
        m_pressed             = false;
        if( HasCapture() )
            ReleaseMouse();
        Refresh( false );
        if( wasPressed && wxRect( wxPoint( 0, 0 ), GetClientSize() ).Contains( aEvt.GetPosition() )
            && m_onClick )
        {
            m_onClick();
        }
    } );
    Bind( wxEVT_MOUSE_CAPTURE_LOST, [this]( wxMouseCaptureLostEvent& )
    {
        m_pressed = false;
        m_hover   = false;
        Refresh( false );
    } );
}


void LixteenMiniActionButton::SetLabelText( const wxString& aLabel )
{
    if( m_label == aLabel )
        return;
    m_label = aLabel;
    updateMinWidth();
    Refresh( false );
}


void LixteenMiniActionButton::SetSurfaceBg( const wxColour& aBg )
{
    m_surfaceBg = aBg;
    SetBackgroundColour( aBg );
    Refresh( false );
}


void LixteenMiniActionButton::SetToggled( bool aToggled )
{
    if( m_toggled == aToggled )
        return;
    m_toggled = aToggled;
    Refresh( false );
}


void LixteenMiniActionButton::updateMinWidth()
{
    wxClientDC dc( this );
    dc.SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO,
                                     m_primary ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_SEMIBOLD ) );
    const wxSize ext = dc.GetTextExtent( m_label );
    const int    w   = std::max( FromDIP( 22 ), ext.x + FromDIP( 12 ) );
    const int    h   = FromDIP( 22 );
    SetMinSize( wxSize( w, h ) );
    SetMaxSize( wxSize( w + FromDIP( 24 ), h ) );
}


void LixteenMiniActionButton::onPaint( wxPaintEvent& )
{
    wxAutoBufferedPaintDC     dc( this );
    const wxSize              sz  = GetClientSize();
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    const wxColour bg = m_surfaceBg.IsOk() ? m_surfaceBg : pal.surfaceBg;
    dc.SetBrush( wxBrush( bg ) );
    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.DrawRectangle( 0, 0, sz.x, sz.y );

    wxColour fill, border, fg;
    if( m_primary )
    {
        fill   = m_pressed ? pal.accentBlue.ChangeLightness( 88 )
                           : ( m_hover ? pal.accentBlue.ChangeLightness( 108 ) : pal.accentBlue );
        border = fill;
        fg     = wxColour( 255, 255, 255 );
    }
    else if( m_toggled )
    {
        fill   = pal.accentBlueSoftBg;
        border = pal.accentBlue;
        fg     = pal.accentBlueSoftFg;
    }
    else
    {
        fill   = m_pressed ? pal.btnPressBg : ( m_hover ? pal.btnHoverBg : pal.btnCapsuleBg );
        border = m_hover ? pal.accentBlue : pal.btnCapsuleBorder;
        fg     = m_hover ? pal.accentBlue : pal.textPrimary;
    }

    if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( dc ) } )
    {
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( wxBrush( fill ) );
        gc->SetPen( wxPen( border, 1.0 ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP( 5 ) );
    }

    dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
    dc.SetFont( LixteenScaleFontForMemoryDC(
            this, dc,
            LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO,
                                 m_primary ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_SEMIBOLD ) ) );
    dc.SetTextForeground( fg );
    const wxSize ext = dc.GetTextExtent( m_label );
    dc.DrawText( m_label, std::max( FromDIP( 3 ), ( sz.x - ext.x ) / 2 ), ( sz.y - ext.y ) / 2 );
}


// ============================================================================
// LixteenNetAutocompletePopup
// ============================================================================

LixteenNetAutocompletePopup::LixteenNetAutocompletePopup(
        wxWindow*                                         aParent,
        std::function<void( const LixteenNetSuggestion& )> aOnChoose ) :
        wxPopupWindow( aParent, wxBORDER_NONE ),
        m_onChoose( std::move( aOnChoose ) )
{
    SetName( wxS( "LixteenSkipTheme" ) );
    SetBackgroundStyle( wxBG_STYLE_PAINT );

    Bind( wxEVT_PAINT, &LixteenNetAutocompletePopup::onPaint, this );
    Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    Bind( wxEVT_MOTION, &LixteenNetAutocompletePopup::onMouseMove, this );
    Bind( wxEVT_LEFT_DOWN, &LixteenNetAutocompletePopup::onLeftDown, this );
}


void LixteenNetAutocompletePopup::rebuildLayoutRows()
{
    m_rows.clear();
    const int hdrH  = FromDIP( 20 );
    const int itemH = FromDIP( 25 );
    int       y     = FromDIP( 5 );

    bool addedPrefixHdr = false;
    bool addedNetHdr    = false;

    for( int i = 0; i < static_cast<int>( m_items.size() ); ++i )
    {
        const auto& it = m_items[static_cast<size_t>( i )];
        if( it.isPrefixGroup && !addedPrefixHdr )
        {
            VisualRow h;
            h.isHeader   = true;
            h.headerText = wxString::FromUTF8( "快捷前缀组补全（Tab / 点击）" );
            h.yTop       = y;
            h.height     = hdrH;
            m_rows.push_back( h );
            y += hdrH;
            addedPrefixHdr = true;
        }
        else if( !it.isPrefixGroup && !addedNetHdr )
        {
            VisualRow h;
            h.isHeader   = true;
            h.headerText = wxString::FromUTF8( "匹配网络" );
            h.yTop       = y;
            h.height     = hdrH;
            m_rows.push_back( h );
            y += hdrH;
            addedNetHdr = true;
        }

        VisualRow r;
        r.isHeader  = false;
        r.itemIndex = i;
        r.yTop      = y;
        r.height    = itemH;
        m_rows.push_back( r );
        y += itemH;
    }
}


void LixteenNetAutocompletePopup::UpdateSuggestions(
        const std::vector<LixteenNetSuggestion>& aItems,
        const wxString&                          aQuery,
        const wxRect&                            aAnchorScreenRect )
{
    m_items       = aItems;
    m_query       = aQuery;
    m_activeIndex = m_items.empty() ? -1 : 0;

    if( m_items.empty() )
    {
        HidePopup();
        return;
    }

    rebuildLayoutRows();
    const int totalH = m_rows.empty() ? FromDIP( 30 )
                                      : ( m_rows.back().yTop + m_rows.back().height + FromDIP( 6 ) );
    const int popW   = std::max( aAnchorScreenRect.width, FromDIP( 226 ) );
    const int popH   = std::min( totalH, FromDIP( 340 ) );

    SetSize( wxSize( popW, popH ) );
    wxPoint   desired( aAnchorScreenRect.x, aAnchorScreenRect.GetBottom() + FromDIP( 3 ) );
    const int dispIdx = wxDisplay::GetFromPoint( aAnchorScreenRect.GetTopLeft() );
    const wxRect area = ( dispIdx != wxNOT_FOUND ) ? wxDisplay( dispIdx ).GetClientArea()
                                                   : wxDisplay( 0u ).GetClientArea();
    if( desired.y + popH > area.GetBottom() - FromDIP( 6 )
        && aAnchorScreenRect.y - popH - FromDIP( 3 ) >= area.GetTop() + FromDIP( 6 ) )
    {
        desired.y = aAnchorScreenRect.y - popH - FromDIP( 3 );
    }
    SetPosition( ClampPopupToDisplay( desired, wxSize( popW, popH ) ) );

    if( !IsShown() )
        Show( true );
    Refresh( false );
}


void LixteenNetAutocompletePopup::HidePopup()
{
    if( IsShown() )
        Hide();
}


void LixteenNetAutocompletePopup::MoveHighlight( int aDelta )
{
    if( m_items.empty() )
        return;

    const int n = static_cast<int>( m_items.size() );
    if( m_activeIndex < 0 )
        m_activeIndex = ( aDelta >= 0 ) ? 0 : ( n - 1 );
    else
        m_activeIndex = ( m_activeIndex + aDelta + n ) % n;

    Refresh( false );
}


bool LixteenNetAutocompletePopup::AcceptHighlighted()
{
    if( !IsShown() || m_items.empty() )
        return false;

    const int idx = ( m_activeIndex >= 0 && m_activeIndex < static_cast<int>( m_items.size() ) )
                            ? m_activeIndex
                            : 0;
    const LixteenNetSuggestion chosen = m_items[static_cast<size_t>( idx )];
    HidePopup();
    if( m_onChoose )
        m_onChoose( chosen );
    return true;
}


int LixteenNetAutocompletePopup::hitItemIndex( const wxPoint& aPt ) const
{
    for( const VisualRow& r : m_rows )
    {
        if( !r.isHeader && aPt.y >= r.yTop && aPt.y < r.yTop + r.height )
            return r.itemIndex;
    }
    return -1;
}


void LixteenNetAutocompletePopup::onMouseMove( wxMouseEvent& aEvt )
{
    const int idx = hitItemIndex( aEvt.GetPosition() );
    if( idx != m_activeIndex && idx >= 0 )
    {
        m_activeIndex = idx;
        Refresh( false );
    }
    SetCursor( wxCursor( idx >= 0 ? wxCURSOR_HAND : wxCURSOR_ARROW ) );
}


void LixteenNetAutocompletePopup::onLeftDown( wxMouseEvent& aEvt )
{
    const int idx = hitItemIndex( aEvt.GetPosition() );
    if( idx >= 0 && idx < static_cast<int>( m_items.size() ) )
    {
        const LixteenNetSuggestion chosen = m_items[static_cast<size_t>( idx )];
        HidePopup();
        if( m_onChoose )
            m_onChoose( chosen );
    }
}


void LixteenNetAutocompletePopup::onPaint( wxPaintEvent& )
{
    wxAutoBufferedPaintDC     dc( this );
    const wxSize              sz  = GetClientSize();
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    dc.SetBrush( wxBrush( pal.cardBg ) );
    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.DrawRectangle( 0, 0, sz.x, sz.y );

    if( std::unique_ptr<wxGraphicsContext> gc{ wxGraphicsContext::Create( dc ) } )
    {
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( wxBrush( pal.cardBg ) );
        gc->SetPen( wxPen( pal.hairline, 1.0 ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP( 8 ) );

        for( const VisualRow& r : m_rows )
        {
            if( !r.isHeader && r.itemIndex == m_activeIndex )
            {
                gc->SetBrush( wxBrush( pal.accentBlueSoftBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( FromDIP( 5 ), r.yTop + 1, sz.x - FromDIP( 10 ),
                                          r.height - 2, FromDIP( 5 ) );
            }
        }
    }

    const wxFont   hdrFont   = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_BOLD ) );
    const wxFont   normFont  = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
    const wxFont   boldFont  = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) );
    const wxFont   badgeFont = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_SEMIBOLD ) );
    const wxString cleanQ    = StripWildcardsForHighlight( m_query );

    dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );

    for( const VisualRow& r : m_rows )
    {
        if( r.isHeader )
        {
            dc.SetFont( hdrFont );
            dc.SetTextForeground( pal.textSecondary );
            dc.DrawText( r.headerText, FromDIP( 10 ), r.yTop + FromDIP( 4 ) );
            continue;
        }

        const auto& item     = m_items[static_cast<size_t>( r.itemIndex )];
        const bool  isActive = ( r.itemIndex == m_activeIndex );

        // Right badge pill
        int badgeLeftX = sz.x - FromDIP( 8 );
        if( !item.badge.IsEmpty() )
        {
            dc.SetFont( badgeFont );
            const wxSize bExt = dc.GetTextExtent( item.badge );
            const int    bw   = std::min( FromDIP( 82 ), bExt.x + FromDIP( 10 ) );
            const int    bh   = FromDIP( 16 );
            const int    bx   = sz.x - FromDIP( 8 ) - bw;
            const int    by   = r.yTop + ( r.height - bh ) / 2;

            if( std::unique_ptr<wxGraphicsContext> bgGc{ wxGraphicsContext::Create( dc ) } )
            {
                bgGc->SetBrush( wxBrush( isActive ? pal.pillActiveBg : pal.pillSlotBg ) );
                bgGc->SetPen( *wxTRANSPARENT_PEN );
                bgGc->DrawRoundedRectangle( bx, by, bw, bh, FromDIP( 4 ) );
            }
            dc.SetTextForeground( isActive ? pal.accentBlue : pal.textSecondary );
            dc.SetClippingRegion( bx + 2, by, bw - 4, bh );
            dc.DrawText( item.badge, bx + std::max( 3, ( bw - bExt.x ) / 2 ), by + ( bh - bExt.y ) / 2 );
            dc.DestroyClippingRegion();
            badgeLeftX = bx - FromDIP( 6 );
        }

        const wxString displayVal = item.isPrefixGroup
                                            ? ( wxString::FromUTF8( "▸ " ) + item.value )
                                            : item.value;
        dc.SetFont( normFont );
        const int ty   = r.yTop + ( r.height - dc.GetCharHeight() ) / 2;
        const int maxW = std::max( 20, badgeLeftX - FromDIP( 10 ) );
        DrawHighlightedText( dc, displayVal, cleanQ, FromDIP( 10 ), ty, maxW, normFont, boldFont,
                             isActive ? pal.accentBlueSoftFg : pal.textPrimary, pal.accentBlue );
    }
}


// ============================================================================
// LixteenVirtualNetList
// ============================================================================

LixteenVirtualNetList::LixteenVirtualNetList( wxWindow* aParent, Callbacks aCallbacks ) :
        wxVScrolledWindow( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                           wxBORDER_NONE | wxVSCROLL | wxWANTS_CHARS ),
        m_callbacks( std::move( aCallbacks ) )
{
    SetName( wxS( "LixteenSkipTheme" ) );
    SetBackgroundStyle( wxBG_STYLE_PAINT );
    m_surfaceBg = LixteenGetActiveUiPalette().surfaceBg;
    SetBackgroundColour( m_surfaceBg );

    Bind( wxEVT_PAINT, &LixteenVirtualNetList::onPaint, this );
    Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
    Bind( wxEVT_MOTION, &LixteenVirtualNetList::onMouseMove, this );
    Bind( wxEVT_LEAVE_WINDOW, &LixteenVirtualNetList::onMouseLeave, this );
    Bind( wxEVT_LEFT_DOWN, &LixteenVirtualNetList::onLeftDown, this );
    Bind( wxEVT_LEFT_DCLICK, &LixteenVirtualNetList::onLeftDClick, this );
    Bind( wxEVT_RIGHT_DOWN, &LixteenVirtualNetList::onRightDown, this );
    Bind( wxEVT_KEY_DOWN, &LixteenVirtualNetList::onKeyDown, this );
}


wxCoord LixteenVirtualNetList::OnGetRowHeight( size_t ) const
{
    return FromDIP( LixteenScaleUiDip( 25 ) );
}


void LixteenVirtualNetList::SetItems( std::vector<LixteenNetItem> aItems )
{
    m_allItems = std::move( aItems );

    // Drop any selected net codes that no longer exist on the board
    if( !m_selectedCodes.empty() )
    {
        std::set<int> validCodes;
        for( const auto& it : m_allItems )
            validCodes.insert( it.code );

        for( auto it = m_selectedCodes.begin(); it != m_selectedCodes.end(); )
        {
            if( validCodes.count( *it ) == 0 )
                it = m_selectedCodes.erase( it );
            else
                ++it;
        }
    }

    rebuildFiltered();
}


void LixteenVirtualNetList::SetFilter( const wxString& aQuery, const wxString& aNetclassFilter,
                                       bool aOnlyColored )
{
    m_query          = aQuery;
    m_netclassFilter = aNetclassFilter;
    m_onlyColored    = aOnlyColored;
    rebuildFiltered();
}


void LixteenVirtualNetList::ClearFilter()
{
    m_query.clear();
    m_netclassFilter.clear();
    m_onlyColored = false;
    rebuildFiltered();
}


void LixteenVirtualNetList::rebuildFiltered()
{
    m_filteredIndices.clear();
    m_filteredIndices.reserve( m_allItems.size() );

    wxString q = m_query;
    q.Trim( true ).Trim( false );
    const bool     hasWildcard = ( q.Find( wxT( '*' ) ) != wxNOT_FOUND ) || ( q.Find( wxT( '?' ) ) != wxNOT_FOUND );
    const wxString qLower      = q.Lower();

    for( size_t i = 0; i < m_allItems.size(); ++i )
    {
        const LixteenNetItem& it = m_allItems[i];

        if( !m_netclassFilter.IsEmpty() )
        {
            bool classMatched = ( it.netclassName == m_netclassFilter );
            if( !classMatched && !it.constituentNetclasses.empty() )
            {
                classMatched = std::find( it.constituentNetclasses.begin(),
                                          it.constituentNetclasses.end(),
                                          m_netclassFilter )
                               != it.constituentNetclasses.end();
            }
            if( !classMatched )
                continue;
        }

        if( m_onlyColored && !HasEffectiveColor( it.ownColor ) && !HasEffectiveColor( it.inheritedColor ) )
            continue;

        if( !q.IsEmpty() )
        {
            bool matched = false;
            if( hasWildcard )
            {
                matched = LixteenNetWildcardMatch( q, it.name );
            }
            else
            {
                const wxString nameLow = it.name.Lower();
                if( nameLow.Find( qLower ) != wxNOT_FOUND
                    || it.netclassName.Lower().Find( qLower ) != wxNOT_FOUND )
                {
                    matched = true;
                }
                else if( qLower.length() >= 3 && FuzzySubsequenceMatch( qLower, nameLow ) )
                {
                    matched = true;
                }
            }
            if( !matched )
                continue;
        }

        m_filteredIndices.push_back( i );
    }

    m_hoverRow  = -1;
    m_anchorRow = -1;
    SetRowCount( m_filteredIndices.size() );
    if( GetVisibleRowsBegin() >= m_filteredIndices.size() && !m_filteredIndices.empty() )
        ScrollToRow( 0 );
    Refresh( false );
}


std::vector<LixteenNetSuggestion> LixteenVirtualNetList::ComputeAutocompleteSuggestions(
        const wxString& aQuery ) const
{
    std::vector<LixteenNetSuggestion> out;
    wxString                          q = aQuery;
    q.Trim( true ).Trim( false );
    wxString qStem = q;
    while( qStem.EndsWith( wxS( "*" ) ) )
        qStem.RemoveLast();
    const wxString qLower = qStem.Lower();

    // 1. Auto-discover high-value prefix groups from all nets
    std::map<wxString, int> prefixCounts;
    for( const LixteenNetItem& it : m_allItems )
    {
        const wxString& n = it.name;
        if( n.IsEmpty() )
            continue;

        std::set<wxString> cands;
        const bool         slash = n.StartsWith( wxS( "/" ) );
        const wxString     core  = slash ? n.Mid( 1 ) : n;
        const wxString     pre   = slash ? wxS( "/" ) : wxEmptyString;

        const int u1 = core.Find( wxT( '_' ) );
        if( u1 != wxNOT_FOUND && u1 >= 2 )
        {
            cands.insert( pre + core.Left( u1 + 1 ) + wxS( "*" ) );
            const int u2 = core.Mid( u1 + 1 ).Find( wxT( '_' ) );
            if( u2 != wxNOT_FOUND && u2 >= 1 )
                cands.insert( pre + core.Left( u1 + 1 + u2 + 1 ) + wxS( "*" ) );
        }
        else if( core.length() >= 6 )
        {
            // Group auto-named nets such as 13N3702, 13N3704 -> 13N37*
            cands.insert( pre + core.Left( 5 ) + wxS( "*" ) );
        }

        for( const wxString& c : cands )
            ++prefixCounts[c];
    }

    std::vector<std::pair<wxString, int>> rankedPrefixes;
    rankedPrefixes.reserve( prefixCounts.size() );
    for( const auto& [pat, cnt] : prefixCounts )
    {
        if( cnt < 2 )
            continue;
        if( !qLower.IsEmpty() && pat.Lower().Find( qLower ) == wxNOT_FOUND )
            continue;
        rankedPrefixes.emplace_back( pat, cnt );
    }

    std::sort( rankedPrefixes.begin(), rankedPrefixes.end(),
               [&]( const auto& a, const auto& b )
               {
                   if( !qLower.IsEmpty() )
                   {
                       const bool aStarts = a.first.Lower().StartsWith( qLower );
                       const bool bStarts = b.first.Lower().StartsWith( qLower );
                       if( aStarts != bStarts )
                           return aStarts;
                   }
                   if( a.second != b.second )
                       return a.second > b.second;
                   return a.first.CmpNoCase( b.first ) < 0;
               } );

    const size_t maxPrefixes = std::min<size_t>( 5, rankedPrefixes.size() );
    for( size_t i = 0; i < maxPrefixes; ++i )
    {
        LixteenNetSuggestion sug;
        sug.isPrefixGroup = true;
        sug.value         = rankedPrefixes[i].first;
        sug.badge         = wxString::Format( wxString::FromUTF8( "%d 网" ), rankedPrefixes[i].second );
        out.push_back( std::move( sug ) );
    }

    // 2. Direct individual net matches (when query is non-empty)
    if( !q.IsEmpty() )
    {
        const size_t maxNets = std::min<size_t>( 6, m_filteredIndices.size() );
        for( size_t i = 0; i < maxNets; ++i )
        {
            const LixteenNetItem& item = m_allItems[m_filteredIndices[i]];
            LixteenNetSuggestion  sug;
            sug.isPrefixGroup = false;
            sug.value         = item.name;
            sug.badge         = item.netclassName.IsEmpty() ? wxString( NETCLASS::Default ) : item.netclassName;
            sug.netCode       = item.code;
            out.push_back( std::move( sug ) );
        }
    }

    return out;
}


void LixteenVirtualNetList::SelectAllFiltered()
{
    m_selectedCodes.clear();
    for( size_t idx : m_filteredIndices )
        m_selectedCodes.insert( m_allItems[idx].code );

    Refresh( false );
    if( m_callbacks.onSelectionChanged )
        m_callbacks.onSelectionChanged();
}


void LixteenVirtualNetList::SelectSingleNetCode( int aNetCode, bool aScrollIntoView )
{
    m_selectedCodes.clear();
    m_selectedCodes.insert( aNetCode );

    for( size_t r = 0; r < m_filteredIndices.size(); ++r )
    {
        if( m_allItems[m_filteredIndices[r]].code == aNetCode )
        {
            m_anchorRow = static_cast<int>( r );
            if( aScrollIntoView )
                ScrollToRow( r );
            break;
        }
    }

    Refresh( false );
    if( m_callbacks.onSelectionChanged )
        m_callbacks.onSelectionChanged();
}


int LixteenVirtualNetList::SelectByWildcard( const wxString& aPattern )
{
    m_selectedCodes.clear();
    int firstRow = -1;
    for( size_t r = 0; r < m_filteredIndices.size(); ++r )
    {
        const auto& item = m_allItems[m_filteredIndices[r]];
        if( LixteenNetWildcardMatch( aPattern, item.name ) )
        {
            m_selectedCodes.insert( item.code );
            if( firstRow < 0 )
                firstRow = static_cast<int>( r );
        }
    }
    if( firstRow >= 0 )
    {
        m_anchorRow = firstRow;
        ScrollToRow( static_cast<size_t>( firstRow ) );
    }
    Refresh( false );
    if( m_callbacks.onSelectionChanged )
        m_callbacks.onSelectionChanged();

    return static_cast<int>( m_selectedCodes.size() );
}


void LixteenVirtualNetList::ClearSelection()
{
    if( m_selectedCodes.empty() )
        return;

    m_selectedCodes.clear();
    m_anchorRow = -1;
    Refresh( false );
    if( m_callbacks.onSelectionChanged )
        m_callbacks.onSelectionChanged();
}


std::vector<int> LixteenVirtualNetList::GetSelectedNetCodes() const
{
    std::vector<int> out;
    out.reserve( m_selectedCodes.size() );
    // Preserve display order for predictable naming & previews
    for( const auto& it : m_allItems )
    {
        if( m_selectedCodes.count( it.code ) > 0 )
            out.push_back( it.code );
    }
    return out;
}


std::vector<wxString> LixteenVirtualNetList::GetSelectedNetNames() const
{
    std::vector<wxString> out;
    out.reserve( m_selectedCodes.size() );
    for( const auto& it : m_allItems )
    {
        if( m_selectedCodes.count( it.code ) > 0 )
            out.push_back( it.name );
    }
    return out;
}


void LixteenVirtualNetList::UpdateNetVisibility( int aNetCode, bool aVisible )
{
    for( auto& it : m_allItems )
    {
        if( it.code == aNetCode )
        {
            it.visible = aVisible;
            break;
        }
    }
    Refresh( false );
}


void LixteenVirtualNetList::UpdateNetVisibilitiesBatch(
        const std::vector<std::pair<int, bool>>& aUpdates )
{
    if( aUpdates.empty() )
        return;
    std::map<int, bool> lut;
    for( const auto& [code, vis] : aUpdates )
        lut[code] = vis;
    for( auto& it : m_allItems )
    {
        auto found = lut.find( it.code );
        if( found != lut.end() )
            it.visible = found->second;
    }
    Refresh( false );
}


void LixteenVirtualNetList::UpdateNetColor( int aNetCode, const COLOR4D& aOwnColor )
{
    for( auto& it : m_allItems )
    {
        if( it.code == aNetCode )
        {
            it.ownColor = aOwnColor;
            break;
        }
    }
    if( m_onlyColored )
        rebuildFiltered();
    else
        Refresh( false );
}


void LixteenVirtualNetList::UpdateNetColorsBatch( const std::vector<int>& aNetCodes,
                                                  const COLOR4D&          aOwnColor )
{
    if( aNetCodes.empty() )
        return;
    std::set<int> codeSet( aNetCodes.begin(), aNetCodes.end() );
    for( auto& it : m_allItems )
    {
        if( codeSet.count( it.code ) > 0 )
            it.ownColor = aOwnColor;
    }
    if( m_onlyColored )
        rebuildFiltered();
    else
        Refresh( false );
}


void LixteenVirtualNetList::SetAllVisibility( bool aVisible )
{
    for( auto& it : m_allItems )
        it.visible = aVisible;
    Refresh( false );
}


void LixteenVirtualNetList::ApplyThemeColors( const wxColour& aBg )
{
    m_surfaceBg = aBg;
    SetBackgroundColour( aBg );
    Refresh( false );
}


int LixteenVirtualNetList::hitRowFromY( int aClientY ) const
{
    const int row = VirtualHitTest( aClientY );
    if( row == wxNOT_FOUND || row < 0 || static_cast<size_t>( row ) >= m_filteredIndices.size() )
        return -1;
    return row;
}


void LixteenVirtualNetList::onMouseMove( wxMouseEvent& aEvt )
{
    const wxPoint pt   = aEvt.GetPosition();
    const int     row  = hitRowFromY( pt.y );
    int           zone = 0;
    if( row >= 0 )
    {
        if( pt.x < FromDIP( 22 ) )
            zone = 1;
        else if( pt.x < FromDIP( 41 ) )
            zone = 2;
    }

    if( row != m_hoverRow || zone != m_hoverZone )
    {
        m_hoverRow  = row;
        m_hoverZone = zone;
        SetCursor( wxCursor( ( row >= 0 && zone != 0 ) ? wxCURSOR_HAND : wxCURSOR_ARROW ) );

        if( row >= 0 )
        {
            const auto& item = m_allItems[m_filteredIndices[static_cast<size_t>( row )]];
            wxString    tip;
            if( zone == 1 )
            {
                tip = wxString::FromUTF8( "点击选择网络高亮色（空心环 = 默认未着色，右键可清除）" );
            }
            else if( zone == 2 )
            {
                tip = wxString::Format( item.visible ? wxString::FromUTF8( "点击隐藏「%s」的飞线" )
                                                     : wxString::FromUTF8( "点击显示「%s」的飞线" ),
                                        item.name );
            }
            else
            {
                const wxString nc = item.netclassName.IsEmpty() ? wxString( NETCLASS::Default ) : item.netclassName;
                tip = wxString::Format(
                        wxString::FromUTF8( "%s  [%s]\n单击选中 · Ctrl/Shift 多选 · 右键建网络类/批量操作 · 双击高亮定位" ),
                        item.name, nc );
            }
            SetToolTip( tip );
        }
        else
        {
            UnsetToolTip();
        }
        Refresh( false );
    }
    aEvt.Skip();
}


void LixteenVirtualNetList::onMouseLeave( wxMouseEvent& aEvt )
{
    if( m_hoverRow != -1 )
    {
        m_hoverRow  = -1;
        m_hoverZone = 0;
        Refresh( false );
    }
    aEvt.Skip();
}


void LixteenVirtualNetList::onLeftDown( wxMouseEvent& aEvt )
{
    const wxPoint pt  = aEvt.GetPosition();
    const int     row = hitRowFromY( pt.y );
    if( row < 0 )
    {
        ClearSelection();
        return;
    }

    LixteenNetItem& item = m_allItems[m_filteredIndices[static_cast<size_t>( row )]];

    // Zone 1: Color dot swatch click -> open preset color popup
    if( pt.x < FromDIP( 22 ) )
    {
        if( m_callbacks.onClickColorDot )
        {
            std::vector<int> targets;
            if( m_selectedCodes.count( item.code ) > 0 && m_selectedCodes.size() > 1 )
                targets = GetSelectedNetCodes();
            else
                targets.push_back( item.code );

            const wxPoint scr = ClientToScreen( wxPoint( FromDIP( 24 ), pt.y ) );
            m_callbacks.onClickColorDot( targets, scr );
        }
        return;
    }

    // Zone 2: Visibility checkbox click -> toggle ratsnest WITHOUT clearing multi-selection
    if( pt.x < FromDIP( 41 ) )
    {
        item.visible = !item.visible;
        Refresh( false );
        if( m_callbacks.onToggleVisibility )
            m_callbacks.onToggleVisibility( item.code, item.visible );
        return;
    }

    // Zone 3: Row selection (Single / Ctrl toggle / Shift range)
    SetFocus();
    if( aEvt.ShiftDown() && m_anchorRow >= 0 && static_cast<size_t>( m_anchorRow ) < m_filteredIndices.size() )
    {
        const int lo = std::min( m_anchorRow, row );
        const int hi = std::max( m_anchorRow, row );
        if( !aEvt.CmdDown() )
            m_selectedCodes.clear();
        for( int r = lo; r <= hi; ++r )
            m_selectedCodes.insert( m_allItems[m_filteredIndices[static_cast<size_t>( r )]].code );
    }
    else if( aEvt.CmdDown() )
    {
        if( m_selectedCodes.count( item.code ) > 0 )
            m_selectedCodes.erase( item.code );
        else
            m_selectedCodes.insert( item.code );
        m_anchorRow = row;
    }
    else
    {
        m_selectedCodes.clear();
        m_selectedCodes.insert( item.code );
        m_anchorRow = row;
    }

    Refresh( false );
    if( m_callbacks.onSelectionChanged )
        m_callbacks.onSelectionChanged();
}


void LixteenVirtualNetList::onLeftDClick( wxMouseEvent& aEvt )
{
    const wxPoint pt  = aEvt.GetPosition();
    const int     row = hitRowFromY( pt.y );
    if( row < 0 || pt.x < FromDIP( 41 ) )
        return;

    const auto& item = m_allItems[m_filteredIndices[static_cast<size_t>( row )]];
    if( m_callbacks.onDoubleClickNet )
        m_callbacks.onDoubleClickNet( item.code );
}


void LixteenVirtualNetList::onRightDown( wxMouseEvent& aEvt )
{
    const wxPoint pt  = aEvt.GetPosition();
    const int     row = hitRowFromY( pt.y );
    if( row < 0 )
        return;

    const auto& item = m_allItems[m_filteredIndices[static_cast<size_t>( row )]];

    // Zone 1 right-click: quick-clear net color (matches tooltip "右键可清除")
    if( pt.x < FromDIP( 22 ) && m_callbacks.onRightClickColorDot )
    {
        m_callbacks.onRightClickColorDot( item.code );
        return;
    }

    if( m_selectedCodes.count( item.code ) == 0 )
    {
        m_selectedCodes.clear();
        m_selectedCodes.insert( item.code );
        m_anchorRow = row;
        Refresh( false );
        if( m_callbacks.onSelectionChanged )
            m_callbacks.onSelectionChanged();
    }

    if( m_callbacks.onContextMenu )
        m_callbacks.onContextMenu( ClientToScreen( pt ) );
}


void LixteenVirtualNetList::onKeyDown( wxKeyEvent& aEvt )
{
    const int key = aEvt.GetKeyCode();
    if( aEvt.CmdDown() && ( key == 'A' || key == 'a' ) )
    {
        SelectAllFiltered();
        return;
    }
    if( key == WXK_ESCAPE )
    {
        ClearSelection();
        return;
    }
    if( ( key == WXK_DOWN || key == WXK_UP ) && !m_filteredIndices.empty() )
    {
        const int n = static_cast<int>( m_filteredIndices.size() );
        int       nextRow = m_anchorRow;
        if( nextRow < 0 )
            nextRow = 0;
        else
            nextRow = std::clamp( nextRow + ( key == WXK_DOWN ? 1 : -1 ), 0, n - 1 );

        if( !aEvt.ShiftDown() )
            m_selectedCodes.clear();
        m_selectedCodes.insert( m_allItems[m_filteredIndices[static_cast<size_t>( nextRow )]].code );
        m_anchorRow = nextRow;
        if( !IsRowVisible( static_cast<size_t>( nextRow ) ) )
            ScrollToRow( static_cast<size_t>( nextRow ) );
        Refresh( false );
        if( m_callbacks.onSelectionChanged )
            m_callbacks.onSelectionChanged();
        return;
    }
    aEvt.Skip();
}


void LixteenVirtualNetList::onPaint( wxPaintEvent& )
{
    wxAutoBufferedPaintDC     dc( this );
    const wxSize              sz  = GetClientSize();
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    const wxColour bg = m_surfaceBg.IsOk() ? m_surfaceBg : pal.surfaceBg;
    dc.SetBrush( wxBrush( bg ) );
    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.DrawRectangle( 0, 0, sz.x, sz.y );

    if( m_filteredIndices.empty() )
    {
        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
        dc.SetFont( LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) ) );
        dc.SetTextForeground( pal.textSecondary );
        const wxString emptyMsg = m_allItems.empty()
                                          ? wxString::FromUTF8( "当前电路板暂无网络" )
                                          : wxString::FromUTF8( "未找到匹配的网络" );
        const wxSize   ext      = dc.GetTextExtent( emptyMsg );
        dc.DrawText( emptyMsg, std::max( FromDIP( 8 ), ( sz.x - ext.x ) / 2 ),
                     std::min( FromDIP( 28 ), std::max( FromDIP( 10 ), ( sz.y - ext.y ) / 3 ) ) );
        return;
    }

    const size_t   firstRow  = GetVisibleRowsBegin();
    const size_t   lastRow   = std::min( GetVisibleRowsEnd(), m_filteredIndices.size() );
    const int      rowH      = FromDIP( LixteenScaleUiDip( 25 ) );
    const wxFont   normFont  = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_NORMAL ) );
    const wxFont   boldFont  = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD ) );
    const wxFont   tagFont   = LixteenScaleFontForMemoryDC(
            this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_NORMAL ) );
    const wxString cleanQ    = StripWildcardsForHighlight( m_query );

    dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );

    int y = 0;
    for( size_t row = firstRow; row < lastRow; ++row, y += rowH )
    {
        const LixteenNetItem& item       = m_allItems[m_filteredIndices[row]];
        const bool            isSelected = ( m_selectedCodes.count( item.code ) > 0 );
        const bool            isHovered  = ( static_cast<int>( row ) == m_hoverRow );

        wxColour rowBg = bg;
        if( isSelected )
            rowBg = pal.accentBlueSoftBg;
        else if( isHovered )
            rowBg = pal.btnHoverBg;

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( gc )
            {
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                if( isSelected || isHovered )
                {
                    gc->SetBrush( wxBrush( rowBg ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( FromDIP( 3 ), y + 1, std::max( 4, sz.x - FromDIP( 6 ) ),
                                              rowH - 2, FromDIP( 5 ) );
                }

                // Style A color ring/dot (own color takes priority; fallback to inherited netclass color)
                const bool    hasOwn       = HasEffectiveColor( item.ownColor );
                const bool    hasInherited = !hasOwn && HasEffectiveColor( item.inheritedColor );
                const COLOR4D drawCol      = hasOwn ? item.ownColor
                                                    : ( hasInherited ? item.inheritedColor : COLOR4D::UNSPECIFIED );
                DrawStyleAColorDot( *gc, FromDIP( 13 ), y + rowH * 0.5, FromDIP( 48 ) / 10.0,
                                    drawCol, isHovered && m_hoverZone == 1, hasInherited, pal );
            }
        }

        // Crisp Sequoia visibility checkbox
        const int    cbSide = FromDIP( 14 );
        const wxRect cbRect( FromDIP( 24 ), y + ( rowH - cbSide ) / 2, cbSide, cbSide );
        KIUI::DrawMacCheckboxIcon( dc, cbRect, rowBg, item.visible ? 1 : 0,
                                   isHovered && m_hoverZone == 2, false );

        // Optional right-aligned netclass pill tag (only for non-Default classes when width allows)
        const int labelX  = FromDIP( 44 );
        int       rightX  = sz.x - FromDIP( 6 );
        const bool showTag = !item.netclassName.IsEmpty() && item.netclassName != NETCLASS::Default
                             && sz.x >= FromDIP( 185 );

        if( showTag )
        {
            dc.SetFont( tagFont );
            const wxSize tExt = dc.GetTextExtent( item.netclassName );
            const int    tw   = std::min( FromDIP( 72 ), tExt.x + FromDIP( 8 ) );
            const int    th   = FromDIP( 15 );
            const int    tx   = sz.x - FromDIP( 6 ) - tw;
            const int    ty   = y + ( rowH - th ) / 2;

            if( tx > labelX + FromDIP( 56 ) )
            {
                if( std::unique_ptr<wxGraphicsContext> tGc{ wxGraphicsContext::Create( dc ) } )
                {
                    tGc->SetBrush( wxBrush( isSelected ? pal.pillActiveBg : pal.pillSlotBg ) );
                    tGc->SetPen( *wxTRANSPARENT_PEN );
                    tGc->DrawRoundedRectangle( tx, ty, tw, th, FromDIP( 4 ) );
                }
                dc.SetTextForeground( isSelected ? pal.accentBlueSoftFg : pal.textSecondary );
                dc.SetClippingRegion( tx + 2, ty, tw - 4, th );
                dc.DrawText( item.netclassName, tx + std::max( 3, ( tw - tExt.x ) / 2 ),
                             ty + ( th - tExt.y ) / 2 );
                dc.DestroyClippingRegion();
                rightX = tx - FromDIP( 5 );
            }
        }

        // Net name with search-match highlight
        dc.SetFont( isSelected ? boldFont : normFont );
        const int ty   = y + ( rowH - dc.GetCharHeight() ) / 2;
        const int maxW = std::max( 16, rightX - labelX );
        DrawHighlightedText( dc, item.name, cleanQ, labelX, ty, maxW,
                             isSelected ? boldFont : normFont, boldFont,
                             isSelected ? pal.accentBlueSoftFg : pal.textPrimary,
                             pal.accentBlue );
    }
}
