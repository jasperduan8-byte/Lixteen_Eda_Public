#pragma once

#include <lixteen_theme_bridge.h>

#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/panel.h>
#include <wx/sizer.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

class LIXTEEN_SEQUOIA_FILTER_VIEW : public wxPanel
{
public:
    struct PresetSpec
    {
        wxString              label;
        wxString              tooltip;
        std::function<void()> onApply;
        std::function<bool()> isActive;
    };

    struct ItemSpec
    {
        wxCheckBox* cb      = nullptr;
        wxString    label;
        wxString    tooltip;
        bool        canSolo = true;
    };

    LIXTEEN_SEQUOIA_FILTER_VIEW( wxWindow*                       aParent,
                                 std::vector<PresetSpec>         aPresets,
                                 std::vector<ItemSpec>           aItems,
                                 std::function<void()>           aOnCommit,
                                 std::function<void( wxCheckBox* )> aOnSolo,
                                 std::function<void( bool )>     aOnSetAll ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE ),
            m_presets( std::move( aPresets ) ),
            m_items( std::move( aItems ) ),
            m_onCommit( std::move( aOnCommit ) ),
            m_onSolo( std::move( aOnSolo ) ),
            m_onSetAll( std::move( aOnSetAll ) )
    {
        SetName( wxS( "LixteenSequoiaFilterView" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        syncMetrics( FromDIP( 220 ) );

        Bind( wxEVT_PAINT, &LIXTEEN_SEQUOIA_FILTER_VIEW::onPaint, this );
        Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
        Bind( wxEVT_SIZE, [this]( wxSizeEvent& aEvt )
        {
            aEvt.Skip();
            syncMetrics( GetClientSize().x );
            Refresh( false );
        } );
        Bind( wxEVT_MOTION, &LIXTEEN_SEQUOIA_FILTER_VIEW::onMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& )
        {
            if( m_hoverPreset != -1 || m_hoverItem != -1 )
            {
                m_hoverPreset = -1;
                m_hoverItem   = -1;
                SetCursor( wxNullCursor );
                Refresh( false );
            }
        } );
        Bind( wxEVT_LEFT_DOWN, &LIXTEEN_SEQUOIA_FILTER_VIEW::onLeftDown, this );
        Bind( wxEVT_RIGHT_DOWN, &LIXTEEN_SEQUOIA_FILTER_VIEW::onRightDown, this );
        Bind( wxEVT_MOUSEWHEEL, &LIXTEEN_SEQUOIA_FILTER_VIEW::onMouseWheel, this );
    }

    void SetFlashState( const std::map<wxCheckBox*, int>& aCounters, int aMaxSteps )
    {
        m_flashCounters = aCounters;
        m_flashMaxSteps = std::max( 1, aMaxSteps );
        Refresh( false );
    }

    void SyncFromCheckboxes()
    {
        Refresh( false );
    }

    void UpdateItemLabel( wxCheckBox* aCb, const wxString& aLabel )
    {
        for( auto& it : m_items )
        {
            if( it.cb == aCb )
            {
                it.label = aLabel;
                break;
            }
        }
        Refresh( false );
    }

    void DetachCallbacks()
    {
        m_onCommit = nullptr;
        m_onSolo   = nullptr;
        m_onSetAll = nullptr;
        m_presets.clear();
    }

protected:
    wxSize DoGetBestSize() const override
    {
        const int w = std::max( FromDIP( 168 ), GetClientSize().x );
        return wxSize( FromDIP( 176 ), std::min( computeDesiredHeight( w ), FromDIP( 220 ) ) );
    }

private:
    struct ThemeTokens
    {
        LIXTEEN_THEME_MODE mode = LIXTEEN_THEME_MODE::LIGHT;
        bool               dark = false;
        wxColour           chromeBg;
        wxColour           cardBg;
        wxColour           cardBorder;
        wxColour           chipOffBg;
        wxColour           chipOffBorder;
        wxColour           chipOffFg;
        wxColour           chipOnBg;
        wxColour           chipOnBorder;
        wxColour           chipOnFg;
        wxColour           accent;
        wxColour           hoverBg;
        wxColour           hairline;
        wxColour           textPrimary;
        wxColour           textSecondary;
    };

    static ThemeTokens getTokens()
    {
        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        ThemeTokens t;
        t.mode          = mode;
        t.dark          = ( mode == LIXTEEN_THEME_MODE::DARK );
        t.chromeBg      = pal.chromeBg;
        t.cardBg        = pal.surfaceBg;
        t.accent        = pal.accentBlue;
        t.hoverBg       = pal.btnHoverBg;
        t.hairline      = pal.hairline;
        t.textPrimary   = pal.textPrimary;
        t.textSecondary = pal.textSecondary;

        if( mode == LIXTEEN_THEME_MODE::DARK )
        {
            t.cardBorder    = wxColour( 49, 56, 71 );
            t.chipOffBg     = wxColour( 26, 31, 41 );
            t.chipOffBorder = wxColour( 54, 62, 79 );
            t.chipOffFg     = wxColour( 156, 168, 188 );
            t.chipOnBg      = wxColour( 26, 58, 104 );
            t.chipOnBorder  = wxColour( 59, 125, 221 );
            t.chipOnFg      = wxColour( 203, 228, 255 );
        }
        else if( mode == LIXTEEN_THEME_MODE::EYECARE )
        {
            t.cardBorder    = wxColour( 210, 219, 201 );
            t.chipOffBg     = wxColour( 238, 242, 232 );
            t.chipOffBorder = wxColour( 196, 208, 186 );
            t.chipOffFg     = wxColour( 88, 102, 82 );
            t.chipOnBg      = wxColour( 213, 232, 250 );
            t.chipOnBorder  = wxColour( 145, 192, 238 );
            t.chipOnFg      = wxColour( 9, 73, 155 );
        }
        else
        {
            t.cardBorder    = wxColour( 226, 232, 240 );
            t.chipOffBg     = wxColour( 246, 248, 252 );
            t.chipOffBorder = wxColour( 216, 224, 234 );
            t.chipOffFg     = wxColour( 78, 92, 112 );
            t.chipOnBg      = wxColour( 230, 241, 255 );
            t.chipOnBorder  = wxColour( 179, 212, 252 );
            t.chipOnFg      = wxColour( 10, 88, 202 );
        }
        return t;
    }

    int presetColsForWidth( int aCardInnerW ) const
    {
        if( m_presets.empty() )
            return 0;
        if( m_presets.size() == 5 )
            return ( aCardInnerW >= FromDIP( 172 ) ) ? 5 : 3;
        return ( aCardInnerW >= FromDIP( 152 ) && m_presets.size() <= 4 )
                   ? static_cast<int>( m_presets.size() )
                   : 2;
    }

    int computeDesiredHeight( int aWidthPx ) const
    {
        const int outerPad = FromDIP( 6 );
        const int cardPad  = FromDIP( 8 );
        const int innerW   = std::max( FromDIP( 120 ), aWidthPx - ( outerPad + cardPad ) * 2 );
        const int rowGap   = FromDIP( 5 );

        int y = outerPad + cardPad;
        if( !m_presets.empty() )
        {
            const int pCols  = presetColsForWidth( innerW );
            const int pRows  = ( static_cast<int>( m_presets.size() ) + pCols - 1 ) / pCols;
            const int pH     = FromDIP( LixteenScaleUiDip( 22 ) );
            y += pRows * pH + std::max( 0, pRows - 1 ) * FromDIP( 4 );
            y += FromDIP( 11 );  // divider + gap
        }

        const int itemRows = ( static_cast<int>( m_items.size() ) + 1 ) / 2;
        const int chipH    = FromDIP( LixteenScaleUiDip( 24 ) );
        y += itemRows * chipH + std::max( 0, itemRows - 1 ) * rowGap;
        y += cardPad + outerPad;
        return y;
    }

    void syncMetrics( int aWidthPx )
    {
        const int w    = std::max( FromDIP( 168 ), aWidthPx );
        const int minH = FromDIP( 76 );
        const int fullH = computeDesiredHeight( w );
        const int maxScroll = std::max( 0, fullH - std::max( 0, GetClientSize().y ) );
        m_scrollY = std::clamp( m_scrollY, 0, maxScroll );

        if( GetMinSize().y != minH || GetMinSize().x != FromDIP( 150 ) )
        {
            SetMinSize( wxSize( FromDIP( 150 ), minH ) );
            InvalidateBestSize();
            if( wxWindow* p = GetParent() )
            {
                p->SetMinSize( wxSize( FromDIP( 150 ), minH ) );
            }
        }
    }

    void onMouseWheel( wxMouseEvent& aEvt )
    {
        const wxSize sz    = GetClientSize();
        const int    fullH = computeDesiredHeight( std::max( FromDIP( 168 ), sz.x ) );
        const int    maxS  = std::max( 0, fullH - sz.y );
        if( maxS <= 0 )
        {
            aEvt.Skip();
            return;
        }
        const int rot  = aEvt.GetWheelRotation();
        const int step = FromDIP( 24 );
        const int delta = ( rot > 0 ? -step : ( rot < 0 ? step : 0 ) );
        const int nextY = std::clamp( m_scrollY + delta, 0, maxS );
        if( nextY != m_scrollY )
        {
            m_scrollY = nextY;
            Refresh( false );
        }
    }

    void computeLayoutRects( const wxSize& aSz,
                             wxRect&       aCardRect,
                             int&          aDividerY ) const
    {
        m_presetRects.clear();
        m_itemRects.clear();
        aDividerY = -1;

        const int outerPad = FromDIP( 6 );
        const int cardPad  = FromDIP( 8 );
        const int colGap   = FromDIP( 5 );
        const int rowGap   = FromDIP( 5 );

        const int fullH     = computeDesiredHeight( std::max( FromDIP( 168 ), aSz.x ) );
        const int maxScroll = std::max( 0, fullH - aSz.y );
        const int scrollY   = std::clamp( m_scrollY, 0, maxScroll );
        const int sbReserve = ( maxScroll > 0 ) ? FromDIP( 6 ) : 0;

        const int cardW  = std::max( FromDIP( 80 ), aSz.x - outerPad * 2 - sbReserve );
        const int innerX = outerPad + cardPad;
        const int innerW = std::max( FromDIP( 60 ), cardW - cardPad * 2 );
        int       y      = outerPad + cardPad - scrollY;

        if( !m_presets.empty() )
        {
            const int pCols = presetColsForWidth( innerW );
            const int pH    = FromDIP( LixteenScaleUiDip( 22 ) );
            const int pGapX = FromDIP( 4 );
            const int pGapY = FromDIP( 4 );
            const int pW    = std::max( FromDIP( 28 ), ( innerW - ( pCols - 1 ) * pGapX ) / pCols );

            for( size_t i = 0; i < m_presets.size(); ++i )
            {
                const int col = static_cast<int>( i ) % pCols;
                const int row = static_cast<int>( i ) / pCols;
                const int rx  = innerX + col * ( pW + pGapX );
                const int rw  = ( col == pCols - 1 ) ? ( innerX + innerW - rx ) : pW;
                m_presetRects.emplace_back( rx, y + row * ( pH + pGapY ), std::max( 16, rw ), pH );
            }

            const int pRows = ( static_cast<int>( m_presets.size() ) + pCols - 1 ) / pCols;
            y += pRows * pH + std::max( 0, pRows - 1 ) * pGapY;
            aDividerY = y + FromDIP( 5 );
            y += FromDIP( 11 );
        }

        const int chipH = FromDIP( LixteenScaleUiDip( 24 ) );
        const int chipW = std::max( FromDIP( 40 ), ( innerW - colGap ) / 2 );
        for( size_t i = 0; i < m_items.size(); ++i )
        {
            const int col = static_cast<int>( i ) % 2;
            const int row = static_cast<int>( i ) / 2;
            const int rx  = innerX + col * ( chipW + colGap );
            const int rw  = ( col == 1 ) ? ( innerX + innerW - rx ) : chipW;
            m_itemRects.emplace_back( rx, y + row * ( chipH + rowGap ), std::max( 24, rw ), chipH );
        }

        const int itemRows = ( static_cast<int>( m_items.size() ) + 1 ) / 2;
        const int contentEndY =
                y + itemRows * chipH + std::max( 0, itemRows - 1 ) * rowGap + cardPad;
        const int cardTop = outerPad - scrollY;
        const int cardH   = std::max( FromDIP( 40 ), contentEndY - cardTop );
        aCardRect         = wxRect( outerPad, cardTop, cardW, cardH );
    }

    int hitPreset( const wxPoint& aPt ) const
    {
        for( size_t i = 0; i < m_presetRects.size(); ++i )
        {
            if( m_presetRects[i].Contains( aPt ) )
                return static_cast<int>( i );
        }
        return -1;
    }

    int hitItem( const wxPoint& aPt ) const
    {
        for( size_t i = 0; i < m_itemRects.size(); ++i )
        {
            if( m_itemRects[i].Contains( aPt ) )
                return static_cast<int>( i );
        }
        return -1;
    }

    void onMotion( wxMouseEvent& aEvt )
    {
        const wxPoint pt = aEvt.GetPosition();
        const int     hp = hitPreset( pt );
        const int     hi = ( hp < 0 ) ? hitItem( pt ) : -1;

        if( hp != m_hoverPreset || hi != m_hoverItem )
        {
            m_hoverPreset = hp;
            m_hoverItem   = hi;
            if( hp >= 0 && hp < static_cast<int>( m_presets.size() ) )
            {
                SetCursor( wxCursor( wxCURSOR_HAND ) );
                SetToolTip( m_presets[hp].tooltip );
            }
            else if( hi >= 0 && hi < static_cast<int>( m_items.size() ) )
            {
                SetCursor( wxCursor( wxCURSOR_HAND ) );
                const auto& item = m_items[hi];
                if( !item.tooltip.IsEmpty() )
                    SetToolTip( item.tooltip );
                else if( item.canSolo )
                    SetToolTip( wxString::FromUTF8( "左键切换启用状态 · 右键「仅选此项」" ) );
                else
                    SetToolTip( wxString::FromUTF8( "左键切换启用状态" ) );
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
        const wxPoint pt = aEvt.GetPosition();
        const int     hp = hitPreset( pt );
        if( hp >= 0 && hp < static_cast<int>( m_presets.size() ) )
        {
            if( m_presets[hp].onApply )
                m_presets[hp].onApply();
            if( m_onCommit )
                m_onCommit();
            Refresh( false );
            return;
        }

        const int hi = hitItem( pt );
        if( hi >= 0 && hi < static_cast<int>( m_items.size() ) )
        {
            wxCheckBox* cb = m_items[hi].cb;
            if( cb )
            {
                cb->SetValue( !cb->GetValue() );
                if( m_onCommit )
                    m_onCommit();
                Refresh( false );
            }
        }
    }

    void onRightDown( wxMouseEvent& aEvt )
    {
        const int hi = hitItem( aEvt.GetPosition() );
        if( hi < 0 || hi >= static_cast<int>( m_items.size() ) )
            return;

        const auto& item = m_items[hi];
        if( !item.cb )
            return;

        wxMenu menu;
        const int idSolo = wxWindow::NewControlId();
        const int idAll  = wxWindow::NewControlId();
        const int idNone = wxWindow::NewControlId();

        if( item.canSolo && m_onSolo )
        {
            menu.Append( idSolo, wxString::FromUTF8( "仅选「" ) + item.label + wxString::FromUTF8( "」" ) );
            menu.AppendSeparator();
        }
        if( m_onSetAll )
        {
            menu.Append( idAll, wxString::FromUTF8( "全部启用" ) );
            menu.Append( idNone, wxString::FromUTF8( "全部取消" ) );
        }

        menu.Bind( wxEVT_MENU, [this, idSolo, idAll, idNone, cb = item.cb]( wxCommandEvent& aMenuEvt )
        {
            const int id = aMenuEvt.GetId();
            if( id == idSolo && m_onSolo )
            {
                m_onSolo( cb );
            }
            else if( id == idAll && m_onSetAll )
            {
                m_onSetAll( true );
            }
            else if( id == idNone && m_onSetAll )
            {
                m_onSetAll( false );
            }
            Refresh( false );
        } );

        LixteenPrepareWindowForPopupMenu( this );
        PopupMenu( &menu );
    }

    void onPaint( wxPaintEvent& )
    {
        const wxSize sz = GetClientSize();
        syncMetrics( sz.x );

        wxAutoBufferedPaintDC dc( this );
        const ThemeTokens     t = getTokens();
        if( GetParent() && GetParent()->GetBackgroundColour() != t.chromeBg )
        {
            GetParent()->SetBackgroundColour( t.chromeBg );
        }

        dc.SetBrush( wxBrush( t.chromeBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( wxRect( wxPoint( 0, 0 ), sz ) );
        if( sz.x <= 16 || sz.y <= 16 )
            return;

        wxRect cardRect;
        int    dividerY = -1;
        computeLayoutRects( sz, cardRect, dividerY );

        struct TextRun
        {
            wxString text;
            wxFont   font;
            wxColour colour;
            int      x = 0;
            int      y = 0;
        };
        std::vector<TextRun> textRuns;
        textRuns.reserve( m_presets.size() + m_items.size() );

        const wxFont presetFontOff = LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -1.5 );
        const wxFont presetFontOn  = LixteenMakeUiFont( wxFONTWEIGHT_BOLD, -1.5 );
        const wxFont chipFontOff   = LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -1.0 );
        const wxFont chipFontOn    = LixteenMakeUiFont( wxFONTWEIGHT_BOLD, -1.0 );

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
                return;
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

            // Main Sequoia rounded card
            if( !t.dark )
            {
                gc->SetBrush( wxBrush( wxColour( 15, 23, 42, 10 ) ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( cardRect.x, cardRect.y + 1.0, cardRect.width, cardRect.height, FromDIP( 10 ) );
            }
            gc->SetBrush( wxBrush( t.cardBg ) );
            gc->SetPen( wxPen( t.cardBorder, 1.0 ) );
            gc->DrawRoundedRectangle( cardRect.x + 0.5, cardRect.y + 0.5,
                                      cardRect.width - 1.0, cardRect.height - 1.0, FromDIP( 10 ) );

            // Top quick presets
            for( size_t i = 0; i < m_presets.size() && i < m_presetRects.size(); ++i )
            {
                const wxRect& r      = m_presetRects[i];
                const bool    active = m_presets[i].isActive && m_presets[i].isActive();
                const bool    hover  = ( static_cast<int>( i ) == m_hoverPreset );

                const wxColour bg  = active ? t.chipOnBg : ( hover ? t.hoverBg : t.chipOffBg );
                const wxColour bdr = active ? ( hover ? t.accent : t.chipOnBorder )
                                            : ( hover ? t.textSecondary : t.chipOffBorder );
                const wxColour fg  = active ? t.chipOnFg : ( hover ? t.textPrimary : t.chipOffFg );

                gc->SetBrush( wxBrush( bg ) );
                gc->SetPen( wxPen( bdr, 1.0 ) );
                gc->DrawRoundedRectangle( r.x + 0.5, r.y + 0.5, r.width - 1.0, r.height - 1.0, FromDIP( 6 ) );

                const wxFont& fn = active ? presetFontOn : presetFontOff;
                dc.SetFont( fn );
                const wxString drawLbl = wxControl::Ellipsize( m_presets[i].label, dc, wxELLIPSIZE_END,
                                                               std::max( FromDIP( 14 ), r.width - FromDIP( 6 ) ) );
                int tw = 0, th = 0;
                dc.GetTextExtent( drawLbl, &tw, &th );
                textRuns.push_back( { drawLbl, fn, fg, r.x + ( r.width - tw ) / 2, r.y + ( r.height - th ) / 2 } );
            }

            // Divider line
            if( dividerY > 0 )
            {
                gc->SetPen( wxPen( t.hairline, 1.0 ) );
                gc->StrokeLine( cardRect.x + FromDIP( 8 ), dividerY + 0.5,
                                cardRect.GetRight() - FromDIP( 8 ), dividerY + 0.5 );
            }

            // 2-column filter toggle chips
            const int boxSz  = FromDIP( LixteenScaleUiDip( 12 ) );
            const int padL   = FromDIP( 7 );
            const int txtGap = FromDIP( 6 );

            for( size_t i = 0; i < m_items.size() && i < m_itemRects.size(); ++i )
            {
                const wxRect& r       = m_itemRects[i];
                const auto&   item    = m_items[i];
                const bool    checked = item.cb && item.cb->GetValue();
                const bool    hover   = ( static_cast<int>( i ) == m_hoverItem );

                int flashStep = 0;
                if( item.cb )
                {
                    auto it = m_flashCounters.find( item.cb );
                    if( it != m_flashCounters.end() )
                        flashStep = it->second;
                }
                const double flashRatio = ( flashStep > 0 )
                                              ? std::clamp( static_cast<double>( flashStep ) / m_flashMaxSteps, 0.0, 1.0 )
                                              : 0.0;

                wxColour bg  = checked ? t.chipOnBg : ( hover ? t.hoverBg : t.chipOffBg );
                wxColour bdr = checked ? ( hover ? t.accent : t.chipOnBorder )
                                       : ( hover ? t.textSecondary : t.chipOffBorder );
                wxColour fg  = checked ? t.chipOnFg : ( hover ? t.textPrimary : t.chipOffFg );

                gc->SetBrush( wxBrush( bg ) );
                gc->SetPen( wxPen( bdr, 1.0 ) );
                gc->DrawRoundedRectangle( r.x + 0.5, r.y + 0.5, r.width - 1.0, r.height - 1.0, FromDIP( 7 ) );

                if( flashRatio > 0.01 )
                {
                    const unsigned char alpha = static_cast<unsigned char>( std::lround( 130.0 * flashRatio ) );
                    gc->SetBrush( wxBrush( wxColour( 245, 158, 11, alpha ) ) );
                    gc->SetPen( wxPen( wxColour( 245, 158, 11 ), 1.4 ) );
                    gc->DrawRoundedRectangle( r.x + 0.5, r.y + 0.5, r.width - 1.0, r.height - 1.0, FromDIP( 7 ) );
                }

                // Crisp macOS Sequoia mini checkbox square
                const double bx = r.x + padL;
                const double by = r.y + ( r.height - boxSz ) * 0.5;
                if( checked )
                {
                    gc->SetBrush( wxBrush( t.accent ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( bx, by, boxSz, boxSz, FromDIP( 3 ) );

                    // Crisp white checkmark
                    gc->SetPen( wxPen( wxColour( 255, 255, 255 ), 1.5 ) );
                    wxGraphicsPath ck = gc->CreatePath();
                    ck.MoveToPoint( bx + boxSz * 0.22, by + boxSz * 0.52 );
                    ck.AddLineToPoint( bx + boxSz * 0.44, by + boxSz * 0.74 );
                    ck.AddLineToPoint( bx + boxSz * 0.80, by + boxSz * 0.28 );
                    gc->StrokePath( ck );
                }
                else
                {
                    gc->SetBrush( wxBrush( t.cardBg ) );
                    gc->SetPen( wxPen( hover ? t.textSecondary : t.chipOffBorder, 1.1 ) );
                    gc->DrawRoundedRectangle( bx + 0.5, by + 0.5, boxSz - 1.0, boxSz - 1.0, FromDIP( 3 ) );
                }

                const wxFont& fn      = checked ? chipFontOn : chipFontOff;
                const int     textX   = static_cast<int>( std::lround( bx ) ) + boxSz + txtGap;
                const int     maxTxtW = std::max( FromDIP( 16 ), r.GetRight() - textX - FromDIP( 4 ) );
                dc.SetFont( fn );
                const wxString drawLbl = wxControl::Ellipsize( item.label, dc, wxELLIPSIZE_END, maxTxtW );
                int            tw = 0, th = 0;
                dc.GetTextExtent( drawLbl, &tw, &th );
                textRuns.push_back( { drawLbl, fn, fg, textX, r.y + ( r.height - th ) / 2 } );
            }
        }

        // Crisp native GDI text pass
        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
        for( const auto& run : textRuns )
        {
            dc.SetFont( run.font );
            dc.SetTextForeground( run.colour );
            dc.DrawText( run.text, run.x, run.y );
        }

        // Sleek Sequoia overlay scrollbar thumb when docked shorter than content height
        const int fullH     = computeDesiredHeight( std::max( FromDIP( 168 ), sz.x ) );
        const int maxScroll = std::max( 0, fullH - sz.y );
        if( maxScroll > 0 && sz.y > FromDIP( 28 ) )
        {
            const int trackPad = FromDIP( 4 );
            const int trackH   = sz.y - trackPad * 2;
            const int thumbH   = std::max( FromDIP( 20 ),
                                           static_cast<int>( std::lround( static_cast<double>( trackH ) * sz.y / fullH ) ) );
            const int thumbY   = trackPad + static_cast<int>( std::lround(
                                     static_cast<double>( trackH - thumbH ) * m_scrollY / maxScroll ) );
            const int thumbW   = FromDIP( 4 );
            const int thumbX   = sz.x - thumbW - FromDIP( 2 );
            std::unique_ptr<wxGraphicsContext> sbGc( wxGraphicsContext::Create( dc ) );
            if( sbGc )
            {
                sbGc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                sbGc->SetPen( *wxTRANSPARENT_PEN );
                sbGc->SetBrush( wxBrush( t.dark ? wxColour( 148, 163, 184, 110 ) : wxColour( 100, 116, 139, 95 ) ) );
                sbGc->DrawRoundedRectangle( thumbX, thumbY, thumbW, thumbH, thumbW * 0.5 );
            }
        }
    }

    std::vector<PresetSpec>            m_presets;
    std::vector<ItemSpec>              m_items;
    std::function<void()>              m_onCommit;
    std::function<void( wxCheckBox* )> m_onSolo;
    std::function<void( bool )>        m_onSetAll;
    mutable std::vector<wxRect>        m_presetRects;
    mutable std::vector<wxRect>        m_itemRects;
    int                                m_hoverPreset = -1;
    int                                m_hoverItem   = -1;
    int                                m_scrollY     = 0;
    std::map<wxCheckBox*, int>         m_flashCounters;
    int                                m_flashMaxSteps = 10;
};
