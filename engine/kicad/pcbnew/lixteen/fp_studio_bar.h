#pragma once

#include "../../../../src/lixteen/include/lixteen/library/footprint_symbol_studio.h"

#include <board_commit.h>
#include <class_draw_panel_gal.h>
#include <footprint.h>
#include <footprint_edit_frame.h>
#include <gal/graphics_abstraction_layer.h>
#include <json_common.h>
#include <layer_ids.h>
#include <lixteen_library_bridge.h>
#include <lixteen_theme_bridge.h>
#include <pad.h>
#include <pcb_field.h>
#include <pcb_shape.h>
#include <settings/color_settings.h>
#include <tool/actions.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_selection_tool.h>
#include <view/view.h>
#include <view/view_item.h>
#include <widgets/lixteen_sequoia_studio_bar_base.h>
#include <widgets/wx_infobar.h>

#include <wx/button.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace lixteen::fp_studio
{

inline std::vector<library::PadGeometryInfo> CollectFootprintPads( const FOOTPRINT* aFp )
{
    std::vector<library::PadGeometryInfo> pads;
    if( !aFp )
        return pads;

    std::vector<double> areas;
    for( const PAD* pad : aFp->Pads() )
    {
        if( !pad ) continue;
        const double w = pcbIUScale.IUTomm( pad->GetSize( F_Cu ).x );
        const double h = pcbIUScale.IUTomm( pad->GetSize( F_Cu ).y );
        areas.push_back( w * h );
    }
    double medianArea = 0.0;
    if( !areas.empty() )
    {
        std::sort( areas.begin(), areas.end() );
        medianArea = areas[ areas.size() / 2 ];
    }

    for( const PAD* pad : aFp->Pads() )
    {
        if( !pad ) continue;
        library::PadGeometryInfo g;
        g.number  = pad->GetNumber().ToUTF8().data();
        const VECTOR2I pos = pad->GetPosition();
        g.x_mm    = pcbIUScale.IUTomm( pos.x );
        g.y_mm    = pcbIUScale.IUTomm( pos.y );

        const double rawW  = pcbIUScale.IUTomm( pad->GetSize( F_Cu ).x );
        const double rawH  = pcbIUScale.IUTomm( pad->GetSize( F_Cu ).y );
        const double deg   = std::fmod( std::abs( pad->GetOrientationDegrees() ), 180.0 );
        const bool   rot90 = ( deg > 45.0 && deg < 135.0 );
        g.w_mm    = rot90 ? rawH : rawW;
        g.h_mm    = rot90 ? rawW : rawH;
        g.drill_mm = pcbIUScale.IUTomm( std::max( pad->GetDrillSize().x, pad->GetDrillSize().y ) );
        g.is_tht  = ( pad->GetAttribute() == PAD_ATTRIB::PTH || pad->GetAttribute() == PAD_ATTRIB::NPTH );
        if( pad->GetLocalSolderMaskMargin().has_value() )
            g.mask_exp_mm = pcbIUScale.IUTomm( pad->GetLocalSolderMaskMargin().value() );
        else
            g.mask_exp_mm = 0.05;

        const double area = rawW * rawH;
        g.is_ep = ( !g.is_tht && areas.size() >= 5 && medianArea > 1e-4 && area >= medianArea * 3.0
                    && std::hypot( g.x_mm, g.y_mm ) < 0.8 );
        pads.push_back( std::move( g ) );
    }
    return pads;
}

inline std::vector<library::Segment2D> CollectSilkSegments( const FOOTPRINT* aFp,
                                                            double&          aOutMaxWidthMm,
                                                            bool&            aOutHasCourtyard,
                                                            bool&            aOutHasFab,
                                                            bool&            aOutHasPin1Dot )
{
    std::vector<library::Segment2D> segs;
    aOutMaxWidthMm   = 0.0;
    aOutHasCourtyard = false;
    aOutHasFab       = false;
    aOutHasPin1Dot   = false;
    if( !aFp )
        return segs;

    for( const BOARD_ITEM* item : aFp->GraphicalItems() )
    {
        if( !item || item->Type() != PCB_SHAPE_T )
            continue;
        const auto* sh = static_cast<const PCB_SHAPE*>( item );
        const PCB_LAYER_ID layer = sh->GetLayer();
        if( layer == F_CrtYd || layer == B_CrtYd )
            aOutHasCourtyard = true;
        else if( layer == F_Fab || layer == B_Fab )
            aOutHasFab = true;
        else if( layer == F_SilkS )
        {
            aOutMaxWidthMm = std::max( aOutMaxWidthMm, pcbIUScale.IUTomm( sh->GetWidth() ) );
            const SHAPE_T st = sh->GetShape();
            if( st == SHAPE_T::SEGMENT )
            {
                segs.push_back( { pcbIUScale.IUTomm( sh->GetStart().x ),
                                  pcbIUScale.IUTomm( sh->GetStart().y ),
                                  pcbIUScale.IUTomm( sh->GetEnd().x ),
                                  pcbIUScale.IUTomm( sh->GetEnd().y ) } );
            }
            else if( st == SHAPE_T::RECTANGLE )
            {
                const double x0 = pcbIUScale.IUTomm( sh->GetStart().x );
                const double y0 = pcbIUScale.IUTomm( sh->GetStart().y );
                const double x1 = pcbIUScale.IUTomm( sh->GetEnd().x );
                const double y1 = pcbIUScale.IUTomm( sh->GetEnd().y );
                segs.push_back( { x0, y0, x1, y0 } );
                segs.push_back( { x1, y0, x1, y1 } );
                segs.push_back( { x1, y1, x0, y1 } );
                segs.push_back( { x0, y1, x0, y0 } );
            }
            else if( st == SHAPE_T::CIRCLE )
            {
                if( pcbIUScale.IUTomm( sh->GetRadius() ) <= 0.6 )
                    aOutHasPin1Dot = true;
            }
        }
    }
    return segs;
}

// ============================================================================
// Left Single-Column Switchable Dock Host: [ 封装库 | 外观图层 ]
// Matches Lixteen EDA Main PCB Workbench (Left: Library/Layers, Right: Properties/Filter)
// ============================================================================
class LixteenFpLeftDockHost final : public wxPanel
{
public:
    LixteenFpLeftDockHost( wxWindow* aParent, wxWindow* aLibTreePane, wxWindow* aAppearancePane )
        : wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN ),
          m_libPane( aLibTreePane ),
          m_layersPane( aAppearancePane )
    {
        auto* root = new wxBoxSizer( wxVERTICAL );
        m_contentHost = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                     wxNO_BORDER | wxCLIP_CHILDREN );
        auto* contentSz = new wxBoxSizer( wxVERTICAL );

        if( m_libPane )
        {
            m_libPane->Reparent( m_contentHost );
            m_libPane->Show( true );
            contentSz->Add( m_libPane, 1, wxEXPAND );
        }
        if( m_layersPane )
        {
            m_layersPane->Reparent( m_contentHost );
            m_layersPane->Show( false );
            contentSz->Add( m_layersPane, 1, wxEXPAND );
        }
        m_contentHost->SetSizer( contentSz );
        root->Add( m_contentHost, 1, wxEXPAND );

        m_tabStrip = new BottomTabStrip( this );
        root->Add( m_tabStrip, 0, wxEXPAND );

        SetSizer( root );
        ApplyTheme();
    }

    void SetActiveTab( int aIdx, bool aNotify = true )
    {
        const int clamped = std::clamp( aIdx, 0, 1 );
        m_activeTab = clamped;
        if( m_libPane )    m_libPane->Show( clamped == 0 );
        if( m_layersPane ) m_layersPane->Show( clamped == 1 );
        if( m_tabStrip )   m_tabStrip->SetActiveIndex( clamped );
        if( m_contentHost ) m_contentHost->Layout();
        Layout();
        Refresh( false );
        if( aNotify && m_onTabChanged )
            m_onTabChanged( clamped );
    }

    int GetActiveTab() const { return m_activeTab; }

    void SetOnTabChanged( std::function<void( int )> aCb )
    {
        m_onTabChanged = std::move( aCb );
    }

    void ApplyTheme()
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        SetBackgroundColour( pal.surfaceBg );
        if( m_contentHost ) m_contentHost->SetBackgroundColour( pal.surfaceBg );
        if( m_tabStrip )    m_tabStrip->RefreshMetricsAndPaint();
        Refresh( false );
    }

private:
    class BottomTabStrip final : public wxPanel
    {
    public:
        explicit BottomTabStrip( LixteenFpLeftDockHost* aOwner )
            : wxPanel( aOwner, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                       wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE ),
              m_owner( aOwner )
        {
            SetName( wxS( "LixteenSkipTheme" ) );
            SetBackgroundStyle( wxBG_STYLE_PAINT );
            SetCursor( wxCursor( wxCURSOR_HAND ) );
            m_labels[0] = wxString::FromUTF8( "封装库" );
            m_labels[1] = wxString::FromUTF8( "外观图层" );
            RefreshMetricsAndPaint();

            Bind( wxEVT_PAINT, &BottomTabStrip::onPaint, this );
            Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
            Bind( wxEVT_MOTION, [this]( wxMouseEvent& e ) {
                const int h = hitTab( e.GetPosition() );
                if( h != m_hoverIdx )
                {
                    m_hoverIdx = h;
                    Refresh( false );
                }
            } );
            Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& ) {
                if( m_hoverIdx != -1 )
                {
                    m_hoverIdx = -1;
                    Refresh( false );
                }
            } );
            Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& e ) {
                const int h = hitTab( e.GetPosition() );
                if( h >= 0 && m_owner )
                    m_owner->SetActiveTab( h, true );
            } );
            Bind( wxEVT_DPI_CHANGED, [this]( wxDPIChangedEvent& e ) {
                e.Skip();
                RefreshMetricsAndPaint();
                if( wxWindow* p = GetParent() ) p->Layout();
            } );
        }

        void RefreshMetricsAndPaint()
        {
            const int h = FromDIP( LixteenScaleUiDip( 36 ) );
            SetMinSize( wxSize( FromDIP( 140 ), h ) );
            SetMaxSize( wxSize( -1, h ) );
            InvalidateBestSize();
            Refresh( false );
        }

        void SetActiveIndex( int aIdx )
        {
            const int c = std::clamp( aIdx, 0, 1 );
            if( m_activeIdx != c )
            {
                m_activeIdx = c;
                Refresh( false );
            }
        }

    private:
        int hitTab( const wxPoint& aPt ) const
        {
            const wxSize sz = GetClientSize();
            const int padX = FromDIP( 6 );
            const int padY = FromDIP( 4 );
            const int avail = std::max( 60, sz.x - padX * 2 );
            const int half = avail / 2;
            if( aPt.y < padY || aPt.y > sz.y - padY ) return -1;
            if( aPt.x >= padX && aPt.x < padX + half ) return 0;
            if( aPt.x >= padX + half && aPt.x <= sz.x - padX ) return 1;
            return -1;
        }

        void onPaint( wxPaintEvent& )
        {
            wxAutoBufferedPaintDC dc( this );
            const wxSize sz = GetClientSize();
            if( sz.x <= 6 || sz.y <= 6 ) return;

            const LIXTEEN_UI_PALETTE& pal    = LixteenGetActiveUiPalette();
            const bool                isDark = pal.dark;

            dc.SetPen( *wxTRANSPARENT_PEN );
            dc.SetBrush( wxBrush( pal.subBarBg ) );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );

            struct Run { wxString txt; wxFont fn; wxColour col; int x; int y; };
            std::vector<Run> runs;
            {
                std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
                if( !gc ) return;
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

                gc->SetPen( wxPen( pal.hairline, 1.0 ) );
                gc->StrokeLine( 0.0, 0.5, static_cast<double>( sz.x ), 0.5 );

                const int padX = FromDIP( 6 );
                const int padY = FromDIP( 4 );
                const double trackX = static_cast<double>( padX );
                const double trackY = static_cast<double>( padY );
                const double trackW = std::max( 60.0, static_cast<double>( sz.x - padX * 2 ) );
                const double trackH = std::max( 20.0, static_cast<double>( sz.y - padY * 2 ) );
                const double trRad  = std::min( static_cast<double>( FromDIP( 8 ) ), trackH * 0.35 );

                gc->SetBrush( wxBrush( pal.pillSlotBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( trackX, trackY, trackW, trackH, trRad );

                const double innerPad = FromDIP( 2 );
                const double segW     = std::max( 24.0, ( trackW - innerPad * 2.0 ) * 0.5 );
                const double segH     = std::max( 16.0, trackH - innerPad * 2.0 );
                const double segRad   = std::max( 4.5, trRad - 1.5 );

                for( int i = 0; i < 2; ++i )
                {
                    const double rx = trackX + innerPad + i * segW;
                    const double ry = trackY + innerPad;
                    const bool active = ( i == m_activeIdx );
                    const bool hover  = ( i == m_hoverIdx );

                    if( active )
                    {
                        if( !isDark )
                        {
                            gc->SetBrush( wxBrush( wxColour( 0, 0, 0, 14 ) ) );
                            gc->SetPen( *wxTRANSPARENT_PEN );
                            gc->DrawRoundedRectangle( rx, ry + 1.0, segW, segH, segRad );
                        }
                        gc->SetBrush( wxBrush( pal.pillActiveBg ) );
                        gc->SetPen( wxPen( isDark ? wxColour( 255, 255, 255, 24 ) : pal.pillActiveBorder, 1.0 ) );
                        gc->DrawRoundedRectangle( rx + 0.5, ry + 0.5, segW - 1.0, segH - 1.0, segRad );
                    }
                    else if( hover )
                    {
                        gc->SetBrush( wxBrush( pal.btnHoverBg ) );
                        gc->SetPen( *wxTRANSPARENT_PEN );
                        gc->DrawRoundedRectangle( rx + 1.0, ry + 1.0, segW - 2.0, segH - 2.0, segRad );
                    }

                    const wxFont   fn = LixteenMakeUiFont( active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL, -0.8 );
                    const wxColour fg = active ? ( isDark ? pal.accentBlueSoftFg : pal.accentBlue )
                                               : ( hover ? pal.textPrimary : pal.textToolbarIdle );
                    dc.SetFont( fn );
                    int tw = 0, th = 0;
                    dc.GetTextExtent( m_labels[static_cast<size_t>( i )], &tw, &th );

                    const double icoSz = static_cast<double>( FromDIP( LixteenScaleUiDip( 12 ) ) );
                    const double gap   = static_cast<double>( FromDIP( 4 ) );
                    const bool   showI = ( segW >= static_cast<double>( FromDIP( 76 ) ) );
                    const double cw    = ( showI ? ( icoSz + gap ) : 0.0 ) + tw;
                    const double x0    = rx + std::max( static_cast<double>( FromDIP( 4 ) ), ( segW - cw ) * 0.5 );
                    const double cy    = ry + segH * 0.5;

                    if( showI )
                    {
                        gc->SetPen( wxPen( fg, 1.3 ) );
                        gc->SetBrush( *wxTRANSPARENT_BRUSH );
                        if( i == 0 )
                        {
                            // Footprint IC chip icon
                            gc->DrawRoundedRectangle( x0 + FromDIP( 2 ), cy - FromDIP( 4 ),
                                                      icoSz - FromDIP( 4 ), FromDIP( 8 ), FromDIP( 1.5 ) );
                            gc->StrokeLine( x0, cy - FromDIP( 2 ), x0 + FromDIP( 2 ), cy - FromDIP( 2 ) );
                            gc->StrokeLine( x0, cy + FromDIP( 2 ), x0 + FromDIP( 2 ), cy + FromDIP( 2 ) );
                            gc->StrokeLine( x0 + icoSz - FromDIP( 2 ), cy - FromDIP( 2 ), x0 + icoSz, cy - FromDIP( 2 ) );
                            gc->StrokeLine( x0 + icoSz - FromDIP( 2 ), cy + FromDIP( 2 ), x0 + icoSz, cy + FromDIP( 2 ) );
                        }
                        else
                        {
                            // Stacked layers diamond icon
                            const double icx = x0 + icoSz * 0.5;
                            wxGraphicsPath p1 = gc->CreatePath();
                            p1.MoveToPoint( icx, cy - icoSz * 0.36 );
                            p1.AddLineToPoint( x0 + icoSz * 0.92, cy - icoSz * 0.06 );
                            p1.AddLineToPoint( icx, cy + icoSz * 0.24 );
                            p1.AddLineToPoint( x0 + icoSz * 0.08, cy - icoSz * 0.06 );
                            p1.CloseSubpath();
                            gc->StrokePath( p1 );
                            wxGraphicsPath p2 = gc->CreatePath();
                            p2.MoveToPoint( x0 + icoSz * 0.14, cy + icoSz * 0.20 );
                            p2.AddLineToPoint( icx, cy + icoSz * 0.44 );
                            p2.AddLineToPoint( x0 + icoSz * 0.86, cy + icoSz * 0.20 );
                            gc->StrokePath( p2 );
                        }
                    }
                    const double tx = showI ? ( x0 + icoSz + gap ) : x0;
                    runs.push_back( { m_labels[static_cast<size_t>( i )], fn, fg,
                                      static_cast<int>( std::lround( tx ) ),
                                      static_cast<int>( std::lround( cy - th * 0.5 ) ) } );
                }
            }
            dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
            for( const auto& r : runs )
            {
                dc.SetFont( r.fn );
                dc.SetTextForeground( r.col );
                dc.DrawText( r.txt, r.x, r.y );
            }
        }

        LixteenFpLeftDockHost* m_owner = nullptr;
        std::array<wxString, 2> m_labels;
        int m_activeIdx = 0;
        int m_hoverIdx  = -1;
    };

    wxPanel*                  m_contentHost = nullptr;
    wxWindow*                 m_libPane     = nullptr;
    wxWindow*                 m_layersPane  = nullptr;
    BottomTabStrip*           m_tabStrip    = nullptr;
    int                       m_activeTab   = 0;
    std::function<void( int )> m_onTabChanged;
};

// ============================================================================
// Live OpenGL/Cairo GAL Overlay for Key Footprint Dimensions (D key)
// ============================================================================
class LixteenFpDimOverlay final : public KIGFX::VIEW_ITEM
{
public:
    explicit LixteenFpDimOverlay( FOOTPRINT_EDIT_FRAME* aFrame )
        : VIEW_ITEM( false, false ),
          m_frame( aFrame )
    {
    }

    void SetEnabled( bool aEnable ) { m_enabled = aEnable; }
    bool IsEnabled() const { return m_enabled; }

    wxString GetClass() const override { return wxT( "LixteenFpDimOverlay" ); }

    const BOX2I ViewBBox() const override
    {
        BOX2I b;
        b.SetMaximum();
        return b;
    }

    std::vector<int> ViewGetLayers() const override { return { LAYER_GP_OVERLAY }; }

    void ViewDraw( int /*aLayer*/, KIGFX::VIEW* aView ) const override
    {
        if( !m_enabled || !m_frame || !aView )
            return;
        FOOTPRINT* fp = m_frame->GetBoard() ? m_frame->GetBoard()->GetFirstFootprint() : nullptr;
        if( !fp )
            return;
        const auto pads = CollectFootprintPads( fp );
        if( pads.empty() )
            return;

        const auto metrics = library::ComputeFootprintMetrics( pads );
        KIGFX::GAL* gal = aView->GetGAL();
        if( !gal )
            return;

        const double minX = pcbIUScale.mmToIU( metrics.pad_bounds.min_x );
        const double maxX = pcbIUScale.mmToIU( metrics.pad_bounds.max_x );
        const double minY = pcbIUScale.mmToIU( metrics.pad_bounds.min_y );
        const double maxY = pcbIUScale.mmToIU( metrics.pad_bounds.max_y );
        const double topY = minY - pcbIUScale.mmToIU( 0.85 );

        gal->SetIsFill( false );
        gal->SetIsStroke( true );
        gal->SetLineWidth( pcbIUScale.mmToIU( 0.04 ) );
        gal->SetStrokeColor( KIGFX::COLOR4D( 0.22, 0.74, 0.97, 0.92 ) );

        gal->DrawLine( VECTOR2D( minX, topY ), VECTOR2D( maxX, topY ) );
        gal->DrawLine( VECTOR2D( minX, minY ), VECTOR2D( minX, topY ) );
        gal->DrawLine( VECTOR2D( maxX, minY ), VECTOR2D( maxX, topY ) );

        const double rightX = maxX + pcbIUScale.mmToIU( 0.85 );
        gal->DrawLine( VECTOR2D( rightX, minY ), VECTOR2D( rightX, maxY ) );
        gal->DrawLine( VECTOR2D( maxX, minY ), VECTOR2D( rightX, minY ) );
        gal->DrawLine( VECTOR2D( maxX, maxY ), VECTOR2D( rightX, maxY ) );

        gal->SetGlyphSize( VECTOR2D( pcbIUScale.mmToIU( 0.32 ), pcbIUScale.mmToIU( 0.32 ) ) );
        gal->SetHorizontalJustify( GR_TEXT_H_ALIGN_CENTER );
        gal->SetVerticalJustify( GR_TEXT_V_ALIGN_BOTTOM );

        auto fmtMm = []( double v ) -> wxString { return wxString::Format( "%.2fmm", v ); };

        gal->BitmapText( wxString::FromUTF8( "Z_X = " ) + fmtMm( metrics.outer_span_x_mm )
                             + wxString::FromUTF8( "  |  e = " ) + fmtMm( metrics.min_pitch_mm )
                             + wxString::FromUTF8( "  |  Bridge = " ) + fmtMm( metrics.min_mask_bridge_mm ),
                         VECTOR2D( 0.5 * ( minX + maxX ), topY - pcbIUScale.mmToIU( 0.18 ) ),
                         EDA_ANGLE( 0.0, DEGREES_T ) );

        if( metrics.inner_gap_x_mm > 0.0 )
        {
            gal->SetStrokeColor( KIGFX::COLOR4D( 0.20, 0.83, 0.60, 0.92 ) );
            gal->SetVerticalJustify( GR_TEXT_V_ALIGN_TOP );
            gal->BitmapText( wxString::FromUTF8( "G_X = " ) + fmtMm( metrics.inner_gap_x_mm )
                                 + wxString::FromUTF8( "  |  Z_Y = " ) + fmtMm( metrics.outer_span_y_mm ),
                             VECTOR2D( 0.5 * ( minX + maxX ), maxY + pcbIUScale.mmToIU( 0.35 ) ),
                             EDA_ANGLE( 0.0, DEGREES_T ) );
        }
    }

private:
    FOOTPRINT_EDIT_FRAME* m_frame   = nullptr;
    bool                  m_enabled = false;
};

// ============================================================================
// macOS Sequoia Dual-Row Workbench Header Bar Mounted Inside FOOTPRINT_EDIT_FRAME
// ============================================================================
class LixteenFpStudioBar final : public lixteen::studio_ui::LixteenSequoiaStudioBarBase
{
public:
    explicit LixteenFpStudioBar( FOOTPRINT_EDIT_FRAME* aFrame )
        : LixteenSequoiaStudioBarBase( aFrame ),
          m_frame( aFrame )
    {
        buildItems();
        StartStateSyncTimer( [this]() { syncLiveState(); }, 250 );
        ApplyTheme();
    }

    ~LixteenFpStudioBar() override
    {
        detachOverlay();
    }

    void RefreshLrcBadge()
    {
        RunLrcReport( false );
    }

    bool HandleCharHook( wxKeyEvent& aEvt )
    {
        if( wxWindow* focus = wxWindow::FindFocus() )
        {
            if( dynamic_cast<wxTextCtrl*>( focus ) )
                return false;
        }
        const int  kc    = aEvt.GetKeyCode();
        const bool ctrl  = aEvt.ControlDown();
        const bool shift = aEvt.ShiftDown();
        const bool alt   = aEvt.AltDown();

        if( !ctrl && !alt && !shift )
        {
            if( kc == 'A' || kc == 'a' ) { RunMultiSideArray(); return true; }
            if( kc == 'S' || kc == 's' ) { RunSilkscreenClip(); return true; }
            if( kc == 'C' || kc == 'c' ) { RunCourtyardAndFab(); return true; }
            if( kc == 'D' || kc == 'd' ) { ToggleDimensionsOverlay(); return true; }
            if( kc == 'Q' || kc == 'q' ) { ToggleUnitMmMil(); return true; }
            if( kc == 'G' || kc == 'g' ) { CycleGrid(); return true; }
            if( kc == 'P' || kc == 'p' )
            {
                if( auto* tm = m_frame->GetToolManager() ) { tm->RunAction( PCB_ACTIONS::placePad, true ); return true; }
            }
            if( kc == 'N' || kc == 'n' )
            {
                if( auto* tm = m_frame->GetToolManager() ) { tm->RunAction( PCB_ACTIONS::enumeratePads, true ); return true; }
            }
            if( kc == WXK_F9 ) { RunLrcReport( true ); return true; }
        }
        else if( shift && !ctrl && !alt )
        {
            if( kc == 'P' || kc == 'p' ) { RunPadstackManager(); return true; }
            if( kc == 'V' || kc == 'v' ) { RunEpStencilAndVias(); return true; }
            if( kc == 'O' || kc == 'o' ) { RunOriginSnap(); return true; }
        }
        else if( alt && !ctrl && !shift )
        {
            if( kc == 'H' || kc == 'h' ) { CycleDensity(); return true; }
        }
        else if( ctrl && shift && !alt )
        {
            if( kc == 'K' || kc == 'k' ) { RunCleanAll(); return true; }
            if( kc == 'P' || kc == 'p' )
            {
                if( auto* tm = m_frame->GetToolManager() ) { tm->RunAction( PCB_ACTIONS::padTable, true ); return true; }
            }
        }
        return false;
    }

    // ---- Dedicated One-Click Origin Actions (Center / Pin 1 / Interactive Pick / Custom XY) ----
    void SetOriginToPadCenter()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;
        const auto pads = CollectFootprintPads( fp );
        if( pads.empty() )
        {
            showBanner( wxString::FromUTF8( "当前封装没有焊盘，无法计算焊盘几何中心" ), wxICON_WARNING );
            return;
        }
        const auto m = library::ComputeFootprintMetrics( pads );
        const double cx = 0.5 * ( m.pad_bounds.min_x + m.pad_bounds.max_x );
        const double cy = 0.5 * ( m.pad_bounds.min_y + m.pad_bounds.max_y );
        if( std::hypot( cx, cy ) < 0.002 )
        {
            showBanner( wxString::FromUTF8( "封装原点已位于全部焊盘几何中心 (0, 0)" ) );
            return;
        }
        shiftFootprintOriginByMm( fp, -cx, -cy, wxString::FromUTF8( "设置封装原点为焊盘几何中心" ) );
        showBanner( wxString::Format(
            wxString::FromUTF8( "封装原点已设为全部焊盘几何中心（平移 ΔX=%.3f, ΔY=%.3f mm）" ), -cx, -cy ) );
    }

    void SetOriginToPin1()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp || fp->Pads().empty() )
        {
            showBanner( wxString::FromUTF8( "当前封装没有焊盘，无法定位 1 脚" ), wxICON_WARNING );
            return;
        }
        PAD* pin1 = nullptr;
        for( PAD* p : fp->Pads() )
        {
            if( p && p->GetNumber() == wxS( "1" ) ) { pin1 = p; break; }
        }
        if( !pin1 )
        {
            for( PAD* p : fp->Pads() )
            {
                if( p && p->GetNumber().Upper() == wxS( "A1" ) ) { pin1 = p; break; }
            }
        }
        if( !pin1 )
            pin1 = fp->Pads().front();
        if( !pin1 )
            return;

        const double px = pcbIUScale.IUTomm( pin1->GetPosition().x );
        const double py = pcbIUScale.IUTomm( pin1->GetPosition().y );
        const wxString pNum = pin1->GetNumber().IsEmpty() ? wxString::FromUTF8( "首脚" ) : pin1->GetNumber();
        if( std::hypot( px, py ) < 0.002 )
        {
            showBanner( wxString::Format( wxString::FromUTF8( "封装原点已位于 %s 脚焊盘中心" ), pNum ) );
            return;
        }
        shiftFootprintOriginByMm( fp, -px, -py, wxString::FromUTF8( "设置封装原点为 1 脚焊盘中心" ) );
        showBanner( wxString::Format(
            wxString::FromUTF8( "封装原点已设为焊盘 [%s] 中心（平移 ΔX=%.3f, ΔY=%.3f mm）" ), pNum, -px, -py ) );
    }

    void PromptCustomOriginXY()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;

        const auto pads = CollectFootprintPads( fp );
        double suggestX = 0.0, suggestY = 0.0;
        if( !pads.empty() )
        {
            const auto m = library::ComputeFootprintMetrics( pads );
            suggestX = 0.5 * ( m.pad_bounds.min_x + m.pad_bounds.max_x );
            suggestY = 0.5 * ( m.pad_bounds.min_y + m.pad_bounds.max_y );
        }

        wxDialog dlg( m_frame, wxID_ANY, wxString::FromUTF8( "自定义设置封装原点 (mm)" ),
                      wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE );
        auto* root = new wxBoxSizer( wxVERTICAL );

        auto* title = new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "输入目标新原点坐标（相对当前原点）" ) );
        LixteenSetWindowFontRole( title, LIXTEEN_FONT_ROLE::SECTION_TITLE );
        root->Add( title, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP( 14 ) );

        auto* hint = new wxStaticText( &dlg, wxID_ANY,
            wxString::Format( wxString::FromUTF8( "当前焊盘几何中心约 (%.3f, %.3f) mm；确定后会将该坐标设为新原点 (0, 0)。" ),
                              suggestX, suggestY ) );
        LixteenSetWindowFontRole( hint, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
        root->Add( hint, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP( 14 ) );

        auto* grid = new wxFlexGridSizer( 2, 2, dlg.FromDIP( 8 ), dlg.FromDIP( 10 ) );
        grid->AddGrowableCol( 1, 1 );

        auto* lblX = new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "新原点 X (mm):" ) );
        LixteenSetWindowFontRole( lblX, LIXTEEN_FONT_ROLE::BODY_PRIMARY );
        auto* txtX = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( "%.3f", suggestX ),
                                     wxDefaultPosition, wxSize( dlg.FromDIP( 180 ), -1 ) );
        auto* lblY = new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "新原点 Y (mm):" ) );
        LixteenSetWindowFontRole( lblY, LIXTEEN_FONT_ROLE::BODY_PRIMARY );
        auto* txtY = new wxTextCtrl( &dlg, wxID_ANY, wxString::Format( "%.3f", suggestY ),
                                     wxDefaultPosition, wxSize( dlg.FromDIP( 180 ), -1 ) );

        grid->Add( lblX, 0, wxALIGN_CENTER_VERTICAL );
        grid->Add( txtX, 1, wxEXPAND );
        grid->Add( lblY, 0, wxALIGN_CENTER_VERTICAL );
        grid->Add( txtY, 1, wxEXPAND );
        root->Add( grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP( 14 ) );

        auto* btnRow = new wxBoxSizer( wxHORIZONTAL );
        btnRow->AddStretchSpacer( 1 );
        auto* cancelBtn = new wxButton( &dlg, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
        auto* okBtn     = new wxButton( &dlg, wxID_OK, wxString::FromUTF8( "设为原点" ) );
        okBtn->SetDefault();
        btnRow->Add( cancelBtn, 0, wxRIGHT, dlg.FromDIP( 8 ) );
        btnRow->Add( okBtn, 0 );
        root->Add( btnRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP( 14 ) );

        dlg.SetSizerAndFit( root );
        LixteenApplyWindowChromeTheme( &dlg );
        LixteenApplyRecursiveDialogTheme( &dlg, true );
        LixteenApplyUiFontToWindowTree( &dlg );
        dlg.CentreOnParent();

        if( dlg.ShowModal() != wxID_OK )
            return;

        double targetX = 0.0, targetY = 0.0;
        if( !txtX->GetValue().ToDouble( &targetX ) || !txtY->GetValue().ToDouble( &targetY ) )
        {
            showBanner( wxString::FromUTF8( "坐标格式无效，请输入合法的毫米数值（例如 0.000）" ), wxICON_WARNING );
            return;
        }
        shiftFootprintOriginByMm( fp, -targetX, -targetY, wxString::FromUTF8( "自定义坐标设置封装原点" ) );
        showBanner( wxString::Format(
            wxString::FromUTF8( "已将原坐标 (%.3f, %.3f) mm 设为封装新原点 (0, 0)" ), targetX, targetY ) );
    }

    void RunMultiSideArray()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp || !LixteenHasFpArrayDialog() )
            return;

        PAD* masterPad = findSelectedPad();
        nlohmann::json in = nlohmann::json::object();
        if( masterPad )
        {
            in["master_w_mm"]     = pcbIUScale.IUTomm( masterPad->GetSize( F_Cu ).x );
            in["master_h_mm"]     = pcbIUScale.IUTomm( masterPad->GetSize( F_Cu ).y );
            in["master_drill_mm"] = pcbIUScale.IUTomm( std::max( masterPad->GetDrillSize().x, masterPad->GetDrillSize().y ) );
            in["roundrect_ratio"] = masterPad->GetRoundRectRadiusRatio( F_Cu );
            long n = 1;
            if( masterPad->GetNumber().ToLong( &n ) && n > 0 )
                in["start_number"] = static_cast<int>( n );
        }

        std::string outJson;
        if( !LixteenInvokeFpArrayDialog( m_frame, in.dump(), outJson ) )
            return;

        const nlohmann::json res = nlohmann::json::parse( outJson, nullptr, false );
        if( !res.is_object() || !res.value( "ok", false ) || !res.contains( "pads" ) )
            return;

        BOARD_COMMIT commit( m_frame );
        if( masterPad && res.value( "replace_selected_master", true ) )
            commit.Remove( masterPad );

        const double rrRatio = res.value( "roundrect_ratio", 0.25 );
        int          created = 0;

        for( const auto& jp : res["pads"] )
        {
            auto* pad = new PAD( fp );
            const bool   isRound = jp.value( "is_round", false );
            const bool   isEp    = jp.value( "is_ep", false );
            const double drillMm = jp.value( "drill_mm", 0.0 );
            const bool   isTht   = ( drillMm > 0.01 );

            pad->SetAttribute( isTht ? PAD_ATTRIB::PTH : PAD_ATTRIB::SMD );
            if( isTht )
            {
                pad->SetLayerSet( PAD::PTHMask() );
                pad->SetDrillSize( VECTOR2I( pcbIUScale.mmToIU( drillMm ), pcbIUScale.mmToIU( drillMm ) ) );
                pad->SetShape( PADSTACK::ALL_LAYERS, isRound ? PAD_SHAPE::CIRCLE : PAD_SHAPE::OVAL );
            }
            else
            {
                LSET smdMask = PAD::SMDMask();
                if( isEp && res.contains( "ep_paste_apertures" ) && !res["ep_paste_apertures"].empty() )
                    smdMask.reset( F_Paste );
                pad->SetLayerSet( smdMask );
                pad->SetShape( PADSTACK::ALL_LAYERS, isRound ? PAD_SHAPE::CIRCLE : PAD_SHAPE::ROUNDRECT );
                if( !isRound )
                    pad->SetRoundRectRadiusRatio( PADSTACK::ALL_LAYERS, isEp ? 0.05 : rrRatio );
            }

            pad->SetNumber( wxString::FromUTF8( jp.value( "number", std::string( "1" ) ) ) );
            pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( jp.value( "w_mm", 0.85 ) ),
                                                          pcbIUScale.mmToIU( jp.value( "h_mm", 0.28 ) ) ) );
            pad->SetPosition( VECTOR2I( pcbIUScale.mmToIU( jp.value( "x_mm", 0.0 ) ),
                                        pcbIUScale.mmToIU( jp.value( "y_mm", 0.0 ) ) ) );
            pad->SetLocalSolderMaskMargin( pcbIUScale.mmToIU( 0.05 ) );
            commit.Add( pad );
            ++created;
        }

        if( res.contains( "ep_paste_apertures" ) && res["ep_paste_apertures"].is_array() )
        {
            for( const auto& ap : res["ep_paste_apertures"] )
            {
                auto* pastePad = new PAD( fp );
                pastePad->SetAttribute( PAD_ATTRIB::SMD );
                LSET pasteOnly;
                pasteOnly.set( F_Paste );
                pastePad->SetLayerSet( pasteOnly );
                pastePad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::RECTANGLE );
                pastePad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( ap.value( "w_mm", 0.8 ) ),
                                                                   pcbIUScale.mmToIU( ap.value( "h_mm", 0.8 ) ) ) );
                pastePad->SetPosition( VECTOR2I( pcbIUScale.mmToIU( ap.value( "x_mm", 0.0 ) ),
                                                 pcbIUScale.mmToIU( ap.value( "y_mm", 0.0 ) ) ) );
                commit.Add( pastePad );
            }
        }

        if( res.contains( "ep_thermal_vias" ) && res["ep_thermal_vias"].is_array() )
        {
            for( const auto& tv : res["ep_thermal_vias"] )
            {
                auto* viaPad = new PAD( fp );
                viaPad->SetAttribute( PAD_ATTRIB::PTH );
                LSET viaMask = PAD::PTHMask();
                viaMask.reset( F_Paste );
                viaMask.reset( B_Paste );
                viaPad->SetLayerSet( viaMask );
                viaPad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::CIRCLE );
                viaPad->SetNumber( wxT( "EP" ) );
                const int dIU = pcbIUScale.mmToIU( tv.value( "drill_mm", 0.25 ) );
                const int pIU = pcbIUScale.mmToIU( tv.value( "pad_mm", 0.50 ) );
                viaPad->SetDrillSize( VECTOR2I( dIU, dIU ) );
                viaPad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pIU, pIU ) );
                viaPad->SetPosition( VECTOR2I( pcbIUScale.mmToIU( tv.value( "x_mm", 0.0 ) ),
                                               pcbIUScale.mmToIU( tv.value( "y_mm", 0.0 ) ) ) );
                commit.Add( viaPad );
            }
        }

        commit.Push( wxString::FromUTF8( "一焊盘智能多边阵列生成" ) );
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
        showBanner( wxString::Format( wxString::FromUTF8( "已一次生成 %d 个焊盘（支持 Ctrl+Z 单步撤销）" ), created ) );
    }

    void RunPadstackManager()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp || !LixteenHasFpPadstackDialog() )
            return;

        PAD* refPad = findSelectedPad();
        if( !refPad && !fp->Pads().empty() )
            refPad = fp->Pads().front();
        if( !refPad )
            return;

        const auto metrics = library::ComputeFootprintMetrics( CollectFootprintPads( fp ) );
        nlohmann::json in  = {
            { "w_mm", pcbIUScale.IUTomm( refPad->GetSize( F_Cu ).x ) },
            { "h_mm", pcbIUScale.IUTomm( refPad->GetSize( F_Cu ).y ) },
            { "mask_mm", refPad->GetLocalSolderMaskMargin().has_value()
                             ? pcbIUScale.IUTomm( refPad->GetLocalSolderMaskMargin().value() )
                             : 0.05 },
            { "pitch_mm", metrics.min_pitch_mm > 0.05 ? metrics.min_pitch_mm : 0.50 },
        };

        std::string outJson;
        if( !LixteenInvokeFpPadstackDialog( m_frame, in.dump(), outJson ) )
            return;

        const nlohmann::json res = nlohmann::json::parse( outJson, nullptr, false );
        if( !res.is_object() || !res.value( "ok", false ) )
            return;

        const int    scope   = res.value( "scope", 0 );
        const double wMm     = res.value( "w_mm", 0.28 );
        const double hMm     = res.value( "h_mm", 0.85 );
        const double drillMm = res.value( "drill_mm", 0.0 );
        const double maskMm  = res.value( "mask_mm", 0.05 );
        const double rr      = res.value( "roundrect_ratio", 0.25 );
        const bool   isCirc  = res.value( "is_circle", false );

        const VECTOR2I refSz = refPad->GetSize( F_Cu );

        BOARD_COMMIT commit( m_frame );
        int          updated = 0;

        for( PAD* pad : fp->Pads() )
        {
            if( !pad ) continue;
            bool match = false;
            if( scope == 2 )
            {
                match = ( pad == refPad ) || pad->IsSelected();
            }
            else if( scope == 0 )
            {
                const VECTOR2I s = pad->GetSize( F_Cu );
                const bool sameDirect  = std::abs( s.x - refSz.x ) < pcbIUScale.mmToIU( 0.04 )
                                      && std::abs( s.y - refSz.y ) < pcbIUScale.mmToIU( 0.04 );
                const bool sameSwapped = std::abs( s.x - refSz.y ) < pcbIUScale.mmToIU( 0.04 )
                                      && std::abs( s.y - refSz.x ) < pcbIUScale.mmToIU( 0.04 );
                match = sameDirect || sameSwapped;
            }
            else
            {
                const double area = pcbIUScale.IUTomm( pad->GetSize( F_Cu ).x ) * pcbIUScale.IUTomm( pad->GetSize( F_Cu ).y );
                match             = ( pad->GetLayerSet().test( F_Cu ) && area < 6.0 );
            }
            if( !match ) continue;

            commit.Modify( pad );
            const bool padWasSwapped = ( std::abs( pad->GetSize( F_Cu ).x - refSz.y ) < pcbIUScale.mmToIU( 0.04 )
                                         && std::abs( pad->GetSize( F_Cu ).y - refSz.x ) < pcbIUScale.mmToIU( 0.04 )
                                         && std::abs( refSz.x - refSz.y ) > pcbIUScale.mmToIU( 0.04 ) );
            pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( padWasSwapped ? hMm : wMm ),
                                                          pcbIUScale.mmToIU( padWasSwapped ? wMm : hMm ) ) );
            if( drillMm > 0.01 )
            {
                pad->SetAttribute( PAD_ATTRIB::PTH );
                pad->SetLayerSet( PAD::PTHMask() );
                const int dIU = pcbIUScale.mmToIU( drillMm );
                pad->SetDrillSize( VECTOR2I( dIU, dIU ) );
            }
            pad->SetShape( PADSTACK::ALL_LAYERS, isCirc ? PAD_SHAPE::CIRCLE : PAD_SHAPE::ROUNDRECT );
            if( !isCirc ) pad->SetRoundRectRadiusRatio( PADSTACK::ALL_LAYERS, rr );
            pad->SetLocalSolderMaskMargin( pcbIUScale.mmToIU( maskMm ) );
            ++updated;
        }

        commit.Push( wxString::FromUTF8( "应用命名焊盘栈联动更新" ) );
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
        showBanner( wxString::Format( wxString::FromUTF8( "焊盘栈已联动更新 %d 个同类焊盘" ), updated ) );
    }

    void RunSilkscreenClip()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;

        BOARD_COMMIT commit( m_frame );
        doSilkClipIntoCommit( fp, commit );
        commit.Push( wxString::FromUTF8( "一键丝印避让裁切与 1 脚补齐" ) );
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
        showBanner( wxString::FromUTF8( "丝印已避让焊盘 >=0.15mm、统一 0.10mm 细线并确认 1 脚标识" ) );
    }

    void RunCourtyardAndFab()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;

        BOARD_COMMIT commit( m_frame );
        doCourtyardFabIntoCommit( fp, commit );
        commit.Push( wxString::FromUTF8( "一键生成 Courtyard 占位框与 Fab 装配框" ) );
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
        showBanner( wxString::FromUTF8( "已生成标准 F.CrtYd 占位框与带 1 脚斜角的 F.Fab 装配框" ) );
    }

    void RunEpStencilAndVias()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;

        BOARD_COMMIT commit( m_frame );
        const int    count = doEpStencilIntoCommit( fp, commit );
        if( count <= 0 )
        {
            showBanner( wxString::FromUTF8( "当前封装未检测到中心大面积散热焊盘 (EP)" ), wxICON_WARNING );
            return;
        }
        commit.Push( wxString::FromUTF8( "EP 散热焊盘钢网分窗与散热过孔" ) );
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
        showBanner( wxString::Format( wxString::FromUTF8( "已生成 %d 个 EP 分窗钢网与散热过孔" ), count ) );
    }

    void ApplyDensityLevel( library::FootprintDensityLevel aTarget )
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp || aTarget == m_density )
            return;

        const auto prev = m_density;
        m_density = aTarget;

        double wf = 1.0, lf = 1.0, crtMm = 0.25;
        library::GetDensityScalingFactors( prev, m_density, wf, lf, crtMm );

        const auto info = CollectFootprintPads( fp );
        BOARD_COMMIT commit( m_frame );
        std::size_t  idx = 0;
        for( PAD* pad : fp->Pads() )
        {
            if( !pad || idx >= info.size() ) { ++idx; continue; }
            if( !info[idx].is_ep && !info[idx].is_tht && pad->GetLayerSet().test( F_Cu ) )
            {
                commit.Modify( pad );
                VECTOR2I sz = pad->GetSize( F_Cu );
                if( sz.x >= sz.y )
                {
                    sz.x = KiROUND( sz.x * lf );
                    sz.y = KiROUND( sz.y * wf );
                }
                else
                {
                    sz.x = KiROUND( sz.x * wf );
                    sz.y = KiROUND( sz.y * lf );
                }
                pad->SetSize( PADSTACK::ALL_LAYERS, sz );
            }
            ++idx;
        }
        doCourtyardFabIntoCommit( fp, commit );
        commit.Push( wxString::FromUTF8( "切换封装密度等级" ) );

        if( auto* it = FindItem( "density" ) )
        {
            it->label = wxString::FromUTF8(
                m_density == library::FootprintDensityLevel::HighDensity
                    ? "密度: HD"
                    : ( m_density == library::FootprintDensityLevel::HandSolder ? "密度: M" : "密度: N" ) );
            MarkDirty();
        }
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
    }

    void CycleDensity()
    {
        if( m_density == library::FootprintDensityLevel::Nominal )
            ApplyDensityLevel( library::FootprintDensityLevel::HighDensity );
        else if( m_density == library::FootprintDensityLevel::HighDensity )
            ApplyDensityLevel( library::FootprintDensityLevel::HandSolder );
        else
            ApplyDensityLevel( library::FootprintDensityLevel::Nominal );
    }

    void RunOriginSnap()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;

        BOARD_COMMIT commit( m_frame );
        if( doOriginSnapIntoCommit( fp, commit ) )
        {
            commit.Push( wxString::FromUTF8( "一键封装原点归位" ) );
            m_frame->GetCanvas()->ForceRefresh();
            RefreshLrcBadge();
            showBanner( wxString::FromUTF8( "封装原点已一键归位（SMD 焊盘质心 / THT 1 脚）" ) );
        }
    }

    void RunCleanAll()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;

        BOARD_COMMIT commit( m_frame );
        doOriginSnapIntoCommit( fp, commit );
        doSilkClipIntoCommit( fp, commit );
        doCourtyardFabIntoCommit( fp, commit );
        doEpStencilIntoCommit( fp, commit );

        const auto m = library::ComputeFootprintMetrics( CollectFootprintPads( fp ) );
        if( PCB_FIELD* ref = fp->GetField( FIELD_T::REFERENCE ) )
        {
            commit.Modify( ref );
            ref->SetTextSize( VECTOR2I( pcbIUScale.mmToIU( 0.80 ), pcbIUScale.mmToIU( 0.80 ) ) );
            ref->SetTextThickness( pcbIUScale.mmToIU( 0.12 ) );
            ref->SetPosition( VECTOR2I( 0, pcbIUScale.mmToIU( m.recommended_courtyard.min_y - 0.65 ) ) );
        }
        if( PCB_FIELD* val = fp->GetField( FIELD_T::VALUE ) )
        {
            commit.Modify( val );
            val->SetTextSize( VECTOR2I( pcbIUScale.mmToIU( 0.80 ), pcbIUScale.mmToIU( 0.80 ) ) );
            val->SetTextThickness( pcbIUScale.mmToIU( 0.12 ) );
            val->SetPosition( VECTOR2I( 0, pcbIUScale.mmToIU( m.recommended_courtyard.max_y + 0.65 ) ) );
        }

        commit.Push( wxString::FromUTF8( "一键全自动封装规范修复" ) );
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
        showBanner( wxString::FromUTF8( "已完成一键规范修复：原点 + 丝印裁切 + Courtyard/Fab + EP分窗 + 字体统一" ) );
    }

    void ToggleDimensionsOverlay()
    {
        if( !m_frame || !m_frame->GetCanvas() || !m_frame->GetCanvas()->GetView() )
            return;
        if( !m_dimOverlay )
        {
            m_dimOverlay = std::make_unique<LixteenFpDimOverlay>( m_frame );
            m_frame->GetCanvas()->GetView()->Add( m_dimOverlay.get() );
        }
        m_dimOverlay->SetEnabled( !m_dimOverlay->IsEnabled() );
        m_frame->GetCanvas()->GetView()->Update( m_dimOverlay.get(), KIGFX::GEOMETRY | KIGFX::APPEARANCE );
        m_frame->GetCanvas()->ForceRefresh();
        if( auto* it = FindItem( "dim_ruler" ) )
        {
            it->active = m_dimOverlay->IsEnabled();
            it->label  = wxString::FromUTF8( it->active ? "标尺: 开" : "标尺" );
            MarkDirty();
        }
    }

    void ToggleUnitMmMil()
    {
        if( auto* tm = m_frame->GetToolManager() )
        {
            const bool isMm = ( m_frame->GetUserUnits() == EDA_UNITS::MM );
            tm->RunAction( isMm ? ACTIONS::milsUnits : ACTIONS::millimetersUnits, true );
            syncLiveState();
        }
    }

    void SetGridMm( double aGridMm, int aIdx )
    {
        m_gridIdx = aIdx;
        if( m_frame && m_frame->GetCanvas() && m_frame->GetCanvas()->GetGAL() )
        {
            m_frame->GetCanvas()->GetGAL()->SetGridSize(
                VECTOR2D( pcbIUScale.mmToIU( aGridMm ), pcbIUScale.mmToIU( aGridMm ) ) );
            m_frame->GetCanvas()->ForceRefresh();
            if( auto* it = FindItem( "grid_sel" ) )
            {
                it->label = wxString::Format( wxString::FromUTF8( "%.2fmm" ), aGridMm );
                MarkDirty();
            }
            showBanner( wxString::Format( wxString::FromUTF8( "封装格点已切换至 %.2f mm" ), aGridMm ) );
        }
    }

    void CycleGrid()
    {
        static constexpr double kGridsMm[] = { 0.05, 0.10, 0.25, 0.50, 0.65, 1.27 };
        const int nextIdx = ( m_gridIdx + 1 ) % 6;
        SetGridMm( kGridsMm[nextIdx], nextIdx );
    }

    void RunLrcReport( bool aShowBanner )
    {
        using lixteen::studio_ui::StudioIcon;
        using lixteen::studio_ui::StudioItemStyle;

        auto* badge = FindItem( "lrc_badge" );
        FOOTPRINT* fp = getFootprint();
        if( !fp )
        {
            if( badge )
            {
                badge->label = wxString::FromUTF8( "LRC 体检" );
                badge->icon  = StudioIcon::ShieldOk;
                badge->style = StudioItemStyle::BadgeNeutral;
                MarkDirty();
            }
            return;
        }
        const auto pads = CollectFootprintPads( fp );
        double maxSilkW = 0.0;
        bool hasCrt = false, hasFab = false, hasPin1 = false;
        const auto silkSegs = CollectSilkSegments( fp, maxSilkW, hasCrt, hasFab, hasPin1 );

        bool hasEpPasteSegs = false;
        for( const PAD* p : fp->Pads() )
        {
            if( p && !p->GetLayerSet().test( F_Cu ) && p->GetLayerSet().test( F_Paste ) )
            {
                hasEpPasteSegs = true;
                break;
            }
        }

        library::FootprintStandardizeConfig cfg;
        cfg.density = m_density;
        const auto findings = library::RunFootprintStudioLrc(
            pads, silkSegs, hasCrt, hasFab, hasPin1, hasEpPasteSegs, maxSilkW, cfg );

        int errs = 0, warns = 0;
        wxString firstMsg;
        for( const auto& f : findings )
        {
            if( f.severity == library::StudioRuleFinding::Severity::Error )
            {
                ++errs;
                if( firstMsg.empty() ) firstMsg = wxString::FromUTF8( f.title + " — " + f.detail );
            }
            else if( f.severity == library::StudioRuleFinding::Severity::Warning )
            {
                ++warns;
                if( firstMsg.empty() ) firstMsg = wxString::FromUTF8( f.title + " — " + f.detail );
            }
        }

        if( badge )
        {
            if( errs == 0 && warns == 0 )
            {
                badge->label = wxString::FromUTF8( "LRC 通过" );
                badge->icon  = StudioIcon::ShieldOk;
                badge->style = StudioItemStyle::BadgeSuccess;
            }
            else if( errs > 0 )
            {
                badge->label = wxString::Format( wxString::FromUTF8( "LRC %d错/%d警" ), errs, warns );
                badge->icon  = StudioIcon::ShieldErr;
                badge->style = StudioItemStyle::BadgeError;
            }
            else
            {
                badge->label = wxString::Format( wxString::FromUTF8( "LRC %d警" ), warns );
                badge->icon  = StudioIcon::ShieldWarn;
                badge->style = StudioItemStyle::BadgeWarn;
            }
            MarkDirty();
        }
        if( aShowBanner )
        {
            if( errs == 0 && warns == 0 )
                showBanner( wxString::FromUTF8( "封装 LRC 10 项体检全部通过！" ) );
            else
                showBanner( wxString::Format( wxString::FromUTF8( "LRC 发现 %d 错误 / %d 警告：%s" ),
                                              errs, warns, firstMsg ),
                            errs > 0 ? wxICON_ERROR : wxICON_WARNING );
        }
    }

private:
    void runAction( const TOOL_ACTION& aAction )
    {
        if( m_frame && m_frame->GetToolManager() )
        {
            m_frame->GetToolManager()->RunAction( aAction, true );
            syncLiveState();
            if( m_frame->GetCanvas() && !m_frame->GetCanvas()->HasFocus() )
                m_frame->GetCanvas()->SetFocus();
        }
    }

    bool isClassicToolbarsShown() const
    {
        if( !m_frame ) return false;
        wxAuiManager& aui = m_frame->GetAuiManager();
        return aui.GetPane( "TopMainToolbar" ).IsShown()
               || aui.GetPane( "LeftToolbar" ).IsShown()
               || aui.GetPane( "RightToolbar" ).IsShown();
    }

    void setClassicToolbarsShown( bool aShow )
    {
        if( !m_frame ) return;
        wxAuiManager& aui = m_frame->GetAuiManager();
        aui.GetPane( "TopMainToolbar" ).Show( aShow );
        aui.GetPane( "LeftToolbar" ).Show( aShow );
        aui.GetPane( "RightToolbar" ).Show( aShow );
        aui.GetPane( "MsgPanel" ).Show( aShow );
        aui.Update();
    }

    static const char* layerShortName( PCB_LAYER_ID aLyr )
    {
        switch( aLyr )
        {
        case F_Cu:      return "F.Cu";
        case B_Cu:      return "B.Cu";
        case F_SilkS:   return "F.SilkS";
        case B_SilkS:   return "B.SilkS";
        case F_CrtYd:   return "F.CrtYd";
        case B_CrtYd:   return "B.CrtYd";
        case F_Fab:     return "F.Fab";
        case B_Fab:     return "B.Fab";
        case F_Mask:    return "F.Mask";
        case B_Mask:    return "B.Mask";
        case F_Paste:   return "F.Paste";
        case B_Paste:   return "B.Paste";
        case Edge_Cuts: return "Edge.Cuts";
        default:        return "F.SilkS";
        }
    }

    wxColour layerSwatchColour( PCB_LAYER_ID aLyr ) const
    {
        if( m_frame && m_frame->GetColorSettings() )
        {
            const KIGFX::COLOR4D c = m_frame->GetColorSettings()->GetColor( aLyr );
            return wxColour( static_cast<unsigned char>( std::clamp( c.r * 255.0, 0.0, 255.0 ) ),
                             static_cast<unsigned char>( std::clamp( c.g * 255.0, 0.0, 255.0 ) ),
                             static_cast<unsigned char>( std::clamp( c.b * 255.0, 0.0, 255.0 ) ) );
        }
        return wxColour( 220, 88, 82 );
    }

    void shiftFootprintOriginByMm( FOOTPRINT* aFp, double aDxMm, double aDyMm, const wxString& aCommitTitle )
    {
        if( !aFp || !m_frame ) return;
        BOARD_COMMIT commit( m_frame );
        const VECTOR2I delta( pcbIUScale.mmToIU( aDxMm ), pcbIUScale.mmToIU( aDyMm ) );
        for( PAD* p : aFp->Pads() )              { commit.Modify( p ); p->Move( delta ); }
        for( BOARD_ITEM* g : aFp->GraphicalItems() ) { commit.Modify( g ); g->Move( delta ); }
        for( PCB_FIELD* f : aFp->GetFields() )   { commit.Modify( f ); f->Move( delta ); }
        commit.Push( aCommitTitle );
        if( m_frame->GetCanvas() )
            m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
    }

    void buildItems()
    {
        using lixteen::studio_ui::StudioBarItem;
        using lixteen::studio_ui::StudioIcon;
        using lixteen::studio_ui::StudioItemStyle;

        auto makeBtn = []( const char* aId, const char* aLbl, const char* aTip,
                           StudioIcon aIco, StudioItemStyle aSt, bool aDrop,
                           std::function<void( const wxRect& )> aCb ) {
            StudioBarItem it;
            it.id          = aId;
            it.label       = wxString::FromUTF8( aLbl );
            it.tooltip     = wxString::FromUTF8( aTip );
            it.icon        = aIco;
            it.style       = aSt;
            it.hasDropdown = aDrop;
            it.onClick     = std::move( aCb );
            return it;
        };

        // ---- Row 1 Left: Core File / Edit / Properties / Layer / 3D / Update PCB ----
        m_row1Left.clear();
        m_row1Left.push_back( makeBtn( "new_fp", "新建", "新建空白封装或使用参数化封装生成向导",
            StudioIcon::Plus, StudioItemStyle::Plain, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "新建空白封装 (Ctrl+N)" ) );
                m.Append( 2, wxString::FromUTF8( "参数化封装生成向导..." ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( PCB_ACTIONS::newFootprint );
                    else if( e.GetId() == 2 ) runAction( PCB_ACTIONS::createFootprint );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row1Left.push_back( makeBtn( "save_fp", "保存", "保存当前封装修改 (Ctrl+S)",
            StudioIcon::Save, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::save ); } ) );
        m_row1Left.push_back( MakeSeparator() );
        m_row1Left.push_back( makeBtn( "undo", "撤销", "撤销上一步操作 (Ctrl+Z)",
            StudioIcon::Undo, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::undo ); } ) );
        m_row1Left.push_back( makeBtn( "redo", "重做", "重做操作 (Ctrl+Y)",
            StudioIcon::Redo, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::redo ); } ) );
        m_row1Left.push_back( makeBtn( "xform", "旋转/镜像", "旋转或翻转选中焊盘与图形",
            StudioIcon::Rotate, StudioItemStyle::Plain, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "逆时针旋转 90° (R)" ) );
                m.Append( 2, wxString::FromUTF8( "顺时针旋转 90°" ) );
                m.AppendSeparator();
                m.Append( 3, wxString::FromUTF8( "水平镜像" ) );
                m.Append( 4, wxString::FromUTF8( "垂直镜像" ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( PCB_ACTIONS::rotateCcw );
                    else if( e.GetId() == 2 ) runAction( PCB_ACTIONS::rotateCw );
                    else if( e.GetId() == 3 ) runAction( PCB_ACTIONS::mirrorH );
                    else if( e.GetId() == 4 ) runAction( PCB_ACTIONS::mirrorV );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row1Left.push_back( MakeSeparator() );
        m_row1Left.push_back( makeBtn( "fp_props", "封装属性", "编辑封装名称、描述、3D 模型与制造属性",
            StudioIcon::Props, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( PCB_ACTIONS::footprintProperties ); } ) );
        m_row1Left.push_back( makeBtn( "pad_table", "焊盘表", "以表格核对并批量编辑全部焊盘编号、尺寸与坐标 (Ctrl+Shift+P)",
            StudioIcon::Table, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( PCB_ACTIONS::padTable ); } ) );

        StudioBarItem lyrItem = makeBtn( "cur_layer", "F.SilkS", "切换当前绘图的 PCB 目标层",
            StudioIcon::None, StudioItemStyle::Capsule, true,
            [this]( const wxRect& r ) {
                static constexpr struct { PCB_LAYER_ID id; const char* lbl; } kLayers[] = {
                    { F_Cu,      "F.Cu（顶层铜皮）" },
                    { F_SilkS,   "F.SilkS（顶层丝印）" },
                    { F_CrtYd,   "F.CrtYd（顶层占位框）" },
                    { F_Fab,     "F.Fab（顶层装配图）" },
                    { F_Mask,    "F.Mask（顶层阻焊）" },
                    { F_Paste,   "F.Paste（顶层钢网）" },
                    { Edge_Cuts, "Edge.Cuts（板框 / 开槽）" },
                    { B_Cu,      "B.Cu（底层铜皮）" },
                    { B_SilkS,   "B.SilkS（底层丝印）" },
                    { B_CrtYd,   "B.CrtYd（底层占位框）" },
                    { B_Fab,     "B.Fab（底层装配图）" },
                };
                wxMenu m;
                const PCB_LAYER_ID cur = m_frame ? m_frame->GetActiveLayer() : F_SilkS;
                for( int i = 0; i < static_cast<int>( std::size( kLayers ) ); ++i )
                {
                    auto* mi = m.AppendCheckItem( 200 + i, wxString::FromUTF8( kLayers[i].lbl ) );
                    mi->Check( cur == kLayers[i].id );
                }
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    const int idx = e.GetId() - 200;
                    if( m_frame && idx >= 0 && idx < static_cast<int>( std::size( kLayers ) ) )
                    {
                        m_frame->SetActiveLayer( kLayers[idx].id );
                        syncLiveState();
                    }
                } );
                ShowThemedPopupMenu( m, r );
            } );
        lyrItem.hasSwatch   = true;
        lyrItem.swatchColor = layerSwatchColour( F_SilkS );
        m_row1Left.push_back( std::move( lyrItem ) );

        m_row1Left.push_back( makeBtn( "view_3d", "3D 预览", "在 3D 视图中检查当前封装与 3D 实体模型对齐 (Alt+3)",
            StudioIcon::Cube3D, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::show3DViewer ); } ) );
        m_row1Left.push_back( makeBtn( "save_to_pcb", "更新到 PCB", "将当前修改直接写回正在打开的 PCB 对应封装",
            StudioIcon::SendToCanvas, StudioItemStyle::AccentSoft, false,
            [this]( const wxRect& ) { runAction( PCB_ACTIONS::saveFpToBoard ); } ) );

        // ---- Row 1 Right: Fit / Units / Grid / Sidebar / LRC Pill ----
        m_row1Right.clear();
        m_row1Right.push_back( makeBtn( "fit", "适配", "居中适配封装至画布全屏 (Home)",
            StudioIcon::FitScreen, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::zoomFitScreen ); } ) );
        m_row1Right.push_back( makeBtn( "unit_toggle", "mm", "一键瞬切毫米 (mm) 与密耳 (mil) 单位 (快捷键 Q)",
            StudioIcon::Unit, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { ToggleUnitMmMil(); } ) );
        m_row1Right.push_back( makeBtn( "grid_sel", "0.50mm", "选择封装常用格点间距 (快捷键 G 循环)",
            StudioIcon::Grid, StudioItemStyle::Plain, true,
            [this]( const wxRect& r ) {
                static constexpr double kGridsMm[] = { 0.05, 0.10, 0.25, 0.50, 0.65, 1.27 };
                wxMenu m;
                for( int i = 0; i < 6; ++i )
                {
                    auto* mi = m.AppendCheckItem( 300 + i, wxString::Format( wxString::FromUTF8( "%.2f mm" ), kGridsMm[i] ) );
                    mi->Check( i == m_gridIdx );
                }
                m.AppendSeparator();
                auto* miVis = m.AppendCheckItem( 399, wxString::FromUTF8( "显示背景栅格" ) );
                miVis->Check( m_frame && m_frame->IsGridVisible() );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 399 )
                    {
                        runAction( ACTIONS::toggleGrid );
                        return;
                    }
                    const int idx = e.GetId() - 300;
                    if( idx >= 0 && idx < 6 )
                        SetGridMm( kGridsMm[idx], idx );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row1Right.push_back( makeBtn( "panels", "侧栏", "控制左侧封装库/外观图层、右侧属性与经典工具栏显示",
            StudioIcon::Sidebar, StudioItemStyle::Plain, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                wxAuiManager& aui = m_frame->GetAuiManager();
                auto* miLib  = m.AppendCheckItem( 1, wxString::FromUTF8( "封装库（左侧）" ) );
                auto* miLyr  = m.AppendCheckItem( 2, wxString::FromUTF8( "外观图层（左侧切换）" ) );
                auto* miProp = m.AppendCheckItem( 3, wxString::FromUTF8( "属性与筛选栏（右侧）" ) );
                m.AppendSeparator();
                auto* miCls  = m.AppendCheckItem( 4, wxString::FromUTF8( "显示经典工具栏与信息栏" ) );
                miLib->Check( m_frame->IsLibraryTreeShown() );
                miLyr->Check( aui.GetPane( "LixteenFpLeftDock" ).IsShown() && !m_frame->IsLibraryTreeShown() );
                miProp->Check( aui.GetPane( EDA_DRAW_FRAME::PropertiesPaneName() ).IsShown() );
                miCls->Check( isClassicToolbarsShown() );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( ACTIONS::showLibraryTree );
                    else if( e.GetId() == 2 ) runAction( PCB_ACTIONS::showLayersManager );
                    else if( e.GetId() == 3 ) runAction( ACTIONS::showProperties );
                    else if( e.GetId() == 4 ) setClassicToolbarsShown( !isClassicToolbarsShown() );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row1Right.push_back( makeBtn( "lrc_badge", "LRC 体检", "运行 10 项封装实时体检（阻焊桥 / 丝印 / 占位框 / 原点 / EP，快捷键 F9）",
            StudioIcon::ShieldOk, StudioItemStyle::BadgeSuccess, false,
            [this]( const wxRect& ) { RunLrcReport( true ); } ) );

        // ---- Row 2 Left: Explicit Basic Drawing Tools Tray ----
        m_row2Tools.clear();
        m_row2Tools.push_back( makeBtn( "tool_select", "选择", "选择并编辑焊盘、丝印、图形或文字 (Esc)",
            StudioIcon::Select, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( ACTIONS::selectionTool ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_pad", "焊盘", "放置贴片 SMD 或插件 PTH 焊盘 (快捷键 P)",
            StudioIcon::Pad, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( PCB_ACTIONS::placePad ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_line", "线段", "在当前图层绘制丝印 / 装配 / 占位线段",
            StudioIcon::Line, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( PCB_ACTIONS::drawLine ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_rect", "矩形", "绘制丝印外框、占位框或阻焊矩形",
            StudioIcon::Rect, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( PCB_ACTIONS::drawRectangle ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_arc", "圆/弧", "绘制圆、圆弧或贝塞尔曲线",
            StudioIcon::CircleArc, StudioItemStyle::ToolInTray, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "绘制圆" ) );
                m.Append( 2, wxString::FromUTF8( "绘制圆弧" ) );
                m.Append( 3, wxString::FromUTF8( "绘制贝塞尔曲线" ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( PCB_ACTIONS::drawCircle );
                    else if( e.GetId() == 2 ) runAction( PCB_ACTIONS::drawArc );
                    else if( e.GetId() == 3 ) runAction( PCB_ACTIONS::drawBezier );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Tools.push_back( makeBtn( "tool_poly", "区域", "绘制多边形图形或禁布/规则区域",
            StudioIcon::Polygon, StudioItemStyle::ToolInTray, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "绘制图形多边形" ) );
                m.Append( 2, wxString::FromUTF8( "绘制禁布 / 规则区域" ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( PCB_ACTIONS::drawPolygon );
                    else if( e.GetId() == 2 ) runAction( PCB_ACTIONS::drawRuleArea );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Tools.push_back( makeBtn( "tool_text", "文本/标注", "放置文字、文本框或工程尺寸标注",
            StudioIcon::Text, StudioItemStyle::ToolInTray, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "放置文本" ) );
                m.Append( 2, wxString::FromUTF8( "绘制文本框" ) );
                m.AppendSeparator();
                m.Append( 3, wxString::FromUTF8( "正交尺寸标注" ) );
                m.Append( 4, wxString::FromUTF8( "对齐尺寸标注" ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( PCB_ACTIONS::placeText );
                    else if( e.GetId() == 2 ) runAction( PCB_ACTIONS::drawTextBox );
                    else if( e.GetId() == 3 ) runAction( PCB_ACTIONS::drawOrthogonalDimension );
                    else if( e.GetId() == 4 ) runAction( PCB_ACTIONS::drawAlignedDimension );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Tools.push_back( makeBtn( "tool_delete", "删除", "交互删除画布中的焊盘、丝印或标注",
            StudioIcon::Delete, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( ACTIONS::deleteTool ); } ) );

        // ---- Row 2 Right: Studio Intelligent Chips + Dedicated ⌖ 原点 ▾ Menu ----
        m_row2Chips.clear();
        m_row2Chips.push_back( makeBtn( "pad_array", "一焊盘阵列", "选中 1 个母焊盘一次生成双排 SOP / 四边 QFN+EP / BGA / 单排阵列 (快捷键 A)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { RunMultiSideArray(); } ) );
        m_row2Chips.push_back( makeBtn( "padstack", "焊盘栈", "命名焊盘栈联动修改全封装同类焊盘并验算阻焊桥 (Shift+P)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { RunPadstackManager(); } ) );
        m_row2Chips.push_back( makeBtn( "silk_clip", "丝印裁切", "丝印自动避让焊盘 >=0.15mm + 统一 0.10mm 细线 + 补齐 1 脚圆点 (快捷键 S)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { RunSilkscreenClip(); } ) );
        m_row2Chips.push_back( makeBtn( "crt_fab", "占位+装配", "按当前密度余量一键生成 F.CrtYd 占位框与 1 脚斜角 F.Fab 装配框 (快捷键 C)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { RunCourtyardAndFab(); } ) );
        m_row2Chips.push_back( makeBtn( "ep_stencil", "EP分窗", "为中心散热焊盘自动生成 62% 钢网分窗与防漏锡散热过孔阵列 (Shift+V)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { RunEpStencilAndVias(); } ) );
        m_row2Chips.push_back( makeBtn( "density", "密度: N", "按 IPC-7351 切换当前封装的标准 N / 高密 HD / 手焊 M 尺寸 (Alt+H)",
            StudioIcon::None, StudioItemStyle::Capsule, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                auto* mN  = m.AppendCheckItem( 1, wxString::FromUTF8( "标准密度 N（IPC-7351B 通用推荐）" ) );
                auto* mHD = m.AppendCheckItem( 2, wxString::FromUTF8( "高密紧凑 HD（高密度板 / 窄间距）" ) );
                auto* mM  = m.AppendCheckItem( 3, wxString::FromUTF8( "手焊加长 M（便于手工焊接返修）" ) );
                mN->Check( m_density == library::FootprintDensityLevel::Nominal );
                mHD->Check( m_density == library::FootprintDensityLevel::HighDensity );
                mM->Check( m_density == library::FootprintDensityLevel::HandSolder );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) ApplyDensityLevel( library::FootprintDensityLevel::Nominal );
                    else if( e.GetId() == 2 ) ApplyDensityLevel( library::FootprintDensityLevel::HighDensity );
                    else if( e.GetId() == 3 ) ApplyDensityLevel( library::FootprintDensityLevel::HandSolder );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Chips.push_back( makeBtn( "origin_menu", "原点", "一键设置封装原点：焊盘几何中心 / 1 脚焊盘中心 / 画布点选 / 自定义 X,Y 坐标 (Shift+O)",
            StudioIcon::Anchor, StudioItemStyle::Capsule, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "设为全部焊盘几何中心（推荐 SMD / QFN / BGA）" ) );
                m.Append( 2, wxString::FromUTF8( "设为 1 脚焊盘中心（推荐 THT / 连接器）" ) );
                m.AppendSeparator();
                m.Append( 3, wxString::FromUTF8( "自定义原点：在画布点击拾取位置" ) );
                m.Append( 4, wxString::FromUTF8( "自定义原点：输入精确 X / Y 坐标..." ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) SetOriginToPadCenter();
                    else if( e.GetId() == 2 ) SetOriginToPin1();
                    else if( e.GetId() == 3 ) runAction( PCB_ACTIONS::setAnchor );
                    else if( e.GetId() == 4 ) PromptCustomOriginXY();
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Chips.push_back( makeBtn( "clean_all", "一键规范", "一次执行原点归位 + 丝印避让裁切 + 占位/装配框 + EP分窗 + 字体规范 (Ctrl+Shift+K)",
            StudioIcon::Sparkle, StudioItemStyle::AccentSoft, false,
            [this]( const wxRect& ) { RunCleanAll(); } ) );
        m_row2Chips.push_back( makeBtn( "dim_ruler", "标尺", "在画布实时叠加外跨距 Z / 内距 G / 间距 e / 阻焊桥尺寸标尺 (快捷键 D)",
            StudioIcon::Ruler, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { ToggleDimensionsOverlay(); } ) );
    }

    void syncLiveState()
    {
        if( !m_frame ) return;
        bool changed = false;

        auto setActive = [&]( const char* aId, bool aAct ) {
            if( auto* it = FindItem( aId ) )
            {
                if( it->active != aAct ) { it->active = aAct; changed = true; }
            }
        };

        const bool isPad  = m_frame->IsCurrentTool( PCB_ACTIONS::placePad );
        const bool isLine = m_frame->IsCurrentTool( PCB_ACTIONS::drawLine );
        const bool isRect = m_frame->IsCurrentTool( PCB_ACTIONS::drawRectangle );
        const bool isArc  = m_frame->IsCurrentTool( PCB_ACTIONS::drawCircle )
                            || m_frame->IsCurrentTool( PCB_ACTIONS::drawArc )
                            || m_frame->IsCurrentTool( PCB_ACTIONS::drawBezier );
        const bool isPoly = m_frame->IsCurrentTool( PCB_ACTIONS::drawPolygon )
                            || m_frame->IsCurrentTool( PCB_ACTIONS::drawRuleArea );
        const bool isText = m_frame->IsCurrentTool( PCB_ACTIONS::placeText )
                            || m_frame->IsCurrentTool( PCB_ACTIONS::drawTextBox )
                            || m_frame->IsCurrentTool( PCB_ACTIONS::drawOrthogonalDimension )
                            || m_frame->IsCurrentTool( PCB_ACTIONS::drawAlignedDimension );
        const bool isDel  = m_frame->IsCurrentTool( ACTIONS::deleteTool );
        const bool isSel  = !( isPad || isLine || isRect || isArc || isPoly || isText || isDel );

        setActive( "tool_select", isSel );
        setActive( "tool_pad", isPad );
        setActive( "tool_line", isLine );
        setActive( "tool_rect", isRect );
        setActive( "tool_arc", isArc );
        setActive( "tool_poly", isPoly );
        setActive( "tool_text", isText );
        setActive( "tool_delete", isDel );
        setActive( "origin_menu", m_frame->IsCurrentTool( PCB_ACTIONS::setAnchor ) );

        if( auto* lyrIt = FindItem( "cur_layer" ) )
        {
            const PCB_LAYER_ID cur = m_frame->GetActiveLayer();
            const wxString wantLbl = wxString::FromUTF8( layerShortName( cur ) );
            const wxColour wantCol = layerSwatchColour( cur );
            if( lyrIt->label != wantLbl || lyrIt->swatchColor != wantCol )
            {
                lyrIt->label       = wantLbl;
                lyrIt->swatchColor = wantCol;
                changed            = true;
            }
        }

        if( auto* uIt = FindItem( "unit_toggle" ) )
        {
            const wxString wantU = ( m_frame->GetUserUnits() == EDA_UNITS::MM ) ? wxS( "mm" ) : wxS( "mil" );
            if( uIt->label != wantU )
            {
                uIt->label = wantU;
                changed    = true;
            }
        }

        if( changed )
            MarkDirty();
    }

    FOOTPRINT* getFootprint() const
    {
        return ( m_frame && m_frame->GetBoard() ) ? m_frame->GetBoard()->GetFirstFootprint() : nullptr;
    }

    PAD* findSelectedPad() const
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return nullptr;
        for( PAD* pad : fp->Pads() )
        {
            if( pad && pad->IsSelected() )
                return pad;
        }
        return nullptr;
    }

    void detachOverlay()
    {
        if( m_dimOverlay && m_frame && m_frame->GetCanvas() && m_frame->GetCanvas()->GetView() )
        {
            m_frame->GetCanvas()->GetView()->Remove( m_dimOverlay.get() );
        }
        m_dimOverlay.reset();
    }

    void showBanner( const wxString& aMsg, int aFlags = wxICON_INFORMATION )
    {
        if( m_frame && m_frame->GetInfoBar() )
            m_frame->GetInfoBar()->ShowMessage( aMsg, aFlags );
    }

    bool doOriginSnapIntoCommit( FOOTPRINT* aFp, BOARD_COMMIT& aCommit )
    {
        const auto pads = CollectFootprintPads( aFp );
        if( pads.empty() ) return false;
        double dxMm = 0.0, dyMm = 0.0;
        library::ComputeRecommendedOriginShift( pads, library::OriginPolicy::SmdCenterThtPin1, dxMm, dyMm );
        if( std::hypot( dxMm, dyMm ) < 0.005 ) return false;

        const VECTOR2I delta( pcbIUScale.mmToIU( dxMm ), pcbIUScale.mmToIU( dyMm ) );
        for( PAD* p : aFp->Pads() ) { aCommit.Modify( p ); p->Move( delta ); }
        for( BOARD_ITEM* g : aFp->GraphicalItems() ) { aCommit.Modify( g ); g->Move( delta ); }
        for( PCB_FIELD* f : aFp->GetFields() ) { aCommit.Modify( f ); f->Move( delta ); }
        return true;
    }

    void doSilkClipIntoCommit( FOOTPRINT* aFp, BOARD_COMMIT& aCommit )
    {
        const auto pads = CollectFootprintPads( aFp );
        double maxSilkW = 0.0;
        bool hasCrt = false, hasFab = false, hasPin1 = false;
        const auto rawSegs = CollectSilkSegments( aFp, maxSilkW, hasCrt, hasFab, hasPin1 );

        std::vector<BOARD_ITEM*> toRemove;
        for( BOARD_ITEM* item : aFp->GraphicalItems() )
        {
            if( item && item->Type() == PCB_SHAPE_T )
            {
                auto* sh = static_cast<PCB_SHAPE*>( item );
                if( sh->GetLayer() == F_SilkS
                    && ( sh->GetShape() == SHAPE_T::SEGMENT || sh->GetShape() == SHAPE_T::RECTANGLE ) )
                {
                    toRemove.push_back( item );
                }
            }
        }
        for( BOARD_ITEM* rm : toRemove )
            aCommit.Remove( rm );

        std::vector<library::Segment2D> sourceSegs = rawSegs;
        if( sourceSegs.empty() && !pads.empty() )
        {
            const auto m = library::ComputeFootprintMetrics( pads );
            const double x0 = m.pad_bounds.min_x - 0.18, y0 = m.pad_bounds.min_y - 0.18;
            const double x1 = m.pad_bounds.max_x + 0.18, y1 = m.pad_bounds.max_y + 0.18;
            sourceSegs = { { x0, y0, x1, y0 }, { x1, y0, x1, y1 }, { x1, y1, x0, y1 }, { x0, y1, x0, y0 } };
        }

        const auto clipped = library::ClipSilkSegmentsAgainstPads( sourceSegs, pads, 0.15, 0.12 );
        for( const auto& s : clipped )
        {
            auto* sh = new PCB_SHAPE( aFp, SHAPE_T::SEGMENT );
            sh->SetLayer( F_SilkS );
            sh->SetWidth( pcbIUScale.mmToIU( 0.10 ) );
            sh->SetStart( VECTOR2I( pcbIUScale.mmToIU( s.x0 ), pcbIUScale.mmToIU( s.y0 ) ) );
            sh->SetEnd( VECTOR2I( pcbIUScale.mmToIU( s.x1 ), pcbIUScale.mmToIU( s.y1 ) ) );
            aCommit.Add( sh );
        }

        if( !hasPin1 && pads.size() >= 3 )
        {
            const auto m = library::ComputeFootprintMetrics( pads );
            auto* dot = new PCB_SHAPE( aFp, SHAPE_T::CIRCLE );
            dot->SetLayer( F_SilkS );
            dot->SetWidth( pcbIUScale.mmToIU( 0.10 ) );
            dot->SetFilled( true );
            const double dx = ( m.pin1_x_mm <= m.centroid_x_mm ) ? -0.45 : 0.45;
            const double dy = ( m.pin1_y_mm <= m.centroid_y_mm ) ? -0.45 : 0.45;
            const VECTOR2I ctr( pcbIUScale.mmToIU( m.pad_bounds.min_x + dx * 0.65 ),
                                pcbIUScale.mmToIU( m.pin1_y_mm + dy * 0.35 ) );
            dot->SetCenter( ctr );
            dot->SetEnd( ctr + VECTOR2I( pcbIUScale.mmToIU( 0.14 ), 0 ) );
            aCommit.Add( dot );
        }
    }

    void doCourtyardFabIntoCommit( FOOTPRINT* aFp, BOARD_COMMIT& aCommit )
    {
        const auto pads = CollectFootprintPads( aFp );
        if( pads.empty() ) return;

        std::vector<BOARD_ITEM*> toRemove;
        for( BOARD_ITEM* item : aFp->GraphicalItems() )
        {
            if( item && item->Type() == PCB_SHAPE_T )
            {
                const PCB_LAYER_ID lyr = static_cast<PCB_SHAPE*>( item )->GetLayer();
                if( lyr == F_CrtYd || lyr == F_Fab )
                    toRemove.push_back( item );
            }
        }
        for( BOARD_ITEM* rm : toRemove )
            aCommit.Remove( rm );

        library::FootprintStandardizeConfig cfg;
        cfg.density  = m_density;
        const auto m = library::ComputeFootprintMetrics( pads, cfg );

        auto* crt = new PCB_SHAPE( aFp, SHAPE_T::RECTANGLE );
        crt->SetLayer( F_CrtYd );
        crt->SetWidth( pcbIUScale.mmToIU( 0.05 ) );
        crt->SetStart( VECTOR2I( pcbIUScale.mmToIU( m.recommended_courtyard.min_x ),
                                 pcbIUScale.mmToIU( m.recommended_courtyard.min_y ) ) );
        crt->SetEnd( VECTOR2I( pcbIUScale.mmToIU( m.recommended_courtyard.max_x ),
                               pcbIUScale.mmToIU( m.recommended_courtyard.max_y ) ) );
        aCommit.Add( crt );

        const double x0 = m.recommended_fab.min_x, y0 = m.recommended_fab.min_y;
        const double x1 = m.recommended_fab.max_x, y1 = m.recommended_fab.max_y;
        const double bev = std::min( 0.50, std::min( x1 - x0, y1 - y0 ) * 0.20 );
        const std::vector<library::Segment2D> fabSegs = {
            { x0 + bev, y0, x1, y0 },
            { x1, y0, x1, y1 },
            { x1, y1, x0, y1 },
            { x0, y1, x0, y0 + bev },
            { x0, y0 + bev, x0 + bev, y0 },
        };
        for( const auto& s : fabSegs )
        {
            auto* sh = new PCB_SHAPE( aFp, SHAPE_T::SEGMENT );
            sh->SetLayer( F_Fab );
            sh->SetWidth( pcbIUScale.mmToIU( 0.10 ) );
            sh->SetStart( VECTOR2I( pcbIUScale.mmToIU( s.x0 ), pcbIUScale.mmToIU( s.y0 ) ) );
            sh->SetEnd( VECTOR2I( pcbIUScale.mmToIU( s.x1 ), pcbIUScale.mmToIU( s.y1 ) ) );
            aCommit.Add( sh );
        }
    }

    int doEpStencilIntoCommit( FOOTPRINT* aFp, BOARD_COMMIT& aCommit )
    {
        const auto info = CollectFootprintPads( aFp );
        PAD* epPad = nullptr;
        std::size_t idx = 0;
        for( PAD* p : aFp->Pads() )
        {
            if( idx < info.size() && info[idx].is_ep )
            {
                epPad = p;
                break;
            }
            ++idx;
        }
        if( !epPad ) return 0;

        std::vector<PAD*> oldPaste;
        for( PAD* p : aFp->Pads() )
        {
            if( p && !p->GetLayerSet().test( F_Cu ) && p->GetLayerSet().test( F_Paste ) )
                oldPaste.push_back( p );
        }
        for( PAD* p : oldPaste )
            aCommit.Remove( p );

        aCommit.Modify( epPad );
        LSET epMask = epPad->GetLayerSet();
        epMask.reset( F_Paste );
        epPad->SetLayerSet( epMask );

        const double epW  = pcbIUScale.IUTomm( epPad->GetSize( F_Cu ).x );
        const double epH  = pcbIUScale.IUTomm( epPad->GetSize( F_Cu ).y );
        const auto   plan = library::GenerateEpStencilAndVias( epW, epH, 0.62, true );
        const VECTOR2I epCenter = epPad->GetPosition();

        int added = 0;
        for( const auto& ap : plan.paste_apertures )
        {
            auto* paste = new PAD( aFp );
            paste->SetAttribute( PAD_ATTRIB::SMD );
            LSET pOnly;
            pOnly.set( F_Paste );
            paste->SetLayerSet( pOnly );
            paste->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::RECTANGLE );
            paste->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( ap.w_mm ), pcbIUScale.mmToIU( ap.h_mm ) ) );
            paste->SetPosition( epCenter + VECTOR2I( pcbIUScale.mmToIU( ap.x_mm ), pcbIUScale.mmToIU( ap.y_mm ) ) );
            aCommit.Add( paste );
            ++added;
        }
        for( const auto& v : plan.thermal_vias )
        {
            auto* via = new PAD( aFp );
            via->SetAttribute( PAD_ATTRIB::PTH );
            LSET vMask = PAD::PTHMask();
            vMask.reset( F_Paste );
            vMask.reset( B_Paste );
            via->SetLayerSet( vMask );
            via->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::CIRCLE );
            via->SetNumber( epPad->GetNumber() );
            const int dIU = pcbIUScale.mmToIU( v.drill_mm );
            const int pIU = pcbIUScale.mmToIU( v.pad_mm );
            via->SetDrillSize( VECTOR2I( dIU, dIU ) );
            via->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pIU, pIU ) );
            via->SetPosition( epCenter + VECTOR2I( pcbIUScale.mmToIU( v.x_mm ), pcbIUScale.mmToIU( v.y_mm ) ) );
            aCommit.Add( via );
            ++added;
        }
        return added;
    }

    FOOTPRINT_EDIT_FRAME*                 m_frame      = nullptr;
    library::FootprintDensityLevel        m_density    = library::FootprintDensityLevel::Nominal;
    int                                   m_gridIdx    = 3;  // 0.50mm default matching Footprint Editor
    std::unique_ptr<LixteenFpDimOverlay>  m_dimOverlay;
};

}  // namespace lixteen::fp_studio
