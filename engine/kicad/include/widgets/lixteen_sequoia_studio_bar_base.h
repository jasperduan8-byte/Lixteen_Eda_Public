#pragma once

#include <lixteen_theme_bridge.h>
#include <lixteen_ui_fonts.h>

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/panel.h>
#include <wx/timer.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lixteen::studio_ui
{

enum class StudioIcon : int
{
    None = 0,
    Plus,
    Save,
    Undo,
    Redo,
    Rotate,
    Props,
    Table,
    Layers,
    SendToCanvas,
    Cube3D,
    FitScreen,
    Eye,
    EyeOff,
    Sidebar,
    Grid,
    Unit,
    Ruler,
    Select,
    Pin,
    Pad,
    Line,
    Rect,
    CircleArc,
    Polygon,
    Text,
    Anchor,
    Delete,
    Sparkle,
    ShieldOk,
    ShieldWarn,
    ShieldErr,
    More,
};

enum class StudioItemStyle : int
{
    Plain = 0,       ///< Tier-1 / Tier-2 clean borderless button (hover capsule)
    Capsule,         ///< Subtle bordered Sequoia chip
    AccentSoft,      ///< Soft Apple Blue accent highlight pill
    ToolInTray,      ///< Drawing tool inside recessed Row-2 segmented tray
    BadgeNeutral,    ///< Full-pill status badge (neutral)
    BadgeSuccess,    ///< Full-pill green pass badge
    BadgeWarn,       ///< Full-pill amber warning badge
    BadgeError,      ///< Full-pill red error badge
};

struct StudioBarItem
{
    std::string                                        id;
    wxString                                           label;
    wxString                                           tooltip;
    StudioIcon                                         icon        = StudioIcon::None;
    StudioItemStyle                                    style       = StudioItemStyle::Plain;
    bool                                               isSeparator = false;
    bool                                               hasDropdown = false;
    bool                                               active      = false;
    bool                                               enabled     = true;
    bool                                               visible     = true;
    bool                                               hasSwatch   = false;
    wxColour                                           swatchColor;
    std::function<void( const wxRect& aAnchorRect )>   onClick;
};

/**
 * Reusable macOS Sequoia Dual-Row Studio Header Bar for Symbol Editor and Footprint Editor.
 * - Row 1 (Tier 1, Medium 500): Primary commands left + view/layout/SRC-LRC badge pinned right.
 * - Row 2 (Tier 2, Regular 400): Recessed basic drawing tool tray left + Studio chips right.
 * - Automatic overflow folding into clean "更多 ▾" menus so right-pinned badges never clip.
 * - Direct wxAutoBufferedPaintDC + wxGraphicsContext rendering (zero 96-DPI wxMemoryDC shrink).
 */
class LixteenSequoiaStudioBarBase : public wxPanel
{
public:
    explicit LixteenSequoiaStudioBarBase( wxWindow* aParent )
        : wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                   wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE ),
          m_pollTimer( this )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        RefreshBarMetrics();

        Bind( wxEVT_PAINT, &LixteenSequoiaStudioBarBase::onPaint, this );
        Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
        Bind( wxEVT_SIZE, [this]( wxSizeEvent& aEvt ) {
            aEvt.Skip();
            m_layoutDirty = true;
            Refresh( false );
        } );
        Bind( wxEVT_MOTION, &LixteenSequoiaStudioBarBase::onMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& ) {
            if( m_hoverHit != -1 || m_pressHit != -1 )
            {
                m_hoverHit = -1;
                m_pressHit = -1;
                SetCursor( wxNullCursor );
                Refresh( false );
            }
        } );
        Bind( wxEVT_LEFT_DOWN, &LixteenSequoiaStudioBarBase::onLeftDown, this );
        Bind( wxEVT_LEFT_UP, &LixteenSequoiaStudioBarBase::onLeftUp, this );
        Bind( wxEVT_DPI_CHANGED, [this]( wxDPIChangedEvent& aEvt ) {
            aEvt.Skip();
            RefreshBarMetrics();
            m_layoutDirty = true;
            if( wxWindow* p = GetParent() )
                p->Layout();
            Refresh( false );
        } );
        Bind( wxEVT_DESTROY, [this]( wxWindowDestroyEvent& aEvt ) {
            if( aEvt.GetWindow() == this )
                m_pollTimer.Stop();
            aEvt.Skip();
        } );
        Bind( wxEVT_TIMER, [this]( wxTimerEvent& ) {
            if( IsBeingDeleted() || !IsShownOnScreen() )
                return;
            if( m_onPollSync )
                m_onPollSync();
        }, m_pollTimer.GetId() );
    }

    ~LixteenSequoiaStudioBarBase() override
    {
        m_pollTimer.Stop();
    }

    bool AcceptsFocus() const override { return false; }
    bool AcceptsFocusFromKeyboard() const override { return false; }

    int GetPreferredHeightPx() const
    {
        return FromDIP( LixteenScaleUiDip( 68 ) );
    }

    void RefreshBarMetrics()
    {
        const int h = GetPreferredHeightPx();
        SetMinSize( wxSize( FromDIP( 460 ), h ) );
        SetMaxSize( wxSize( -1, h ) );
        InvalidateBestSize();
    }

    void StartStateSyncTimer( std::function<void()> aCallback, int aIntervalMs = 260 )
    {
        m_onPollSync = std::move( aCallback );
        if( m_onPollSync )
            m_pollTimer.Start( aIntervalMs, wxTIMER_CONTINUOUS );
    }

    void MarkDirty()
    {
        m_layoutDirty = true;
        Refresh( false );
    }

    void ApplyTheme()
    {
        RefreshBarMetrics();
        m_layoutDirty = true;
        Refresh( false );
    }

    StudioBarItem* FindItem( const std::string& aId )
    {
        auto scan = [&]( std::vector<StudioBarItem>& vec ) -> StudioBarItem* {
            for( auto& it : vec )
            {
                if( !it.isSeparator && it.id == aId )
                    return &it;
            }
            return nullptr;
        };
        if( auto* p = scan( m_row1Left ) )  return p;
        if( auto* p = scan( m_row1Right ) ) return p;
        if( auto* p = scan( m_row2Tools ) ) return p;
        if( auto* p = scan( m_row2Chips ) ) return p;
        return nullptr;
    }

    void ShowThemedPopupMenu( wxMenu& aMenu, const wxRect& aAnchorRect )
    {
        LixteenPrepareWindowForPopupMenu( this );
        PopupMenu( &aMenu, wxPoint( aAnchorRect.x, aAnchorRect.GetBottom() + FromDIP( 2 ) ) );
    }

protected:
    std::vector<StudioBarItem> m_row1Left;
    std::vector<StudioBarItem> m_row1Right;
    std::vector<StudioBarItem> m_row2Tools;
    std::vector<StudioBarItem> m_row2Chips;

    static StudioBarItem MakeSeparator()
    {
        StudioBarItem s;
        s.isSeparator = true;
        return s;
    }

private:
    struct HitSlot
    {
        wxRect         rect;
        StudioBarItem* item          = nullptr;  // nullptr for synthetic overflow "更多" button
        bool           isRow1        = true;
        bool           isOverflowBtn = false;
        int            overflowRow   = 0;        // 1 or 2
    };

    wxFont makeRowFont( bool aRow1, bool aBold ) const
    {
        if( aRow1 )
        {
            return LixteenMakeUiFont( aBold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_MEDIUM, -0.8 );
        }
        return LixteenMakeUiFont( aBold ? wxFONTWEIGHT_MEDIUM : wxFONTWEIGHT_NORMAL, -1.3 );
    }

    int measureItemWidth( wxDC& aDc, const StudioBarItem& aItem, bool aRow1 ) const
    {
        if( aItem.isSeparator )
            return FromDIP( 9 );

        const bool isBadge = ( aItem.style == StudioItemStyle::BadgeNeutral
                               || aItem.style == StudioItemStyle::BadgeSuccess
                               || aItem.style == StudioItemStyle::BadgeWarn
                               || aItem.style == StudioItemStyle::BadgeError );
        const bool isTool  = ( aItem.style == StudioItemStyle::ToolInTray );
        const bool bold    = isBadge || aItem.active || aItem.style == StudioItemStyle::AccentSoft;

        aDc.SetFont( makeRowFont( aRow1, bold ) );
        int tw = 0, th = 0;
        if( !aItem.label.IsEmpty() )
            aDc.GetTextExtent( aItem.label, &tw, &th );

        const int padL   = isBadge ? FromDIP( 10 ) : ( isTool ? FromDIP( 7 ) : FromDIP( 7 ) );
        const int padR   = isBadge ? FromDIP( 10 ) : ( aItem.hasDropdown ? FromDIP( 6 ) : FromDIP( 7 ) );
        const int iconW  = ( aItem.icon != StudioIcon::None ) ? FromDIP( LixteenScaleUiDip( 13 ) ) : 0;
        const int swatW  = aItem.hasSwatch ? FromDIP( 9 ) : 0;
        const int leadW  = aItem.hasSwatch ? swatW : iconW;
        const int gap1   = ( leadW > 0 && !aItem.label.IsEmpty() ) ? FromDIP( 4 ) : 0;
        const int chevW  = aItem.hasDropdown ? FromDIP( 9 ) : 0;
        const int gap2   = ( aItem.hasDropdown && ( !aItem.label.IsEmpty() || leadW > 0 ) ) ? FromDIP( 3 ) : 0;

        return padL + leadW + gap1 + tw + gap2 + chevW + padR;
    }

    void rebuildLayout( wxDC& aDc )
    {
        m_hits.clear();
        m_row1Overflow.clear();
        m_row2Overflow.clear();
        m_row2TrayRect = wxRect();

        const wxSize sz   = GetClientSize();
        const int    h    = sz.y;
        const int    row1H = h / 2;
        const int    row2Y = row1H;
        const int    row2H = h - row1H;

        const int marginX = FromDIP( 8 );
        const int gapX    = FromDIP( 3 );
        const int btnH1   = std::max( FromDIP( 22 ), row1H - FromDIP( 8 ) );
        const int btnY1   = ( row1H - btnH1 ) / 2;
        const int btnH2   = std::max( FromDIP( 22 ), row2H - FromDIP( 8 ) );
        const int btnY2   = row2Y + ( row2H - btnH2 ) / 2;

        // ---- Row 1: Right-pinned group first (guaranteed zero clipping for SRC/LRC badge) ----
        int rightCursor = sz.x - marginX;
        std::vector<HitSlot> r1RightHits;
        for( int i = static_cast<int>( m_row1Right.size() ) - 1; i >= 0; --i )
        {
            StudioBarItem& it = m_row1Right[static_cast<size_t>( i )];
            if( !it.visible )
                continue;
            const int w = measureItemWidth( aDc, it, true );
            rightCursor -= w;
            HitSlot slot;
            slot.rect   = wxRect( rightCursor, btnY1, w, btnH1 );
            slot.item   = &it;
            slot.isRow1 = true;
            r1RightHits.push_back( slot );
            rightCursor -= gapX;
        }
        std::reverse( r1RightHits.begin(), r1RightHits.end() );

        // ---- Row 1: Left group with overflow folding into "更多 ▾" ----
        const int moreBtnW  = FromDIP( LixteenScaleUiDip( 54 ) );
        const int maxLeftX1 = std::max( marginX + FromDIP( 60 ), rightCursor - FromDIP( 8 ) );
        int       x1        = marginX;

        // Pre-measure visible left items to know whether overflow occurs
        int totalLeftW1 = 0;
        int visCnt1     = 0;
        for( const auto& it : m_row1Left )
        {
            if( !it.visible ) continue;
            totalLeftW1 += measureItemWidth( aDc, it, true ) + ( visCnt1 > 0 ? gapX : 0 );
            ++visCnt1;
        }
        const bool needOverflow1 = ( marginX + totalLeftW1 > maxLeftX1 );
        const int  limitX1       = needOverflow1 ? ( maxLeftX1 - moreBtnW - gapX ) : maxLeftX1;

        for( auto& it : m_row1Left )
        {
            if( !it.visible ) continue;
            const int w = measureItemWidth( aDc, it, true );
            if( x1 + w <= limitX1 )
            {
                HitSlot slot;
                slot.rect   = wxRect( x1, btnY1, w, btnH1 );
                slot.item   = &it;
                slot.isRow1 = true;
                m_hits.push_back( slot );
                x1 += w + gapX;
            }
            else if( !it.isSeparator )
            {
                m_row1Overflow.push_back( &it );
            }
        }
        if( !m_row1Overflow.empty() )
        {
            HitSlot moreSlot;
            moreSlot.rect          = wxRect( x1, btnY1, moreBtnW, btnH1 );
            moreSlot.item          = nullptr;
            moreSlot.isRow1        = true;
            moreSlot.isOverflowBtn = true;
            moreSlot.overflowRow   = 1;
            m_hits.push_back( moreSlot );
        }
        for( const auto& s : r1RightHits )
            m_hits.push_back( s );

        // ---- Row 2: Left Basic Drawing Tray (inside recessed rounded pill container) ----
        const int trayPad = FromDIP( 2 );
        const int trayH   = std::max( FromDIP( 24 ), row2H - FromDIP( 6 ) );
        const int trayY   = row2Y + ( row2H - trayH ) / 2;
        const int toolH   = std::max( FromDIP( 20 ), trayH - trayPad * 2 );
        const int toolY   = trayY + trayPad;
        const int toolGap = FromDIP( 2 );

        int x2 = marginX + trayPad;
        const int trayStartX = marginX;
        int lastToolRight    = x2;
        for( auto& it : m_row2Tools )
        {
            if( !it.visible ) continue;
            const int w = measureItemWidth( aDc, it, false );
            if( x2 + w + trayPad > sz.x - marginX )
                break;
            HitSlot slot;
            slot.rect   = wxRect( x2, toolY, w, toolH );
            slot.item   = &it;
            slot.isRow1 = false;
            m_hits.push_back( slot );
            lastToolRight = x2 + w;
            x2 += w + toolGap;
        }
        if( lastToolRight > trayStartX + trayPad )
        {
            m_row2TrayRect = wxRect( trayStartX, trayY, ( lastToolRight - trayStartX ) + trayPad, trayH );
            x2 = m_row2TrayRect.GetRight() + FromDIP( 10 );
        }
        else
        {
            x2 = marginX;
        }

        // ---- Row 2: Right Studio Chips with overflow folding into "更多 ▾" ----
        int totalChipsW = 0;
        int visChips    = 0;
        for( const auto& it : m_row2Chips )
        {
            if( !it.visible ) continue;
            totalChipsW += measureItemWidth( aDc, it, false ) + ( visChips > 0 ? gapX : 0 );
            ++visChips;
        }
        const int  maxRightX2    = sz.x - marginX;
        const bool needOverflow2 = ( x2 + totalChipsW > maxRightX2 );
        const int  limitX2       = needOverflow2 ? ( maxRightX2 - moreBtnW - gapX ) : maxRightX2;

        // If plenty of room, slightly separate Studio chips after drawing tray (clean right-ish rhythm)
        int chipX = x2;
        if( !needOverflow2 && ( maxRightX2 - ( x2 + totalChipsW ) ) > FromDIP( 24 ) )
        {
            chipX = maxRightX2 - totalChipsW;
        }

        for( auto& it : m_row2Chips )
        {
            if( !it.visible ) continue;
            const int w = measureItemWidth( aDc, it, false );
            if( chipX + w <= limitX2 )
            {
                HitSlot slot;
                slot.rect   = wxRect( chipX, btnY2, w, btnH2 );
                slot.item   = &it;
                slot.isRow1 = false;
                m_hits.push_back( slot );
                chipX += w + gapX;
            }
            else if( !it.isSeparator )
            {
                m_row2Overflow.push_back( &it );
            }
        }
        if( !m_row2Overflow.empty() )
        {
            HitSlot moreSlot;
            moreSlot.rect          = wxRect( std::min( chipX, maxRightX2 - moreBtnW ), btnY2, moreBtnW, btnH2 );
            moreSlot.item          = nullptr;
            moreSlot.isRow1        = false;
            moreSlot.isOverflowBtn = true;
            moreSlot.overflowRow   = 2;
            m_hits.push_back( moreSlot );
        }

        m_layoutDirty       = false;
        m_lastLayoutW       = sz.x;
        m_lastFontTenths    = LixteenGetUiFontTenths();
    }

    int hitTest( const wxPoint& aPt ) const
    {
        for( int i = 0; i < static_cast<int>( m_hits.size() ); ++i )
        {
            const HitSlot& s = m_hits[static_cast<size_t>( i )];
            if( s.item && s.item->isSeparator )
                continue;
            if( s.rect.Contains( aPt ) )
                return i;
        }
        return -1;
    }

    void onMotion( wxMouseEvent& aEvt )
    {
        const int h = hitTest( aEvt.GetPosition() );
        if( h != m_hoverHit )
        {
            m_hoverHit = h;
            if( h >= 0 )
            {
                const HitSlot& s = m_hits[static_cast<size_t>( h )];
                const bool enabled = s.isOverflowBtn || ( s.item && s.item->enabled );
                SetCursor( enabled ? wxCursor( wxCURSOR_HAND ) : wxNullCursor );
                if( s.isOverflowBtn )
                    SetToolTip( wxString::FromUTF8( "展开其余工具与快捷命令" ) );
                else if( s.item )
                    SetToolTip( s.item->tooltip );
            }
            else
            {
                SetCursor( wxNullCursor );
                UnsetToolTip();
            }
            Refresh( false );
        }
    }

    void onLeftDown( wxMouseEvent& aEvt )
    {
        const int h = hitTest( aEvt.GetPosition() );
        if( h >= 0 )
        {
            m_pressHit = h;
            Refresh( false );
        }
    }

    void onLeftUp( wxMouseEvent& aEvt )
    {
        const int h = hitTest( aEvt.GetPosition() );
        const int p = m_pressHit;
        m_pressHit  = -1;
        Refresh( false );
        if( h >= 0 && h == p && h < static_cast<int>( m_hits.size() ) )
        {
            const HitSlot slot = m_hits[static_cast<size_t>( h )];
            if( slot.isOverflowBtn )
            {
                openOverflowMenu( slot.overflowRow, slot.rect );
            }
            else if( slot.item && slot.item->enabled && slot.item->onClick )
            {
                slot.item->onClick( slot.rect );
            }
        }
    }

    void openOverflowMenu( int aRow, const wxRect& aAnchor )
    {
        const auto& list = ( aRow == 1 ) ? m_row1Overflow : m_row2Overflow;
        if( list.empty() )
            return;

        wxMenu menu;
        const int baseId = 26000;
        for( size_t i = 0; i < list.size(); ++i )
        {
            StudioBarItem* it = list[i];
            wxString       lbl = it->label;
            if( !it->tooltip.IsEmpty() )
            {
                // Keep clean short label in overflow menu
            }
            wxMenuItem* mi = menu.Append( baseId + static_cast<int>( i ), lbl );
            mi->Enable( it->enabled );
        }
        menu.Bind( wxEVT_MENU, [list, baseId, aAnchor]( wxCommandEvent& aEvt ) {
            const int idx = aEvt.GetId() - baseId;
            if( idx >= 0 && idx < static_cast<int>( list.size() ) )
            {
                StudioBarItem* it = list[static_cast<size_t>( idx )];
                if( it && it->enabled && it->onClick )
                    it->onClick( aAnchor );
            }
        } );
        ShowThemedPopupMenu( menu, aAnchor );
    }

    static void drawChevron( wxGraphicsContext* aGc, double aCx, double aCy, double aSize, const wxColour& aCol )
    {
        aGc->SetPen( wxPen( aCol, 1.35 ) );
        const double hw = aSize * 0.42;
        const double hh = aSize * 0.24;
        wxGraphicsPath p = aGc->CreatePath();
        p.MoveToPoint( aCx - hw, aCy - hh );
        p.AddLineToPoint( aCx, aCy + hh );
        p.AddLineToPoint( aCx + hw, aCy - hh );
        aGc->StrokePath( p );
    }

    static void drawVectorIcon( wxGraphicsContext* aGc, StudioIcon aIcon, double aX, double aY,
                                double aS, const wxColour& aCol )
    {
        if( aIcon == StudioIcon::None )
            return;
        const double cx = aX + aS * 0.5;
        const double cy = aY + aS * 0.5;
        const double r  = aS * 0.44;
        constexpr double kPi = 3.14159265358979323846;
        wxPen pen( aCol, std::max( 1.25, aS * 0.11 ) );
        pen.SetCap( wxCAP_ROUND );
        pen.SetJoin( wxJOIN_ROUND );
        aGc->SetPen( pen );
        aGc->SetBrush( *wxTRANSPARENT_BRUSH );

        switch( aIcon )
        {
        case StudioIcon::Plus:
            aGc->StrokeLine( cx - r * 0.78, cy, cx + r * 0.78, cy );
            aGc->StrokeLine( cx, cy - r * 0.78, cx, cy + r * 0.78 );
            break;
        case StudioIcon::Save:
            aGc->DrawRoundedRectangle( aX + aS * 0.14, aY + aS * 0.14, aS * 0.72, aS * 0.72, aS * 0.12 );
            aGc->DrawRectangle( aX + aS * 0.30, aY + aS * 0.14, aS * 0.40, aS * 0.24 );
            aGc->DrawRectangle( aX + aS * 0.28, aY + aS * 0.54, aS * 0.44, aS * 0.32 );
            break;
        case StudioIcon::Undo:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( aX + aS * 0.40, aY + aS * 0.24 );
            p.AddLineToPoint( aX + aS * 0.18, aY + aS * 0.42 );
            p.AddLineToPoint( aX + aS * 0.40, aY + aS * 0.60 );
            aGc->StrokePath( p );
            wxGraphicsPath p2 = aGc->CreatePath();
            p2.MoveToPoint( aX + aS * 0.22, aY + aS * 0.42 );
            p2.AddLineToPoint( aX + aS * 0.66, aY + aS * 0.42 );
            p2.AddArc( aX + aS * 0.66, aY + aS * 0.60, aS * 0.18, -kPi * 0.5, kPi * 0.5, true );
            p2.AddLineToPoint( aX + aS * 0.42, aY + aS * 0.78 );
            aGc->StrokePath( p2 );
            break;
        }
        case StudioIcon::Redo:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( aX + aS * 0.60, aY + aS * 0.24 );
            p.AddLineToPoint( aX + aS * 0.82, aY + aS * 0.42 );
            p.AddLineToPoint( aX + aS * 0.60, aY + aS * 0.60 );
            aGc->StrokePath( p );
            wxGraphicsPath p2 = aGc->CreatePath();
            p2.MoveToPoint( aX + aS * 0.78, aY + aS * 0.42 );
            p2.AddLineToPoint( aX + aS * 0.34, aY + aS * 0.42 );
            p2.AddArc( aX + aS * 0.34, aY + aS * 0.60, aS * 0.18, -kPi * 0.5, kPi * 0.5, false );
            p2.AddLineToPoint( aX + aS * 0.58, aY + aS * 0.78 );
            aGc->StrokePath( p2 );
            break;
        }
        case StudioIcon::Rotate:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.AddArc( cx, cy, r * 0.76, -kPi * 0.75, kPi * 0.65, true );
            aGc->StrokePath( p );
            aGc->StrokeLine( aX + aS * 0.66, aY + aS * 0.16, aX + aS * 0.84, aY + aS * 0.26 );
            aGc->StrokeLine( aX + aS * 0.84, aY + aS * 0.26, aX + aS * 0.72, aY + aS * 0.42 );
            break;
        }
        case StudioIcon::Props:
            aGc->StrokeLine( aX + aS * 0.12, aY + aS * 0.26, aX + aS * 0.88, aY + aS * 0.26 );
            aGc->StrokeLine( aX + aS * 0.12, cy, aX + aS * 0.88, cy );
            aGc->StrokeLine( aX + aS * 0.12, aY + aS * 0.74, aX + aS * 0.88, aY + aS * 0.74 );
            aGc->SetBrush( wxBrush( aCol ) );
            aGc->DrawEllipse( aX + aS * 0.26, aY + aS * 0.16, aS * 0.20, aS * 0.20 );
            aGc->DrawEllipse( aX + aS * 0.56, cy - aS * 0.10, aS * 0.20, aS * 0.20 );
            aGc->DrawEllipse( aX + aS * 0.34, aY + aS * 0.64, aS * 0.20, aS * 0.20 );
            break;
        case StudioIcon::Table:
            aGc->DrawRoundedRectangle( aX + aS * 0.12, aY + aS * 0.16, aS * 0.76, aS * 0.68, aS * 0.10 );
            aGc->StrokeLine( aX + aS * 0.12, aY + aS * 0.38, aX + aS * 0.88, aY + aS * 0.38 );
            aGc->StrokeLine( aX + aS * 0.12, aY + aS * 0.61, aX + aS * 0.88, aY + aS * 0.61 );
            aGc->StrokeLine( aX + aS * 0.44, aY + aS * 0.38, aX + aS * 0.44, aY + aS * 0.84 );
            break;
        case StudioIcon::Layers:
        {
            wxGraphicsPath p1 = aGc->CreatePath();
            p1.MoveToPoint( cx, aY + aS * 0.14 );
            p1.AddLineToPoint( aX + aS * 0.88, aY + aS * 0.38 );
            p1.AddLineToPoint( cx, aY + aS * 0.62 );
            p1.AddLineToPoint( aX + aS * 0.12, aY + aS * 0.38 );
            p1.CloseSubpath();
            aGc->StrokePath( p1 );
            wxGraphicsPath p2 = aGc->CreatePath();
            p2.MoveToPoint( aX + aS * 0.16, aY + aS * 0.60 );
            p2.AddLineToPoint( cx, aY + aS * 0.82 );
            p2.AddLineToPoint( aX + aS * 0.84, aY + aS * 0.60 );
            aGc->StrokePath( p2 );
            break;
        }
        case StudioIcon::SendToCanvas:
            aGc->DrawRoundedRectangle( aX + aS * 0.12, aY + aS * 0.26, aS * 0.56, aS * 0.60, aS * 0.10 );
            aGc->StrokeLine( aX + aS * 0.44, aY + aS * 0.54, aX + aS * 0.86, aY + aS * 0.14 );
            aGc->StrokeLine( aX + aS * 0.58, aY + aS * 0.14, aX + aS * 0.86, aY + aS * 0.14 );
            aGc->StrokeLine( aX + aS * 0.86, aY + aS * 0.14, aX + aS * 0.86, aY + aS * 0.42 );
            break;
        case StudioIcon::Cube3D:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( cx, aY + aS * 0.12 );
            p.AddLineToPoint( aX + aS * 0.86, aY + aS * 0.32 );
            p.AddLineToPoint( aX + aS * 0.86, aY + aS * 0.72 );
            p.AddLineToPoint( cx, aY + aS * 0.90 );
            p.AddLineToPoint( aX + aS * 0.14, aY + aS * 0.72 );
            p.AddLineToPoint( aX + aS * 0.14, aY + aS * 0.32 );
            p.CloseSubpath();
            aGc->StrokePath( p );
            aGc->StrokeLine( aX + aS * 0.14, aY + aS * 0.32, cx, aY + aS * 0.50 );
            aGc->StrokeLine( aX + aS * 0.86, aY + aS * 0.32, cx, aY + aS * 0.50 );
            aGc->StrokeLine( cx, aY + aS * 0.50, cx, aY + aS * 0.90 );
            break;
        }
        case StudioIcon::FitScreen:
        {
            const double d = aS * 0.24;
            const double m = aS * 0.14;
            aGc->StrokeLine( aX + m, aY + m + d, aX + m, aY + m );
            aGc->StrokeLine( aX + m, aY + m, aX + m + d, aY + m );
            aGc->StrokeLine( aX + aS - m - d, aY + m, aX + aS - m, aY + m );
            aGc->StrokeLine( aX + aS - m, aY + m, aX + aS - m, aY + m + d );
            aGc->StrokeLine( aX + m, aY + aS - m - d, aX + m, aY + aS - m );
            aGc->StrokeLine( aX + m, aY + aS - m, aX + m + d, aY + aS - m );
            aGc->StrokeLine( aX + aS - m - d, aY + aS - m, aX + aS - m, aY + aS - m );
            aGc->StrokeLine( aX + aS - m, aY + aS - m, aX + aS - m, aY + aS - m - d );
            break;
        }
        case StudioIcon::Eye:
        case StudioIcon::EyeOff:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( aX + aS * 0.10, cy );
            p.AddQuadCurveToPoint( cx, aY + aS * 0.12, aX + aS * 0.90, cy );
            p.AddQuadCurveToPoint( cx, aY + aS * 0.88, aX + aS * 0.10, cy );
            aGc->StrokePath( p );
            aGc->DrawEllipse( cx - aS * 0.13, cy - aS * 0.13, aS * 0.26, aS * 0.26 );
            if( aIcon == StudioIcon::EyeOff )
                aGc->StrokeLine( aX + aS * 0.18, aY + aS * 0.82, aX + aS * 0.82, aY + aS * 0.18 );
            break;
        }
        case StudioIcon::Sidebar:
            aGc->DrawRoundedRectangle( aX + aS * 0.12, aY + aS * 0.16, aS * 0.76, aS * 0.68, aS * 0.12 );
            aGc->StrokeLine( aX + aS * 0.38, aY + aS * 0.16, aX + aS * 0.38, aY + aS * 0.84 );
            break;
        case StudioIcon::Grid:
        {
            aGc->SetBrush( wxBrush( aCol ) );
            aGc->SetPen( *wxTRANSPARENT_PEN );
            const double dot = std::max( 1.8, aS * 0.14 );
            for( int gy = 0; gy < 3; ++gy )
                for( int gx = 0; gx < 3; ++gx )
                    aGc->DrawEllipse( aX + aS * ( 0.18 + gx * 0.30 ) - dot * 0.5,
                                      aY + aS * ( 0.18 + gy * 0.30 ) - dot * 0.5, dot, dot );
            break;
        }
        case StudioIcon::Unit:
        case StudioIcon::Ruler:
            aGc->DrawRoundedRectangle( aX + aS * 0.10, aY + aS * 0.30, aS * 0.80, aS * 0.40, aS * 0.08 );
            aGc->StrokeLine( aX + aS * 0.30, aY + aS * 0.30, aX + aS * 0.30, aY + aS * 0.52 );
            aGc->StrokeLine( cx, aY + aS * 0.30, cx, aY + aS * 0.46 );
            aGc->StrokeLine( aX + aS * 0.70, aY + aS * 0.30, aX + aS * 0.70, aY + aS * 0.52 );
            break;
        case StudioIcon::Select:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( aX + aS * 0.24, aY + aS * 0.14 );
            p.AddLineToPoint( aX + aS * 0.24, aY + aS * 0.84 );
            p.AddLineToPoint( aX + aS * 0.46, aY + aS * 0.64 );
            p.AddLineToPoint( aX + aS * 0.76, aY + aS * 0.60 );
            p.CloseSubpath();
            aGc->StrokePath( p );
            break;
        }
        case StudioIcon::Pin:
            aGc->DrawEllipse( aX + aS * 0.12, cy - aS * 0.15, aS * 0.30, aS * 0.30 );
            aGc->StrokeLine( aX + aS * 0.42, cy, aX + aS * 0.88, cy );
            aGc->StrokeLine( aX + aS * 0.88, cy - aS * 0.24, aX + aS * 0.88, cy + aS * 0.24 );
            break;
        case StudioIcon::Pad:
            aGc->DrawRoundedRectangle( aX + aS * 0.14, aY + aS * 0.22, aS * 0.72, aS * 0.56, aS * 0.18 );
            aGc->DrawEllipse( cx - aS * 0.12, cy - aS * 0.12, aS * 0.24, aS * 0.24 );
            break;
        case StudioIcon::Line:
            aGc->StrokeLine( aX + aS * 0.18, aY + aS * 0.82, aX + aS * 0.82, aY + aS * 0.18 );
            aGc->SetBrush( wxBrush( aCol ) );
            aGc->DrawEllipse( aX + aS * 0.12, aY + aS * 0.74, aS * 0.16, aS * 0.16 );
            aGc->DrawEllipse( aX + aS * 0.74, aY + aS * 0.12, aS * 0.16, aS * 0.16 );
            break;
        case StudioIcon::Rect:
            aGc->DrawRoundedRectangle( aX + aS * 0.14, aY + aS * 0.20, aS * 0.72, aS * 0.60, aS * 0.08 );
            break;
        case StudioIcon::CircleArc:
            aGc->DrawEllipse( aX + aS * 0.16, aY + aS * 0.16, aS * 0.68, aS * 0.68 );
            break;
        case StudioIcon::Polygon:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( cx, aY + aS * 0.14 );
            p.AddLineToPoint( aX + aS * 0.86, aY + aS * 0.42 );
            p.AddLineToPoint( aX + aS * 0.72, aY + aS * 0.84 );
            p.AddLineToPoint( aX + aS * 0.24, aY + aS * 0.84 );
            p.AddLineToPoint( aX + aS * 0.14, aY + aS * 0.44 );
            p.CloseSubpath();
            aGc->StrokePath( p );
            break;
        }
        case StudioIcon::Text:
            aGc->StrokeLine( aX + aS * 0.20, aY + aS * 0.84, cx, aY + aS * 0.16 );
            aGc->StrokeLine( cx, aY + aS * 0.16, aX + aS * 0.80, aY + aS * 0.84 );
            aGc->StrokeLine( aX + aS * 0.32, aY + aS * 0.62, aX + aS * 0.68, aY + aS * 0.62 );
            break;
        case StudioIcon::Anchor:
            aGc->DrawEllipse( cx - r * 0.56, cy - r * 0.56, r * 1.12, r * 1.12 );
            aGc->StrokeLine( cx - r * 0.92, cy, cx + r * 0.92, cy );
            aGc->StrokeLine( cx, cy - r * 0.92, cx, cy + r * 0.92 );
            break;
        case StudioIcon::Delete:
            aGc->StrokeLine( aX + aS * 0.22, aY + aS * 0.22, aX + aS * 0.78, aY + aS * 0.78 );
            aGc->StrokeLine( aX + aS * 0.78, aY + aS * 0.22, aX + aS * 0.22, aY + aS * 0.78 );
            break;
        case StudioIcon::Sparkle:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( cx, aY + aS * 0.10 );
            p.AddQuadCurveToPoint( cx, cy, aX + aS * 0.90, cy );
            p.AddQuadCurveToPoint( cx, cy, cx, aY + aS * 0.90 );
            p.AddQuadCurveToPoint( cx, cy, aX + aS * 0.10, cy );
            p.AddQuadCurveToPoint( cx, cy, cx, aY + aS * 0.10 );
            aGc->SetBrush( wxBrush( aCol ) );
            aGc->FillPath( p );
            break;
        }
        case StudioIcon::ShieldOk:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( aX + aS * 0.18, cy + aS * 0.02 );
            p.AddLineToPoint( aX + aS * 0.42, aY + aS * 0.74 );
            p.AddLineToPoint( aX + aS * 0.84, aY + aS * 0.26 );
            aGc->StrokePath( p );
            break;
        }
        case StudioIcon::ShieldWarn:
        case StudioIcon::ShieldErr:
            aGc->SetBrush( wxBrush( aCol ) );
            aGc->SetPen( *wxTRANSPARENT_PEN );
            aGc->DrawEllipse( cx - aS * 0.26, cy - aS * 0.26, aS * 0.52, aS * 0.52 );
            break;
        case StudioIcon::More:
            aGc->SetBrush( wxBrush( aCol ) );
            aGc->SetPen( *wxTRANSPARENT_PEN );
            for( int k = -1; k <= 1; ++k )
                aGc->DrawEllipse( cx + k * aS * 0.28 - aS * 0.09, cy - aS * 0.09, aS * 0.18, aS * 0.18 );
            break;
        default:
            break;
        }
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz = GetClientSize();
        if( sz.x <= 8 || sz.y <= 8 )
            return;

        const int desiredH = GetPreferredHeightPx();
        if( GetMinSize().y != desiredH )
        {
            RefreshBarMetrics();
            if( wxWindow* p = GetParent() )
                p->CallAfter( [p]() { if( p ) p->Layout(); } );
        }

        if( m_layoutDirty || sz.x != m_lastLayoutW || LixteenGetUiFontTenths() != m_lastFontTenths )
            rebuildLayout( dc );

        const LIXTEEN_THEME_MODE  mode   = LixteenGetActiveThemeMode();
        const bool                isDark = ( mode == LIXTEEN_THEME_MODE::DARK );
        const bool                isEye  = ( mode == LIXTEEN_THEME_MODE::EYECARE );
        const LIXTEEN_UI_PALETTE& pal    = LixteenGetActiveUiPalette();

        const int row1H = sz.y / 2;
        const int row2H = sz.y - row1H;

        // Subtle two-tier backgrounds matching main workbench
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.SetBrush( wxBrush( pal.chromeBg ) );
        dc.DrawRectangle( 0, 0, sz.x, row1H );
        dc.SetBrush( wxBrush( pal.subBarBg ) );
        dc.DrawRectangle( 0, row1H, sz.x, row2H );

        // Refined Tier-2 slate ink matching main workbench LixteenCanvasLinkBar
        const wxColour tier2Ink = isDark ? wxColour( 188, 194, 206 )
                                         : ( isEye ? wxColour( 48, 66, 56 ) : wxColour( 58, 63, 74 ) );

        struct TextRun
        {
            wxString text;
            wxFont   font;
            wxColour color;
            int      x = 0;
            int      y = 0;
        };
        std::vector<TextRun> textRuns;

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
                return;
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

            // Row 1 / Row 2 hairlines
            gc->SetPen( wxPen( pal.hairline, 1.0 ) );
            gc->StrokeLine( 0.0, row1H - 0.5, static_cast<double>( sz.x ), row1H - 0.5 );
            gc->StrokeLine( 0.0, sz.y - 0.5, static_cast<double>( sz.x ), sz.y - 0.5 );

            // Row 2 recessed drawing-tool tray
            if( !m_row2TrayRect.IsEmpty() )
            {
                gc->SetBrush( wxBrush( pal.pillSlotBg ) );
                gc->SetPen( wxPen( pal.hairline, 0.8 ) );
                gc->DrawRoundedRectangle( m_row2TrayRect.x + 0.5, m_row2TrayRect.y + 0.5,
                                          m_row2TrayRect.width - 1.0, m_row2TrayRect.height - 1.0,
                                          static_cast<double>( FromDIP( 8 ) ) );
            }

            const double iconSz = static_cast<double>( FromDIP( LixteenScaleUiDip( 13 ) ) );

            for( int i = 0; i < static_cast<int>( m_hits.size() ); ++i )
            {
                const HitSlot& s = m_hits[static_cast<size_t>( i )];
                const wxRect&  r = s.rect;

                if( s.item && s.item->isSeparator )
                {
                    const double sx = r.x + r.width * 0.5;
                    gc->SetPen( wxPen( pal.hairline, 1.0 ) );
                    gc->StrokeLine( sx, r.y + FromDIP( 4 ), sx, r.GetBottom() - FromDIP( 4 ) );
                    continue;
                }

                const bool hover   = ( i == m_hoverHit );
                const bool press   = ( i == m_pressHit );
                const bool enabled = s.isOverflowBtn || ( s.item && s.item->enabled );
                const bool active  = ( !s.isOverflowBtn && s.item && s.item->active );
                const StudioItemStyle st = s.isOverflowBtn ? StudioItemStyle::Capsule
                                                           : ( s.item ? s.item->style : StudioItemStyle::Plain );

                const bool isBadge = ( st == StudioItemStyle::BadgeNeutral
                                       || st == StudioItemStyle::BadgeSuccess
                                       || st == StudioItemStyle::BadgeWarn
                                       || st == StudioItemStyle::BadgeError );

                const double rad = isBadge ? ( r.height * 0.5 ) : static_cast<double>( FromDIP( 7 ) );

                wxColour bg;
                wxColour border;
                wxColour fg = s.isRow1 ? pal.textPrimary : tier2Ink;
                bool     hasFill   = false;
                bool     hasBorder = false;

                if( isBadge )
                {
                    hasFill = true;
                    if( st == StudioItemStyle::BadgeSuccess )
                    {
                        bg = pal.accentGreenSoftBg;
                        fg = pal.accentGreenSoftFg;
                    }
                    else if( st == StudioItemStyle::BadgeWarn )
                    {
                        bg = pal.accentAmberSoftBg;
                        fg = pal.accentAmberSoftFg;
                    }
                    else if( st == StudioItemStyle::BadgeError )
                    {
                        bg = pal.accentRedSoftBg;
                        fg = pal.accentRedSoftFg;
                    }
                    else
                    {
                        bg     = pal.pillSlotBg;
                        fg     = pal.textPrimary;
                        border = pal.btnCapsuleBorder;
                        hasBorder = true;
                    }
                    if( hover && enabled )
                    {
                        hasBorder = true;
                        border    = fg;
                    }
                }
                else if( st == StudioItemStyle::ToolInTray )
                {
                    if( active )
                    {
                        hasFill   = true;
                        hasBorder = true;
                        bg        = pal.pillActiveBg;
                        border    = isDark ? wxColour( 255, 255, 255, 28 ) : pal.pillActiveBorder;
                        fg        = isDark ? pal.accentBlueSoftFg : pal.accentBlue;
                    }
                    else if( press && enabled )
                    {
                        hasFill = true;
                        bg      = pal.btnPressBg;
                        fg      = pal.textPrimary;
                    }
                    else if( hover && enabled )
                    {
                        hasFill = true;
                        bg      = pal.btnHoverBg;
                        fg      = pal.textPrimary;
                    }
                }
                else if( st == StudioItemStyle::AccentSoft || active )
                {
                    hasFill = true;
                    bg      = pal.accentBlueSoftBg;
                    fg      = pal.accentBlueSoftFg;
                    if( hover && enabled )
                    {
                        hasBorder = true;
                        border    = pal.accentBlue;
                    }
                }
                else if( st == StudioItemStyle::Capsule )
                {
                    hasFill   = true;
                    hasBorder = true;
                    bg        = press ? pal.btnPressBg : ( hover ? pal.btnHoverBg : pal.btnCapsuleBg );
                    border    = pal.btnCapsuleBorder;
                    if( hover && enabled )
                        fg = pal.textPrimary;
                }
                else  // Plain
                {
                    if( press && enabled )
                    {
                        hasFill = true;
                        bg      = pal.btnPressBg;
                        fg      = pal.textPrimary;
                    }
                    else if( hover && enabled )
                    {
                        hasFill = true;
                        bg      = pal.btnHoverBg;
                        fg      = pal.textPrimary;
                    }
                }

                if( !enabled )
                    fg = pal.textSecondary;

                if( hasFill || hasBorder )
                {
                    gc->SetBrush( hasFill ? wxBrush( bg ) : *wxTRANSPARENT_BRUSH );
                    gc->SetPen( hasBorder ? wxPen( border, 1.0 ) : *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( r.x + 0.5, r.y + 0.5, r.width - 1.0, r.height - 1.0, rad );
                }

                const wxString   lbl      = s.isOverflowBtn ? wxString::FromUTF8( "更多" ) : s.item->label;
                const StudioIcon ico      = s.isOverflowBtn ? StudioIcon::None : s.item->icon;
                const bool       hasDrop  = s.isOverflowBtn ? true : s.item->hasDropdown;
                const bool       hasSwat  = ( !s.isOverflowBtn && s.item->hasSwatch );
                const bool       boldFont = isBadge || active || st == StudioItemStyle::AccentSoft;
                const wxFont     font     = makeRowFont( s.isRow1, boldFont );

                dc.SetFont( font );
                int tw = 0, th = 0;
                if( !lbl.IsEmpty() )
                    dc.GetTextExtent( lbl, &tw, &th );

                const double swatW   = hasSwat ? static_cast<double>( FromDIP( 9 ) ) : 0.0;
                const double leadW   = hasSwat ? swatW : ( ico != StudioIcon::None ? iconSz : 0.0 );
                const double gap1    = ( leadW > 0.0 && !lbl.IsEmpty() ) ? static_cast<double>( FromDIP( 4 ) ) : 0.0;
                const double chevW   = hasDrop ? static_cast<double>( FromDIP( 9 ) ) : 0.0;
                const double gap2    = ( hasDrop && ( !lbl.IsEmpty() || leadW > 0.0 ) ) ? static_cast<double>( FromDIP( 3 ) ) : 0.0;
                const double totalCW = leadW + gap1 + tw + gap2 + chevW;

                double       curX = r.x + std::max( static_cast<double>( FromDIP( 4 ) ), ( r.width - totalCW ) * 0.5 );
                const double cy   = r.y + r.height * 0.5;

                if( hasSwat )
                {
                    gc->SetBrush( wxBrush( s.item->swatchColor ) );
                    gc->SetPen( wxPen( isDark ? wxColour( 255, 255, 255, 80 ) : wxColour( 0, 0, 0, 50 ), 0.9 ) );
                    gc->DrawEllipse( curX, cy - swatW * 0.5, swatW, swatW );
                    curX += swatW + gap1;
                }
                else if( ico != StudioIcon::None )
                {
                    drawVectorIcon( gc.get(), ico, curX, cy - iconSz * 0.5, iconSz, fg );
                    curX += iconSz + gap1;
                }

                if( !lbl.IsEmpty() )
                {
                    textRuns.push_back( { lbl, font, fg,
                                          static_cast<int>( std::lround( curX ) ),
                                          static_cast<int>( std::lround( cy - th * 0.5 ) ) } );
                    curX += tw + gap2;
                }

                if( hasDrop )
                {
                    drawChevron( gc.get(), curX + chevW * 0.5, cy + 0.5, FromDIP( 8 ), fg );
                }
            }
        }

        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
        for( const auto& run : textRuns )
        {
            dc.SetFont( run.font );
            dc.SetTextForeground( run.color );
            dc.DrawText( run.text, run.x, run.y );
        }
    }

    wxTimer                     m_pollTimer;
    std::function<void()>       m_onPollSync;
    std::vector<HitSlot>        m_hits;
    std::vector<StudioBarItem*> m_row1Overflow;
    std::vector<StudioBarItem*> m_row2Overflow;
    wxRect                      m_row2TrayRect;
    int                         m_hoverHit     = -1;
    int                         m_pressHit     = -1;
    bool                        m_layoutDirty  = true;
    int                         m_lastLayoutW  = -1;
    int                         m_lastFontTenths = -1;
};

}  // namespace lixteen::studio_ui
