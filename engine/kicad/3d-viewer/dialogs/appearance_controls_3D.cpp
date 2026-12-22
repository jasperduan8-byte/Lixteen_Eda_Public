/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2023 CERN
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

#include <../3d_rendering/opengl/render_3d_opengl.h> // Must be included before any GL header

#include <dialogs/appearance_controls_3D.h>

#include <bitmaps.h>
#include <settings/color_settings.h>
#include <confirm.h>
#include <pgm_base.h>
#include <lixteen_theme_bridge.h>
#include <dpi_scaling_common.h>
#include <eda_list_dialog.h>
#include <pcb_display_options.h>
#include <eda_3d_viewer_frame.h>
#include <pcbnew_settings.h>
#include <project.h>
#include <board.h>
#include <board_design_settings.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/eda_3d_actions.h>
#include <widgets/bitmap_toggle.h>
#include <widgets/color_swatch.h>
#include <widgets/wx_infobar.h>
#include <widgets/grid_bitmap_toggle.h>
#include <dialogs/eda_view_switcher.h>
#include <wx/bmpbuttn.h>
#include <wx/sizer.h>
#include <wx/textdlg.h>
#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/slider.h>

#include <algorithm>
#include <cmath>
#include <functional>

namespace
{
struct LixteenColorItem
{
    const char* nameUtf8;
    COLOR4D     color;
};

struct LixteenBoardFinishPreset
{
    const char* shortLabelUtf8;
    const char* menuLabelUtf8;
    COLOR4D     mask;
    COLOR4D     silk;
    COLOR4D     board;
    bool        useDarkSilkByDefault;
};

struct LixteenBgPreset
{
    const char* shortLabelUtf8;
    const char* menuLabelUtf8;
    COLOR4D     top;
    COLOR4D     bot;
};

static const LixteenBoardFinishPreset kBoardFinishPresets[] = {
    { "经典绿", "经典绿油（白丝印）",   COLOR4D( 0.05, 0.24, 0.14, 0.86 ), COLOR4D( 0.95, 0.96, 0.97, 1.0 ), COLOR4D( 0.34, 0.36, 0.24, 0.92 ), false },
    { "哑黑油", "哑黑油（白丝印）",     COLOR4D( 0.11, 0.12, 0.14, 0.95 ), COLOR4D( 0.95, 0.96, 0.98, 1.0 ), COLOR4D( 0.14, 0.15, 0.17, 0.96 ), false },
    { "红油",   "红油（白丝印）",       COLOR4D( 0.62, 0.08, 0.11, 0.86 ), COLOR4D( 0.96, 0.96, 0.97, 1.0 ), COLOR4D( 0.36, 0.33, 0.24, 0.92 ), false },
    { "白油",   "白油（黑丝印）",       COLOR4D( 0.94, 0.95, 0.97, 0.96 ), COLOR4D( 0.12, 0.13, 0.16, 1.0 ), COLOR4D( 0.72, 0.72, 0.68, 0.94 ), true  },
    { "蓝油",   "蓝油（白丝印）",       COLOR4D( 0.05, 0.23, 0.54, 0.86 ), COLOR4D( 0.95, 0.96, 0.98, 1.0 ), COLOR4D( 0.30, 0.34, 0.28, 0.92 ), false },
    { "黄油",   "黄油（黑丝印）",       COLOR4D( 0.78, 0.60, 0.06, 0.88 ), COLOR4D( 0.12, 0.13, 0.16, 1.0 ), COLOR4D( 0.42, 0.38, 0.22, 0.92 ), true  },
    { "紫油",   "紫油（白丝印）",       COLOR4D( 0.28, 0.11, 0.44, 0.86 ), COLOR4D( 0.95, 0.96, 0.98, 1.0 ), COLOR4D( 0.30, 0.27, 0.29, 0.92 ), false },
    { "亮黑油", "亮黑油（白丝印）",     COLOR4D( 0.05, 0.06, 0.07, 0.88 ), COLOR4D( 0.95, 0.96, 0.98, 1.0 ), COLOR4D( 0.14, 0.15, 0.17, 0.95 ), false },
    { "浅绿油", "浅绿油（白丝印）",     COLOR4D( 0.22, 0.52, 0.16, 0.86 ), COLOR4D( 0.96, 0.97, 0.98, 1.0 ), COLOR4D( 0.38, 0.42, 0.26, 0.92 ), false },
};

static const LixteenBgPreset kBgPresets[] = {
    { "浅灰", "浅灰渐变（默认）", COLOR4D( 0.93, 0.95, 0.97, 1.0 ), COLOR4D( 0.78, 0.82, 0.88, 1.0 ) },
    { "纯白", "纯白摄影棚",       COLOR4D( 1.00, 1.00, 1.00, 1.0 ), COLOR4D( 1.00, 1.00, 1.00, 1.0 ) },
    { "暗黑", "工程暗黑",         COLOR4D( 0.15, 0.17, 0.21, 1.0 ), COLOR4D( 0.07, 0.08, 0.11, 1.0 ) },
    { "护眼", "护眼浅绿",         COLOR4D( 0.91, 0.95, 0.91, 1.0 ), COLOR4D( 0.81, 0.88, 0.82, 1.0 ) },
};

static const LixteenColorItem kSilkPresets[] = {
    { "经典纯白", COLOR4D( 0.95, 0.96, 0.97, 1.0 ) },
    { "哑光炭黑", COLOR4D( 0.12, 0.13, 0.16, 1.0 ) },
    { "亮黄丝印", COLOR4D( 0.89, 0.77, 0.10, 1.0 ) },
    { "浅灰银",   COLOR4D( 0.75, 0.78, 0.82, 1.0 ) },
    { "警示红",   COLOR4D( 0.78, 0.16, 0.16, 1.0 ) },
};

static const LixteenColorItem kSubstratePresets[] = {
    { "经典 FR-4 绿棕", COLOR4D( 0.34, 0.36, 0.24, 0.92 ) },
    { "哑黑深芯",       COLOR4D( 0.14, 0.15, 0.17, 0.96 ) },
    { "浅黄 FR-4",      COLOR4D( 0.54, 0.52, 0.33, 0.90 ) },
    { "铝基板银灰",     COLOR4D( 0.79, 0.81, 0.84, 1.00 ) },
    { "罗杰斯瓷白",     COLOR4D( 0.94, 0.94, 0.92, 0.94 ) },
    { "聚酰亚胺琥珀",   COLOR4D( 0.78, 0.49, 0.04, 0.78 ) },
};

static const LixteenColorItem kCopperPresets[] = {
    { "化学沉金 (ENIG)",    COLOR4D( 0.83, 0.68, 0.22, 1.0 ) },
    { "无铅喷锡 (HASL 银)", COLOR4D( 0.77, 0.79, 0.82, 1.0 ) },
    { "裸铜赤金",           COLOR4D( 0.72, 0.45, 0.20, 1.0 ) },
    { "沉银亮白",           COLOR4D( 0.86, 0.88, 0.90, 1.0 ) },
};

static const LixteenColorItem kPastePresets[] = {
    { "标准灰银", COLOR4D( 0.56, 0.58, 0.62, 1.0 ) },
    { "亮锡银",   COLOR4D( 0.79, 0.81, 0.84, 1.0 ) },
    { "深灰",     COLOR4D( 0.37, 0.39, 0.42, 1.0 ) },
};

static const LixteenColorItem kBgSinglePresets[] = {
    { "纯白",     COLOR4D( 1.00, 1.00, 1.00, 1.0 ) },
    { "浅灰蓝",   COLOR4D( 0.93, 0.95, 0.97, 1.0 ) },
    { "柔和银灰", COLOR4D( 0.78, 0.82, 0.88, 1.0 ) },
    { "护眼浅绿", COLOR4D( 0.86, 0.92, 0.87, 1.0 ) },
    { "工程深灰", COLOR4D( 0.15, 0.17, 0.21, 1.0 ) },
    { "午夜纯黑", COLOR4D( 0.06, 0.07, 0.09, 1.0 ) },
};

static bool approxColorMatch( const COLOR4D& aA, const COLOR4D& aB, double aTol = 0.045 )
{
    return std::abs( aA.r - aB.r ) <= aTol && std::abs( aA.g - aB.g ) <= aTol
           && std::abs( aA.b - aB.b ) <= aTol;
}

static wxBitmap makeMenuColorIcon( const COLOR4D& aTopColor, const COLOR4D& aBotColor,
                                   bool aGradient, double aScale )
{
    const int sz = std::max( 14, static_cast<int>( std::lround( 14.0 * aScale ) ) );
    wxBitmap  bmp( sz, sz, 32 );
    wxMemoryDC dc;
    dc.SelectObject( bmp );
    dc.SetBrush( wxBrush( wxColour( 255, 255, 255 ) ) );
    dc.SetPen( *wxTRANSPARENT_PEN );
    dc.DrawRectangle( 0, 0, sz, sz );

    const wxColour cTop = aTopColor.ToColour();
    const wxColour cBot = aBotColor.ToColour();

    if( aGradient )
    {
        for( int y = 1; y < sz - 1; ++y )
        {
            const double t = ( sz > 3 ) ? static_cast<double>( y - 1 ) / static_cast<double>( sz - 3 ) : 0.0;
            const unsigned char r = static_cast<unsigned char>( cTop.Red() + ( cBot.Red() - cTop.Red() ) * t );
            const unsigned char g = static_cast<unsigned char>( cTop.Green() + ( cBot.Green() - cTop.Green() ) * t );
            const unsigned char b = static_cast<unsigned char>( cTop.Blue() + ( cBot.Blue() - cTop.Blue() ) * t );
            dc.SetPen( wxPen( wxColour( r, g, b ), 1 ) );
            dc.DrawLine( 1, y, sz - 2, y );
        }
    }
    else
    {
        dc.SetBrush( wxBrush( cTop ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 1, 1, sz - 2, sz - 2 );
    }

    dc.SetBrush( *wxTRANSPARENT_BRUSH );
    dc.SetPen( wxPen( wxColour( 140, 148, 160 ), 1 ) );
    dc.DrawRectangle( 0, 0, sz, sz );
    dc.SelectObject( wxNullBitmap );
    return bmp;
}

class Lixteen3DPresetGrid : public wxPanel
{
public:
    struct Chip
    {
        wxString label;
        wxColour dotTop;
        wxColour dotBot;
        bool     gradient = false;
        wxString tooltip;
    };

    Lixteen3DPresetGrid( wxWindow* aParent, int aCols, std::vector<Chip> aChips,
                         std::function<void( int )> aOnClick ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE ),
            m_cols( std::max( 1, aCols ) ),
            m_chips( std::move( aChips ) ),
            m_onClick( std::move( aOnClick ) )
    {
        SetName( wxS( "LixteenPresetGrid" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        const int rows   = ( static_cast<int>( m_chips.size() ) + m_cols - 1 ) / m_cols;
        const int rowH   = FromDIP( LixteenScaleUiDip( 26 ) );
        const int gapY   = FromDIP( 5 );
        const int totalH = rows * rowH + std::max( 0, rows - 1 ) * gapY + FromDIP( 2 );
        SetMinSize( wxSize( 0, totalH ) );

        Bind( wxEVT_PAINT, &Lixteen3DPresetGrid::OnPaint, this );
        Bind( wxEVT_MOTION, &Lixteen3DPresetGrid::OnMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, &Lixteen3DPresetGrid::OnLeave, this );
        Bind( wxEVT_LEFT_UP, &Lixteen3DPresetGrid::OnLeftUp, this );
    }

    void SetActiveIndex( int aIdx )
    {
        if( m_active != aIdx )
        {
            m_active = aIdx;
            Refresh( false );
        }
    }

private:
    wxRect chipRect( int aIndex ) const
    {
        const wxSize sz     = GetClientSize();
        const int    gapX   = FromDIP( 5 );
        const int    gapY   = FromDIP( 5 );
        const int    rowH   = FromDIP( LixteenScaleUiDip( 26 ) );
        const int    col    = aIndex % m_cols;
        const int    row    = aIndex / m_cols;
        const int    availW = std::max( 40, sz.x );
        const int    cellW  = std::max( 24, ( availW - gapX * ( m_cols - 1 ) ) / m_cols );
        const int    x      = col * ( cellW + gapX );
        const int    w      = ( col == m_cols - 1 ) ? std::max( cellW, availW - x ) : cellW;
        const int    y      = FromDIP( 1 ) + row * ( rowH + gapY );
        return wxRect( x, y, w, rowH );
    }

    int hitTest( const wxPoint& aPt ) const
    {
        for( int i = 0; i < static_cast<int>( m_chips.size() ); ++i )
        {
            if( chipRect( i ).Contains( aPt ) )
                return i;
        }
        return -1;
    }

    void OnMotion( wxMouseEvent& aEvt )
    {
        const int idx = hitTest( aEvt.GetPosition() );
        if( idx != m_hover )
        {
            m_hover = idx;
            SetCursor( idx >= 0 ? wxCursor( wxCURSOR_HAND ) : wxNullCursor );
            if( idx >= 0 && !m_chips[idx].tooltip.IsEmpty() )
                SetToolTip( m_chips[idx].tooltip );
            else
                UnsetToolTip();
            Refresh( false );
        }
        aEvt.Skip();
    }

    void OnLeave( wxMouseEvent& aEvt )
    {
        if( m_hover != -1 )
        {
            m_hover = -1;
            SetCursor( wxNullCursor );
            UnsetToolTip();
            Refresh( false );
        }
        aEvt.Skip();
    }

    void OnLeftUp( wxMouseEvent& aEvt )
    {
        const int idx = hitTest( aEvt.GetPosition() );
        if( idx >= 0 && m_onClick )
            m_onClick( idx );
    }

    void OnPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        const wxColour            surfaceBg =
                ( GetParent() && GetParent()->UseBgCol() && GetParent()->GetBackgroundColour().IsOk() )
                        ? GetParent()->GetBackgroundColour()
                        : pal.surfaceBg;
        dc.SetBrush( wxBrush( surfaceBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        const wxFont fNorm = LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_NORMAL ) );
        const wxFont fBold = LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_SEMIBOLD ) );

        const double rad      = static_cast<double>( FromDIP( 7 ) );
        const double dotSz    = static_cast<double>( FromDIP( 10 ) );
        const double innerGap = static_cast<double>( FromDIP( 5 ) );

        struct LabelDrawItem
        {
            wxString text;
            wxFont   font;
            wxColour color;
            wxRect   clip;
            int      x = 0;
            int      y = 0;
        };
        std::vector<LabelDrawItem> labelDraws;
        labelDraws.reserve( m_chips.size() );

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
                return;
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

            for( int i = 0; i < static_cast<int>( m_chips.size() ); ++i )
            {
                const wxRect& rc     = chipRect( i );
                const bool    active = ( i == m_active );
                const bool    hot    = ( i == m_hover );

                wxColour bg     = pal.btnCapsuleBg;
                wxColour border = pal.btnCapsuleBorder;
                wxColour fg     = pal.textPrimary;

                if( active )
                {
                    bg     = pal.accentBlueSoftBg;
                    border = pal.accentBlue;
                    fg     = pal.accentBlueSoftFg;
                }
                else if( hot )
                {
                    bg     = pal.btnHoverBg;
                    border = pal.accentBlue;
                }

                gc->SetBrush( gc->CreateBrush( wxBrush( bg ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( border, active ? 1.25 : 1.0 ) ) );
                gc->DrawRoundedRectangle( rc.x + 0.5, rc.y + 0.5,
                                          std::max( 1.0, rc.width - 1.0 ),
                                          std::max( 1.0, rc.height - 1.0 ), rad );

                const Chip&   chip = m_chips[i];
                const wxFont& cf   = active ? fBold : fNorm;
                dc.SetFont( cf );
                const int maxTextW = std::max( 12, rc.width - static_cast<int>( std::lround( dotSz + innerGap ) ) - FromDIP( 8 ) );
                const wxString fitted = wxControl::Ellipsize( chip.label, dc, wxELLIPSIZE_END, maxTextW );
                int tw = 0, th = 0;
                dc.GetTextExtent( fitted, &tw, &th );

                const double totalW = dotSz + innerGap + static_cast<double>( tw );
                const double startX = rc.x + std::max( static_cast<double>( FromDIP( 5 ) ),
                                                       ( rc.width - totalW ) * 0.5 );
                const double dotY   = rc.y + ( rc.height - dotSz ) * 0.5;

                if( chip.gradient )
                {
                    gc->SetBrush( gc->CreateLinearGradientBrush( startX, dotY, startX, dotY + dotSz,
                                                                 chip.dotTop, chip.dotBot ) );
                }
                else
                {
                    gc->SetBrush( gc->CreateBrush( wxBrush( chip.dotTop ) ) );
                }
                const wxColour dotRim = pal.dark ? wxColour( 255, 255, 255, 76 ) : wxColour( 0, 0, 0, 52 );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( dotRim, 1.0 ) ) );
                gc->DrawEllipse( startX, dotY, dotSz, dotSz );

                wxRect clipRc = rc;
                clipRc.Deflate( 2, 1 );
                labelDraws.push_back( {
                    fitted,
                    cf,
                    fg,
                    clipRc,
                    static_cast<int>( std::lround( startX + dotSz + innerGap ) ),
                    rc.y + ( rc.height - th ) / 2,
                } );
            }
        }

        // Destroy wxGraphicsContext BEFORE GDI text drawing so ClearType Resource Han Rounded CN
        // font linking works cleanly without ever falling back to jagged SimSun!
        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
        for( const LabelDrawItem& item : labelDraws )
        {
            if( item.clip.width > 0 && item.clip.height > 0 )
                dc.SetClippingRegion( item.clip );
            dc.SetFont( item.font );
            dc.SetTextForeground( item.color );
            dc.DrawText( item.text, item.x, item.y );
            if( item.clip.width > 0 && item.clip.height > 0 )
                dc.DestroyClippingRegion();
        }
    }

    int                        m_cols;
    std::vector<Chip>          m_chips;
    std::function<void( int )> m_onClick;
    int                        m_hover  = -1;
    int                        m_active = -1;
};
} // namespace

/// Render Row abbreviation to reduce source width.
#define RR  APPEARANCE_CONTROLS_3D::APPEARANCE_SETTING_3D

/// Template for object appearance settings
const APPEARANCE_CONTROLS_3D::APPEARANCE_SETTING_3D APPEARANCE_CONTROLS_3D::s_layerSettings[] = {

    //        text                           id                        tooltip
    RR( wxString::FromUTF8( "PCB 板芯基材" ),  LAYER_3D_BOARD,             wxString::FromUTF8( "显示 FR-4 板芯基材" ) ),
    RR( wxString::FromUTF8( "金属化孔壁" ),    LAYER_3D_PLATED_BARRELS,    wxString::FromUTF8( "显示通孔与过孔孔壁镀铜" ) ),
    RR( wxString::FromUTF8( "顶层铜皮焊盘" ),  LAYER_3D_COPPER_TOP,        wxString::FromUTF8( "显示顶层走线、铺铜与 ENIG 表面处理" ) ),
    RR( wxString::FromUTF8( "底层铜皮焊盘" ),  LAYER_3D_COPPER_BOTTOM,     wxString::FromUTF8( "显示底层走线、铺铜与 ENIG 表面处理" ) ),
    RR( wxString::FromUTF8( "贴片胶层" ),      LAYER_3D_ADHESIVE,          wxString::FromUTF8( "显示贴片胶点" ) ),
    RR( wxString::FromUTF8( "锡膏层" ),        LAYER_3D_SOLDERPASTE,       wxString::FromUTF8( "显示钢网锡膏层" ) ),
    RR( wxString::FromUTF8( "顶层丝印" ),      LAYER_3D_SILKSCREEN_TOP,    wxString::FromUTF8( "显示顶层元件字符丝印" ) ),
    RR( wxString::FromUTF8( "底层丝印" ),      LAYER_3D_SILKSCREEN_BOTTOM, wxString::FromUTF8( "显示底层元件字符丝印" ) ),
    RR( wxString::FromUTF8( "顶层阻焊" ),      LAYER_3D_SOLDERMASK_TOP,    wxString::FromUTF8( "显示顶层阻焊油墨" ) ),
    RR( wxString::FromUTF8( "底层阻焊" ),      LAYER_3D_SOLDERMASK_BOTTOM, wxString::FromUTF8( "显示底层阻焊油墨" ) ),
    RR(  wxS( "User.Drawings" ), LAYER_3D_USER_DRAWINGS,     _HKI( "Show user drawings layer" ) ),
    RR(  wxS( "User.Comments" ), LAYER_3D_USER_COMMENTS,     _HKI( "Show user comments layer" ) ),
    RR(  wxS( "User.Eco1" ),     LAYER_3D_USER_ECO1,         _HKI( "Show user ECO1 layer" ) ),
    RR(  wxS( "User.Eco2" ),     LAYER_3D_USER_ECO2,         _HKI( "Show user ECO2 layer" ) ),
    RR(  wxS( "User.1" ),        LAYER_3D_USER_1,            _HKI( "Show user defined layer 1" ) ),
    RR(  wxS( "User.2" ),        LAYER_3D_USER_2,            _HKI( "Show user defined layer 2" ) ),
    RR(  wxS( "User.3" ),        LAYER_3D_USER_3,            _HKI( "Show user defined layer 3" ) ),
    RR(  wxS( "User.4" ),        LAYER_3D_USER_4,            _HKI( "Show user defined layer 4" ) ),
    RR(  wxS( "User.5" ),        LAYER_3D_USER_5,            _HKI( "Show user defined layer 5" ) ),
    RR(  wxS( "User.6" ),        LAYER_3D_USER_6,            _HKI( "Show user defined layer 6" ) ),
    RR(  wxS( "User.7" ),        LAYER_3D_USER_7,            _HKI( "Show user defined layer 7" ) ),
    RR(  wxS( "User.8" ),        LAYER_3D_USER_8,            _HKI( "Show user defined layer 8" ) ),
    RR(  wxS( "User.9" ),        LAYER_3D_USER_9,            _HKI( "Show user defined layer 9" ) ),
    RR(  wxS( "User.10" ),       LAYER_3D_USER_10,           _HKI( "Show user defined layer 10" ) ),
    RR(  wxS( "User.11" ),       LAYER_3D_USER_11,           _HKI( "Show user defined layer 11" ) ),
    RR(  wxS( "User.12" ),       LAYER_3D_USER_12,           _HKI( "Show user defined layer 12" ) ),
    RR(  wxS( "User.13" ),       LAYER_3D_USER_13,           _HKI( "Show user defined layer 13" ) ),
    RR(  wxS( "User.14" ),       LAYER_3D_USER_14,           _HKI( "Show user defined layer 14" ) ),
    RR(  wxS( "User.15" ),       LAYER_3D_USER_15,           _HKI( "Show user defined layer 15" ) ),
    RR(  wxS( "User.16" ),       LAYER_3D_USER_16,           _HKI( "Show user defined layer 16" ) ),
    RR(  wxS( "User.17" ),       LAYER_3D_USER_17,           _HKI( "Show user defined layer 17" ) ),
    RR(  wxS( "User.18" ),       LAYER_3D_USER_18,           _HKI( "Show user defined layer 18" ) ),
    RR(  wxS( "User.19" ),       LAYER_3D_USER_19,           _HKI( "Show user defined layer 19" ) ),
    RR(  wxS( "User.20" ),       LAYER_3D_USER_20,           _HKI( "Show user defined layer 20" ) ),
    RR(  wxS( "User.21" ),       LAYER_3D_USER_21,           _HKI( "Show user defined layer 21" ) ),
    RR(  wxS( "User.22" ),       LAYER_3D_USER_22,           _HKI( "Show user defined layer 22" ) ),
    RR(  wxS( "User.23" ),       LAYER_3D_USER_23,           _HKI( "Show user defined layer 23" ) ),
    RR(  wxS( "User.24" ),       LAYER_3D_USER_24,           _HKI( "Show user defined layer 24" ) ),
    RR(  wxS( "User.25" ),       LAYER_3D_USER_25,           _HKI( "Show user defined layer 25" ) ),
    RR(  wxS( "User.26" ),       LAYER_3D_USER_26,           _HKI( "Show user defined layer 26" ) ),
    RR(  wxS( "User.27" ),       LAYER_3D_USER_27,           _HKI( "Show user defined layer 27" ) ),
    RR(  wxS( "User.28" ),       LAYER_3D_USER_28,           _HKI( "Show user defined layer 28" ) ),
    RR(  wxS( "User.29" ),       LAYER_3D_USER_29,           _HKI( "Show user defined layer 29" ) ),
    RR(  wxS( "User.30" ),       LAYER_3D_USER_30,           _HKI( "Show user defined layer 30" ) ),
    RR(  wxS( "User.31" ),       LAYER_3D_USER_31,           _HKI( "Show user defined layer 31" ) ),
    RR(  wxS( "User.32" ),       LAYER_3D_USER_32,           _HKI( "Show user defined layer 32" ) ),
    RR(  wxS( "User.33" ),       LAYER_3D_USER_33,           _HKI( "Show user defined layer 33" ) ),
    RR(  wxS( "User.34" ),       LAYER_3D_USER_34,           _HKI( "Show user defined layer 34" ) ),
    RR(  wxS( "User.35" ),       LAYER_3D_USER_35,           _HKI( "Show user defined layer 35" ) ),
    RR(  wxS( "User.36" ),       LAYER_3D_USER_36,           _HKI( "Show user defined layer 36" ) ),
    RR(  wxS( "User.37" ),       LAYER_3D_USER_37,           _HKI( "Show user defined layer 37" ) ),
    RR(  wxS( "User.38" ),       LAYER_3D_USER_38,           _HKI( "Show user defined layer 38" ) ),
    RR(  wxS( "User.39" ),       LAYER_3D_USER_39,           _HKI( "Show user defined layer 39" ) ),
    RR(  wxS( "User.40" ),       LAYER_3D_USER_40,           _HKI( "Show user defined layer 40" ) ),
    RR(  wxS( "User.41" ),       LAYER_3D_USER_41,           _HKI( "Show user defined layer 41" ) ),
    RR(  wxS( "User.42" ),       LAYER_3D_USER_42,           _HKI( "Show user defined layer 42" ) ),
    RR(  wxS( "User.43" ),       LAYER_3D_USER_43,           _HKI( "Show user defined layer 43" ) ),
    RR(  wxS( "User.44" ),       LAYER_3D_USER_44,           _HKI( "Show user defined layer 44" ) ),
    RR(  wxS( "User.45" ),       LAYER_3D_USER_45,           _HKI( "Show user defined layer 45" ) ),
    RR(),
    RR( wxString::FromUTF8( "通孔元器件模型" ),        LAYER_3D_TH_MODELS,         EDA_3D_ACTIONS::showTHT ),
    RR( wxString::FromUTF8( "贴片元器件模型 (SMD)" ),  LAYER_3D_SMD_MODELS,        EDA_3D_ACTIONS::showSMD ),
    RR( wxString::FromUTF8( "结构 / 虚拟模型" ),       LAYER_3D_VIRTUAL_MODELS,    EDA_3D_ACTIONS::showVirtual ),
    RR( wxString::FromUTF8( "非贴片坐标模型" ),        LAYER_3D_MODELS_NOT_IN_POS, EDA_3D_ACTIONS::showNotInPosFile ),
    RR( wxString::FromUTF8( "不焊接器件 (DNP)" ),      LAYER_3D_MODELS_MARKED_DNP, EDA_3D_ACTIONS::showDNP ),
    RR( wxString::FromUTF8( "模型包围盒" ),            LAYER_3D_BOUNDING_BOXES,    EDA_3D_ACTIONS::showBBoxes ),
    RR(),
    RR( wxString::FromUTF8( "器件参数值" ),            LAYER_FP_VALUES,            wxString::FromUTF8( "显示器件参数值" ) ),
    RR( wxString::FromUTF8( "器件位号" ),              LAYER_FP_REFERENCES,        wxString::FromUTF8( "显示器件位号" ) ),
    RR( wxString::FromUTF8( "封装附加文字" ),          LAYER_FP_TEXT,              wxString::FromUTF8( "显示封装全部文字" ) ),
    RR( wxString::FromUTF8( "板外丝印" ),              LAYER_3D_OFF_BOARD_SILK,    wxString::FromUTF8( "不按板框裁切板外丝印" ) ),
    RR(),
    RR( wxString::FromUTF8( "方向坐标球" ),            LAYER_3D_NAVIGATOR,         EDA_3D_ACTIONS::showNavigator ),
    RR( wxString::FromUTF8( "背景顶部色调" ),          LAYER_3D_BACKGROUND_TOP,    wxString::FromUTF8( "3D 背景渐变顶部颜色" ) ),
    RR( wxString::FromUTF8( "背景底部色调" ),          LAYER_3D_BACKGROUND_BOTTOM, wxString::FromUTF8( "3D 背景渐变底部颜色" ) ),
};

// The list of IDs that can have colors coming from the board stackup, and cannot be
// modified if use colors from stackup is activated
static std::vector<int> inStackupColors{ LAYER_3D_BOARD,
                                         LAYER_3D_COPPER_TOP, LAYER_3D_COPPER_BOTTOM,
                                         LAYER_3D_SOLDERPASTE,
                                         LAYER_3D_SILKSCREEN_TOP, LAYER_3D_SILKSCREEN_BOTTOM,
                                         LAYER_3D_SOLDERMASK_TOP, LAYER_3D_SOLDERMASK_BOTTOM
                                        };

APPEARANCE_CONTROLS_3D::APPEARANCE_CONTROLS_3D( EDA_3D_VIEWER_FRAME* aParent, wxWindow* aFocusOwner ) :
        APPEARANCE_CONTROLS_3D_BASE( aParent ),
        m_frame( aParent ),
        m_focusOwner( aFocusOwner ),
        m_lastSelectedViewport( nullptr )
{
    DPI_SCALING_COMMON dpi( nullptr, m_frame );

    int screenHeight  = wxSystemSettings::GetMetric( wxSYS_SCREEN_Y );
    m_pointSize       = wxSystemSettings::GetFont( wxSYS_DEFAULT_GUI_FONT ).GetPointSize();

    m_layerPanelColour = LixteenGetActiveUiPalette().surfaceBg;
    SetBorders( true, false, false, false );

    m_layersOuterSizer = new wxBoxSizer( wxVERTICAL );
    m_windowLayers->SetSizer( m_layersOuterSizer );
    m_windowLayers->SetScrollRate( 0, 5 );
    m_windowLayers->ShowScrollbars( wxSHOW_SB_NEVER, wxSHOW_SB_DEFAULT );
    m_windowLayers->Bind( wxEVT_SET_FOCUS, &APPEARANCE_CONTROLS_3D::OnSetFocus, this );
    m_windowLayers->Bind( wxEVT_SIZE, [this]( wxSizeEvent& aEvt )
    {
        aEvt.Skip();
        layoutScrolledLayers();
    } );

    m_envOuterSizer = new wxBoxSizer( wxVERTICAL );

    wxFont infoFont = KIUI::GetInfoFont( this );
    m_panelLayers->SetFont( infoFont );
    m_windowLayers->SetFont( infoFont );
    m_presetsLabel->SetFont( infoFont );
    m_viewportsLabel->SetFont( infoFont );

    // Create display options
    m_cbUseBoardStackupColors = new wxCheckBox( m_panelLayers, wxID_ANY,
                                                _( "Use board stackup colors" ) );
    m_cbUseBoardStackupColors->SetFont( infoFont );

    m_cbUseBoardStackupColors->Bind( wxEVT_CHECKBOX,
            [this]( wxCommandEvent& aEvent )
            {
                EDA_3D_VIEWER_SETTINGS* cfg = m_frame->GetAdapter().m_Cfg;
                cfg->m_UseStackupColors = aEvent.IsChecked();

                UpdateLayerCtls();
                m_frame->NewDisplay( true );
            } );

    m_cbUseBoardEditorCopperColors = new wxCheckBox( m_panelLayers, wxID_ANY,
                                                     _( "Use PCB editor copper colors" ) );
    m_cbUseBoardEditorCopperColors->SetFont( infoFont );
    m_cbUseBoardEditorCopperColors->SetToolTip( _( "Use the board editor layer colors for copper "
                                                   "layers (realtime renderer only)" ) );

    m_cbUseBoardEditorCopperColors->Bind( wxEVT_CHECKBOX,
            [this]( wxCommandEvent& aEvent )
            {
                EDA_3D_VIEWER_SETTINGS* cfg = m_frame->GetAdapter().m_Cfg;
                cfg->m_Render.use_board_editor_copper_colors = aEvent.IsChecked();

                UpdateLayerCtls();
                m_frame->NewDisplay( true );
            } );

    m_panelLayersSizer->Add( m_cbUseBoardStackupColors, 0,
                             wxEXPAND | wxTOP | wxLEFT | wxRIGHT, FromDIP( 8 ) );
    m_panelLayersSizer->Add( m_cbUseBoardEditorCopperColors, 0,
                             wxEXPAND | wxTOP | wxBOTTOM | wxLEFT | wxRIGHT, FromDIP( 8 ) );

    m_cbLayerPresets->SetToolTip( wxString::Format( _( "Save and restore color and visibility combinations.\n"
                                                       "Use %s+Tab to activate selector.\n"
                                                       "Successive Tabs while holding %s down will cycle through "
                                                       "presets in the popup." ),
                                                    KeyNameFromKeyCode( PRESET_SWITCH_KEY ),
                                                    KeyNameFromKeyCode( PRESET_SWITCH_KEY ) ) );

    m_cbViewports->SetToolTip( wxString::Format( _( "Save and restore camera position and zoom.\n"
                                                    "Use %s+Tab to activate selector.\n"
                                                    "Successive Tabs while holding %s down will cycle through "
                                                    "viewports in the popup." ),
                                                 KeyNameFromKeyCode( VIEWPORT_SWITCH_KEY ),
                                                 KeyNameFromKeyCode( VIEWPORT_SWITCH_KEY ) ) );

    if( screenHeight <= 900 && m_pointSize >= FromDIP( KIUI::c_IndicatorSizeDIP ) )
        m_pointSize = m_pointSize * 8 / 10;

    m_cbLayerPresets->Bind( wxEVT_CHOICE, &APPEARANCE_CONTROLS_3D::onLayerPresetChanged, this );

    m_toggleGridRenderer = new GRID_BITMAP_TOGGLE_RENDERER(
            KiBitmapBundle( BITMAPS::visibility ), KiBitmapBundle( BITMAPS::visibility_off ) );

    m_frame->Bind( EDA_LANG_CHANGED, &APPEARANCE_CONTROLS_3D::OnLanguageChanged, this );
}


APPEARANCE_CONTROLS_3D::~APPEARANCE_CONTROLS_3D()
{
    m_frame->Unbind( EDA_LANG_CHANGED, &APPEARANCE_CONTROLS_3D::OnLanguageChanged, this );
}


wxSize APPEARANCE_CONTROLS_3D::GetBestSize() const
{
    DPI_SCALING_COMMON dpi( nullptr, m_frame );
    wxSize      size( 256 * dpi.GetScaleFactor(), 480 * dpi.GetScaleFactor() );
    return size;
}


void APPEARANCE_CONTROLS_3D::OnSetFocus( wxFocusEvent& aEvent )
{
#ifdef __WXMSW__
    // In wxMSW, buttons won't process events unless they have focus, so we'll let it take the
    // focus and give it back to the parent in the button event handler.
    if( wxBitmapButton* btn = dynamic_cast<wxBitmapButton*>( aEvent.GetEventObject() ) )
    {
        wxCommandEvent evt( wxEVT_BUTTON );
        wxPostEvent( btn, evt );
    }
#endif

    passOnFocus();
    aEvent.Skip();
}


void APPEARANCE_CONTROLS_3D::OnSize( wxSizeEvent& aEvent )
{
    aEvent.Skip();
    layoutScrolledLayers();
}


void APPEARANCE_CONTROLS_3D::layoutScrolledLayers()
{
    if( m_inScrollLayout || !m_windowLayers || !m_layersOuterSizer )
        return;

    const int clientW = m_windowLayers->GetClientSize().x;
    if( clientW <= 20 )
        return;

    m_inScrollLayout = true;

    auto applyWidth = [&]( int aWidth )
    {
        const int availInnerW = std::max( FromDIP( 110 ), aWidth - FromDIP( 20 ) );
        if( m_txtFlexRmin && !m_flexRminRaw.IsEmpty() )
        {
            m_txtFlexRmin->SetLabel( m_flexRminRaw );
            m_txtFlexRmin->Wrap( availInnerW );
        }
        // Clamp virtual width strictly to the scrolled canvas client width so controls
        // shrink/align cleanly and are never pushed underneath the vertical scrollbar.
        m_layersOuterSizer->SetMinSize( wxSize( aWidth, -1 ) );
        m_windowLayers->FitInside();
        m_windowLayers->Layout();
    };

    applyWidth( clientW );
    // If FitInside() just turned on the vertical scrollbar, client width shrank by scrollbar width;
    // re-clamp once to the post-scrollbar client width so nothing touches the scrollbar track.
    const int postW = m_windowLayers->GetClientSize().x;
    if( postW > 20 && postW != clientW )
        applyWidth( postW );

    m_inScrollLayout = false;
}


void APPEARANCE_CONTROLS_3D::rebuildControls()
{
    Freeze();

    if( m_panelLayersSizer && m_windowLayers )
    {
        if( wxSizerItem* winItem = m_panelLayersSizer->GetItem( m_windowLayers ) )
            winItem->SetBorder( 0 );
    }

    rebuildLayers();
    m_cbUseBoardStackupColors->SetLabel( wxString::FromUTF8( "使用板厂叠层配色" ) );
    m_cbUseBoardEditorCopperColors->SetLabel( wxString::FromUTF8( "使用 PCB 编辑器铜箔颜色" ) );
    LixteenSetWindowFontRole( m_cbUseBoardStackupColors, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    LixteenSetWindowFontRole( m_cbUseBoardEditorCopperColors, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    LixteenSetWindowFontRole( m_presetsLabel, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    LixteenSetWindowFontRole( m_viewportsLabel, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    LixteenSetWindowFontRole( m_cbLayerPresets, LIXTEEN_FONT_ROLE::CONTROL );
    LixteenSetWindowFontRole( m_cbViewports, LIXTEEN_FONT_ROLE::CONTROL );
    rebuildLayerPresetsWidget( true );
    rebuildViewportsWidget();

    OnDarkModeToggle();

    Thaw();
    Refresh();
}


void APPEARANCE_CONTROLS_3D::OnLanguageChanged( wxCommandEvent& aEvent )
{
    rebuildControls();

    aEvent.Skip();
}


void APPEARANCE_CONTROLS_3D::OnDarkModeToggle()
{
    LixteenApplyRecursiveDialogTheme( this, true );
    LixteenApplyUiFontToWindowTree( this );

    const LIXTEEN_UI_PALETTE& pal    = LixteenGetActiveUiPalette();
    const wxFont              secFnt = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    const wxFont              rowFnt = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    m_layerPanelColour               = pal.surfaceBg;

    SetBackgroundColour( pal.surfaceBg );
    if( m_panelLayers )
        m_panelLayers->SetBackgroundColour( pal.surfaceBg );
    if( m_staticline1 )
        m_staticline1->SetBackgroundColour( pal.hairline );

    auto syncUniformSurface = [&]( auto& aSelf, wxWindow* aParent ) -> void
    {
        if( !aParent )
            return;
        for( wxWindow* child : aParent->GetChildren() )
        {
            if( !child )
                continue;
            const wxString nm = child->GetName();
            if( nm == wxS( "LixteenSkipTheme" ) )
            {
                child->SetBackgroundColour( pal.hairline );
                continue;
            }
            if( nm == wxS( "LixteenPresetGrid" ) )
            {
                child->SetBackgroundColour( pal.surfaceBg );
                child->Refresh( false );
                continue;
            }
            if( auto* swatch = dynamic_cast<COLOR_SWATCH*>( child ) )
            {
                swatch->SetBackgroundColour( pal.surfaceBg );
                swatch->OnDarkModeToggle();
                continue;
            }
            if( auto* st = dynamic_cast<wxStaticText*>( child ) )
            {
                st->SetBackgroundColour( pal.surfaceBg );
                const bool isHdr = ( nm == wxS( "Lixteen3DSectionHdr" ) );
                st->SetFont( isHdr ? secFnt : rowFnt );
                st->SetForegroundColour( isHdr ? pal.textSecondary : pal.textPrimary );
                continue;
            }
            if( auto* cb = dynamic_cast<wxCheckBox*>( child ) )
            {
                cb->SetBackgroundColour( pal.surfaceBg );
                cb->SetFont( rowFnt );
                cb->SetForegroundColour( pal.textPrimary );
                continue;
            }
            if( dynamic_cast<wxChoice*>( child ) == nullptr &&
                dynamic_cast<wxButton*>( child ) == nullptr &&
                dynamic_cast<wxTextCtrl*>( child ) == nullptr )
            {
                child->SetBackgroundColour( pal.surfaceBg );
                aSelf( aSelf, child );
            }
        }
    };

    if( m_windowLayers )
        m_windowLayers->SetBackgroundColour( pal.surfaceBg );
    syncUniformSurface( syncUniformSurface, this );

    if( m_presetsLabel )
        m_presetsLabel->SetForegroundColour( pal.textSecondary );
    if( m_viewportsLabel )
        m_viewportsLabel->SetForegroundColour( pal.textSecondary );
    if( m_txtFlexRmin )
        m_txtFlexRmin->SetForegroundColour( pal.textSecondary );

    LixteenSyncMswControlSubtree( this );
    Refresh();
}


void APPEARANCE_CONTROLS_3D::CommonSettingsChanged()
{
    rebuildControls();

    UpdateLayerCtls();

    const wxString& currentPreset = m_frame->GetAdapter().m_Cfg->m_CurrentPreset;

    if( currentPreset == FOLLOW_PCB || currentPreset == FOLLOW_PLOT_SETTINGS )
        updateLayerPresetWidget( currentPreset );
    else
        syncLayerPresetSelection();
}


void APPEARANCE_CONTROLS_3D::ApplyLayerPreset( const wxString& aPresetName )
{
    doApplyLayerPreset( aPresetName );

    // Move to front of MRU list
    if( m_presetMRU.Index( aPresetName ) != wxNOT_FOUND )
        m_presetMRU.Remove( aPresetName );

    m_presetMRU.Insert( aPresetName, 0 );

    updateLayerPresetWidget( aPresetName );
}


std::vector<VIEWPORT3D> APPEARANCE_CONTROLS_3D::GetUserViewports() const
{
    std::vector<VIEWPORT3D> ret;

    for( const auto& [name, viewport] : m_viewports )
        ret.emplace_back( viewport );

    return ret;
}


void APPEARANCE_CONTROLS_3D::SetUserViewports( std::vector<VIEWPORT3D>& aViewportList )
{
    m_viewports.clear();

    for( const VIEWPORT3D& viewport : aViewportList )
    {
        if( m_viewports.count( viewport.name ) )
            continue;

        m_viewports[viewport.name] = viewport;

        m_viewportMRU.Add( viewport.name );
    }

    rebuildViewportsWidget();

    // Now is as good a time as any to initialize the layer presets as well.
    rebuildLayerPresetsWidget( true );

    m_presetMRU.Add( FOLLOW_PCB );
    m_presetMRU.Add( FOLLOW_PLOT_SETTINGS );

    for( const LAYER_PRESET_3D& preset : m_frame->GetAdapter().m_Cfg->m_LayerPresets )
        m_presetMRU.Add( preset.name );
}


void APPEARANCE_CONTROLS_3D::ApplyViewport( const wxString& aViewportName )
{
    int idx = m_cbViewports->FindString( aViewportName );

    if( idx >= 0 && idx < (int)m_cbViewports->GetCount() - 3 /* separator */ )
    {
        m_cbViewports->SetSelection( idx );
        m_lastSelectedViewport = static_cast<VIEWPORT3D*>( m_cbViewports->GetClientData( idx ) );
    }
    else
    {
        m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 ); // separator
        m_lastSelectedViewport = nullptr;
    }

    if( m_lastSelectedViewport )
        doApplyViewport( *m_lastSelectedViewport );
}


void APPEARANCE_CONTROLS_3D::OnLayerVisibilityChanged( int aLayer, bool isVisible )
{
    std::bitset<LAYER_3D_END>     visibleLayers = m_frame->GetAdapter().GetVisibleLayers();
    const std::map<int, COLOR4D>& colors = m_frame->GetAdapter().GetLayerColors();
    bool                          killFollow = false;
    bool                          doFastRefresh = false;    // true to just refresh the display

    // Special-case controls
    switch( aLayer )
    {
    case LAYER_FP_TEXT:
        // Because Footprint Text is a meta-control that also can disable values/references,
        // drag them along here so that the user is less likely to be confused.
        if( !isVisible )
        {
            visibleLayers.set( LAYER_FP_REFERENCES, false );
            visibleLayers.set( LAYER_FP_VALUES, false );
        }

        visibleLayers.set( LAYER_FP_TEXT, isVisible );
        killFollow = true;
        break;

    case LAYER_FP_REFERENCES:
    case LAYER_FP_VALUES:
        // In case that user changes Footprint Value/References when the Footprint Text
        // meta-control is disabled, we should put it back on.
        if( isVisible )
            visibleLayers.set( LAYER_FP_TEXT, true );

        visibleLayers.set( aLayer, isVisible );
        killFollow = true;
        break;

    case LAYER_3D_BOARD:
    case LAYER_3D_PLATED_BARRELS:
    case LAYER_3D_USER_COMMENTS:
    case LAYER_3D_USER_DRAWINGS:
    case LAYER_3D_USER_ECO1:
    case LAYER_3D_USER_ECO2:
        visibleLayers.set( aLayer, isVisible );
        killFollow = true;
        break;

    case LAYER_3D_COPPER_TOP:
    case LAYER_3D_COPPER_BOTTOM:
    case LAYER_3D_SILKSCREEN_BOTTOM:
    case LAYER_3D_SILKSCREEN_TOP:
    case LAYER_3D_SOLDERMASK_BOTTOM:
    case LAYER_3D_SOLDERMASK_TOP:
    case LAYER_3D_SOLDERPASTE:
    case LAYER_3D_ADHESIVE:
        visibleLayers.set( aLayer, isVisible );
        killFollow = true;
        if( m_frame->GetAdapter().m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
        {
            if( auto* renderer = dynamic_cast<RENDER_3D_OPENGL*>( m_frame->GetCanvas()->GetCurrentRender() ) )
            {
                if( !isVisible || renderer->IsLayerDisplayListReady( aLayer ) )
                    doFastRefresh = true;
            }
        }
        break;

    case LAYER_3D_TH_MODELS:
    case LAYER_3D_SMD_MODELS:
    case LAYER_3D_VIRTUAL_MODELS:
    case LAYER_3D_MODELS_NOT_IN_POS:
    case LAYER_3D_MODELS_MARKED_DNP:
        doFastRefresh = true;
        visibleLayers.set( aLayer, isVisible );
        break;

    case LAYER_3D_BOUNDING_BOXES:
    case LAYER_3D_NAVIGATOR:
    case LAYER_3D_OFF_BOARD_SILK:
        // Pure draw-time OpenGL flags: instant 1 ms repaint, zero board/model reload!
        doFastRefresh = true;
        visibleLayers.set( aLayer, isVisible );
        break;

    default:
        visibleLayers.set( aLayer, isVisible );

        if( aLayer >= LAYER_3D_USER_1 && aLayer <= LAYER_3D_USER_45 )
            killFollow = true;

        break;
    }

    m_frame->GetAdapter().SetVisibleLayers( visibleLayers );
    m_frame->GetAdapter().SetLayerColors( colors );

    const wxString& currentPreset = m_frame->GetAdapter().m_Cfg->m_CurrentPreset;

    if( ( currentPreset != FOLLOW_PCB && currentPreset != FOLLOW_PLOT_SETTINGS ) || killFollow )
        syncLayerPresetSelection();

    UpdateLayerCtls();

    if( doFastRefresh && m_frame->GetAdapter().m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
    {
        if( aLayer == LAYER_3D_TH_MODELS || aLayer == LAYER_3D_SMD_MODELS
            || aLayer == LAYER_3D_VIRTUAL_MODELS || aLayer == LAYER_3D_MODELS_NOT_IN_POS
            || aLayer == LAYER_3D_MODELS_MARKED_DNP )
        {
            if( auto* renderer = dynamic_cast<RENDER_3D_OPENGL*>( m_frame->GetCanvas()->GetCurrentRender() ) )
                renderer->Load3dModelsIfNeeded();
        }
        m_frame->GetCanvas()->Request_refresh( true );
    }
    else
    {
        m_frame->NewDisplay( true );
    }
}


void APPEARANCE_CONTROLS_3D::onColorSwatchChanged( COLOR_SWATCH* aSwatch )
{
    std::bitset<LAYER_3D_END> visibleLayers = m_frame->GetAdapter().GetVisibleLayers();
    std::map<int, COLOR4D>    colors = m_frame->GetAdapter().GetLayerColors();

    m_frame->GetAdapter().SetVisibleLayers( visibleLayers );

    int     layer = aSwatch->GetId();
    COLOR4D newColor = aSwatch->GetSwatchColor();

    colors[ layer ] = newColor;

    // The internals of the 3D viewer only supports a single color for copper, which must
    // be applied to all copper layers.
    COLOR_SWATCH* otherSwatch = nullptr;

    const std::vector<int> copperIndices{
        LAYER_3D_COPPER_TOP,
        LAYER_3D_COPPER_BOTTOM,
        LAYER_3D_PLATED_BARRELS,
    };

    // If the changed swatch is one of the copper layers, we need to update the other copper layers
    if( std::find( copperIndices.begin(), copperIndices.end(), layer ) != copperIndices.end() )
    {
        for( int index : copperIndices )
        {
            if( layer != index && colors.count( index ) )
            {
                colors[index] = newColor;
                otherSwatch = m_layerSettingsMap[index]->m_Ctl_color;
            }
        }
    }

    if( otherSwatch )
    {
        // Don't send an event, because that will cause an event loop
        otherSwatch->SetSwatchColor( newColor, false );
    }


    m_frame->GetAdapter().SetLayerColors( colors );

    const wxString& currentPreset = m_frame->GetAdapter().m_Cfg->m_CurrentPreset;

    if( currentPreset == FOLLOW_PCB || currentPreset == FOLLOW_PLOT_SETTINGS )
        updateLayerPresetWidget( currentPreset );
    else
        syncLayerPresetSelection();

    m_frame->NewDisplay( true );
    refreshQuickPresetStrips();
}


void APPEARANCE_CONTROLS_3D::applyLayerColorUpdates( const std::map<int, COLOR4D>& aUpdates,
                                                     bool aDisableStackupOverride )
{
    if( aUpdates.empty() )
        return;

    EDA_3D_VIEWER_SETTINGS* cfg = m_frame->GetAdapter().m_Cfg;
    if( aDisableStackupOverride && cfg && cfg->m_UseStackupColors )
    {
        cfg->m_UseStackupColors = false;
        if( m_cbUseBoardStackupColors )
            m_cbUseBoardStackupColors->SetValue( false );
    }

    std::bitset<LAYER_3D_END> visibleLayers = m_frame->GetAdapter().GetVisibleLayers();
    std::map<int, COLOR4D>    colors        = m_frame->GetAdapter().GetLayerColors();

    m_frame->GetAdapter().SetVisibleLayers( visibleLayers );

    for( const auto& [ layer, col ] : aUpdates )
    {
        colors[layer] = col;

        if( layer == LAYER_3D_COPPER_TOP || layer == LAYER_3D_COPPER_BOTTOM
            || layer == LAYER_3D_PLATED_BARRELS )
        {
            colors[LAYER_3D_COPPER_TOP]     = col;
            colors[LAYER_3D_COPPER_BOTTOM]  = col;
            colors[LAYER_3D_PLATED_BARRELS] = col;
        }
    }

    m_frame->GetAdapter().SetLayerColors( colors );

    const wxString& currentPreset = m_frame->GetAdapter().m_Cfg->m_CurrentPreset;
    if( currentPreset == FOLLOW_PCB || currentPreset == FOLLOW_PLOT_SETTINGS )
        updateLayerPresetWidget( currentPreset );
    else
        syncLayerPresetSelection();

    UpdateLayerCtls();
    m_frame->NewDisplay( true );
    passOnFocus();
}


void APPEARANCE_CONTROLS_3D::applyBoardFinishPreset( int aPresetIndex )
{
    constexpr int count = static_cast<int>( sizeof( kBoardFinishPresets ) / sizeof( kBoardFinishPresets[0] ) );
    if( aPresetIndex < 0 || aPresetIndex >= count )
        return;

    const LixteenBoardFinishPreset& p = kBoardFinishPresets[aPresetIndex];
    std::map<int, COLOR4D>          updates;
    updates[LAYER_3D_SOLDERMASK_TOP]    = p.mask;
    updates[LAYER_3D_SOLDERMASK_BOTTOM] = p.mask;
    updates[LAYER_3D_SILKSCREEN_TOP]    = p.silk;
    updates[LAYER_3D_SILKSCREEN_BOTTOM] = p.silk;
    updates[LAYER_3D_BOARD]             = p.board;

    applyLayerColorUpdates( updates, true );
}


void APPEARANCE_CONTROLS_3D::applyBackgroundPreset( int aPresetIndex )
{
    constexpr int count = static_cast<int>( sizeof( kBgPresets ) / sizeof( kBgPresets[0] ) );
    if( aPresetIndex < 0 || aPresetIndex >= count )
        return;

    const LixteenBgPreset& p = kBgPresets[aPresetIndex];
    std::map<int, COLOR4D> updates;
    updates[LAYER_3D_BACKGROUND_TOP]    = p.top;
    updates[LAYER_3D_BACKGROUND_BOTTOM] = p.bot;

    applyLayerColorUpdates( updates, false );
}


void APPEARANCE_CONTROLS_3D::refreshQuickPresetStrips()
{
    const std::map<int, COLOR4D> colors = m_frame->GetAdapter().GetLayerColors();

    if( auto* boardGrid = dynamic_cast<Lixteen3DPresetGrid*>( m_boardPresetStrip ) )
    {
        int        active = -1;
        const auto itMask = colors.find( LAYER_3D_SOLDERMASK_TOP );
        if( itMask != colors.end() )
        {
            constexpr int count = static_cast<int>( sizeof( kBoardFinishPresets ) / sizeof( kBoardFinishPresets[0] ) );
            for( int i = 0; i < count; ++i )
            {
                if( approxColorMatch( itMask->second, kBoardFinishPresets[i].mask, 0.04 ) )
                {
                    active = i;
                    break;
                }
            }
        }
        boardGrid->SetActiveIndex( active );
    }

    if( auto* bgGrid = dynamic_cast<Lixteen3DPresetGrid*>( m_bgPresetStrip ) )
    {
        int        active = -1;
        const auto itTop  = colors.find( LAYER_3D_BACKGROUND_TOP );
        const auto itBot  = colors.find( LAYER_3D_BACKGROUND_BOTTOM );
        if( itTop != colors.end() && itBot != colors.end() )
        {
            constexpr int count = static_cast<int>( sizeof( kBgPresets ) / sizeof( kBgPresets[0] ) );
            for( int i = 0; i < count; ++i )
            {
                if( approxColorMatch( itTop->second, kBgPresets[i].top, 0.03 )
                    && approxColorMatch( itBot->second, kBgPresets[i].bot, 0.03 ) )
                {
                    active = i;
                    break;
                }
            }
        }
        bgGrid->SetActiveIndex( active );
    }
}


void APPEARANCE_CONTROLS_3D::openColorQuickMenu( COLOR_SWATCH* aSwatch, int aLayer )
{
    if( !aSwatch )
        return;

    const std::map<int, COLOR4D> colors        = m_frame->GetAdapter().GetLayerColors();
    const std::map<int, COLOR4D> defaultColors = m_frame->GetAdapter().GetDefaultColors();
    const COLOR4D                curColor      = colors.count( aLayer ) ? colors.at( aLayer ) : aSwatch->GetSwatchColor();
    const double                 scale         = GetDPIScaleFactor();
    const bool                   isStackup     = alg::contains( inStackupColors, aLayer );

    wxMenu menu;
    int    nextId = 1000;
    std::map<int, std::function<void()>> actions;

    auto addColorEntry = [&]( const wxString& aLabel, const COLOR4D& aTopCol, const COLOR4D& aBotCol,
                              bool aGrad, bool aChecked, std::function<void()> aFn )
    {
        const int   id   = nextId++;
        wxString    text = aChecked ? ( wxString::FromUTF8( "✓ " ) + aLabel ) : aLabel;
        wxMenuItem* item = new wxMenuItem( &menu, id, text );
        item->SetBitmap( makeMenuColorIcon( aTopCol, aBotCol, aGrad, scale ) );
        menu.Append( item );
        actions[id] = std::move( aFn );
    };

    if( aLayer == LAYER_3D_SOLDERMASK_TOP || aLayer == LAYER_3D_SOLDERMASK_BOTTOM )
    {
        constexpr int count = static_cast<int>( sizeof( kBoardFinishPresets ) / sizeof( kBoardFinishPresets[0] ) );
        for( int i = 0; i < count; ++i )
        {
            const LixteenBoardFinishPreset& p = kBoardFinishPresets[i];
            addColorEntry( wxString::FromUTF8( p.menuLabelUtf8 ), p.mask, p.mask, false,
                           approxColorMatch( curColor, p.mask, 0.04 ),
                           [this, i]() { applyBoardFinishPreset( i ); } );
        }
        menu.AppendSeparator();
    }
    else if( aLayer == LAYER_3D_SILKSCREEN_TOP || aLayer == LAYER_3D_SILKSCREEN_BOTTOM )
    {
        for( const LixteenColorItem& item : kSilkPresets )
        {
            addColorEntry( wxString::FromUTF8( item.nameUtf8 ) + wxString::FromUTF8( "（同步顶底）" ),
                           item.color, item.color, false, approxColorMatch( curColor, item.color ),
                           [this, col = item.color]()
                           {
                               applyLayerColorUpdates( { { LAYER_3D_SILKSCREEN_TOP, col },
                                                         { LAYER_3D_SILKSCREEN_BOTTOM, col } }, true );
                           } );
        }
        menu.AppendSeparator();
    }
    else if( aLayer == LAYER_3D_BOARD )
    {
        for( const LixteenColorItem& item : kSubstratePresets )
        {
            addColorEntry( wxString::FromUTF8( item.nameUtf8 ), item.color, item.color, false,
                           approxColorMatch( curColor, item.color ),
                           [this, col = item.color]()
                           {
                               applyLayerColorUpdates( { { LAYER_3D_BOARD, col } }, true );
                           } );
        }
        menu.AppendSeparator();
    }
    else if( aLayer == LAYER_3D_COPPER_TOP || aLayer == LAYER_3D_COPPER_BOTTOM )
    {
        for( const LixteenColorItem& item : kCopperPresets )
        {
            addColorEntry( wxString::FromUTF8( item.nameUtf8 ), item.color, item.color, false,
                           approxColorMatch( curColor, item.color ),
                           [this, col = item.color]()
                           {
                               applyLayerColorUpdates( { { LAYER_3D_COPPER_TOP, col } }, true );
                           } );
        }
        menu.AppendSeparator();
    }
    else if( aLayer == LAYER_3D_SOLDERPASTE )
    {
        for( const LixteenColorItem& item : kPastePresets )
        {
            addColorEntry( wxString::FromUTF8( item.nameUtf8 ), item.color, item.color, false,
                           approxColorMatch( curColor, item.color ),
                           [this, col = item.color]()
                           {
                               applyLayerColorUpdates( { { LAYER_3D_SOLDERPASTE, col } }, true );
                           } );
        }
        menu.AppendSeparator();
    }
    else if( aLayer == LAYER_3D_BACKGROUND_TOP || aLayer == LAYER_3D_BACKGROUND_BOTTOM )
    {
        const COLOR4D curTop = colors.count( LAYER_3D_BACKGROUND_TOP ) ? colors.at( LAYER_3D_BACKGROUND_TOP ) : curColor;
        const COLOR4D curBot = colors.count( LAYER_3D_BACKGROUND_BOTTOM ) ? colors.at( LAYER_3D_BACKGROUND_BOTTOM ) : curColor;
        constexpr int count  = static_cast<int>( sizeof( kBgPresets ) / sizeof( kBgPresets[0] ) );
        for( int i = 0; i < count; ++i )
        {
            const LixteenBgPreset& p = kBgPresets[i];
            addColorEntry( wxString::FromUTF8( "整套背景：" ) + wxString::FromUTF8( p.menuLabelUtf8 ),
                           p.top, p.bot, true,
                           approxColorMatch( curTop, p.top, 0.03 ) && approxColorMatch( curBot, p.bot, 0.03 ),
                           [this, i]() { applyBackgroundPreset( i ); } );
        }
        menu.AppendSeparator();
        for( const LixteenColorItem& item : kBgSinglePresets )
        {
            addColorEntry( wxString::FromUTF8( "当前色：" ) + wxString::FromUTF8( item.nameUtf8 ),
                           item.color, item.color, false, approxColorMatch( curColor, item.color, 0.025 ),
                           [this, aLayer, col = item.color]()
                           {
                               applyLayerColorUpdates( { { aLayer, col } }, false );
                           } );
        }
        menu.AppendSeparator();
    }

    const int customId = nextId++;
    menu.Append( customId, wxString::FromUTF8( "自定义颜色..." ) );
    actions[customId] = [this, aSwatch, isStackup]()
    {
        EDA_3D_VIEWER_SETTINGS* cfg = m_frame->GetAdapter().m_Cfg;
        if( isStackup && cfg && cfg->m_UseStackupColors )
        {
            cfg->m_UseStackupColors = false;
            if( m_cbUseBoardStackupColors )
                m_cbUseBoardStackupColors->SetValue( false );
            aSwatch->SetReadOnly( false );
        }
        aSwatch->GetNewSwatchColor();
    };

    if( defaultColors.count( aLayer ) )
    {
        const int resetId = nextId++;
        menu.Append( resetId, wxString::FromUTF8( "恢复默认颜色" ) );
        const COLOR4D defCol = defaultColors.at( aLayer );
        actions[resetId] = [this, aLayer, defCol, isStackup]()
        {
            applyLayerColorUpdates( { { aLayer, defCol } }, isStackup );
        };
    }

    menu.Bind( wxEVT_MENU,
            [&actions]( wxCommandEvent& aEvt )
            {
                auto it = actions.find( aEvt.GetId() );
                if( it != actions.end() && it->second )
                    it->second();
            } );

    const wxPoint pt( 0, aSwatch->GetSize().y + FromDIP( 2 ) );
    aSwatch->PopupMenu( &menu, pt );
}


void APPEARANCE_CONTROLS_3D::rebuildLayers()
{
    int swatchWidth    = m_windowLayers->ConvertDialogToPixels( SWATCH_SIZE_SMALL_DU ).x;
    int visToggleWidth = swatchWidth;

    std::bitset<LAYER_3D_END> visibleLayers = m_frame->GetAdapter().GetVisibleLayers();
    std::map<int, COLOR4D>    colors = m_frame->GetAdapter().GetLayerColors();
    std::map<int, COLOR4D>    defaultColors = m_frame->GetAdapter().GetDefaultColors();
    LSET                      enabled = m_frame->GetBoard()->GetEnabledLayers();

    const LIXTEEN_UI_PALETTE& uiPal  = LixteenGetActiveUiPalette();
    const wxFont              secFnt = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    const wxFont              rowFnt = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    m_layerPanelColour               = uiPal.surfaceBg;
    m_windowLayers->SetBackgroundColour( uiPal.surfaceBg );

    m_layerSettings.clear();
    m_boardPresetStrip = nullptr;
    m_bgPresetStrip    = nullptr;
    m_chFlexMode       = nullptr;
    m_chFlexCurve      = nullptr;
    m_chFlexSubdiv     = nullptr;
    m_slFlexFold       = nullptr;
    m_txtFlexFoldPct   = nullptr;
    m_btnFlexPlay      = nullptr;
    m_chFlexAnimMode   = nullptr;
    m_chFlexAnimSpeed  = nullptr;
    m_cbFlexAutoPlay   = nullptr;
    m_cbFlexStiff      = nullptr;
    m_cbFlexPsa        = nullptr;
    m_cbFlexGuide      = nullptr;
    m_txtFlexRmin      = nullptr;
    m_layersOuterSizer->Clear( true );

    auto appendSectionHeader =
            [&]( const char* aTitleUtf8, bool aAddTopLine )
            {
                if( aAddTopLine )
                {
                    m_layersOuterSizer->AddSpacer( FromDIP( 7 ) );
                    wxPanel* rule = new wxPanel( m_windowLayers, wxID_ANY, wxDefaultPosition,
                                                 wxSize( -1, 1 ), wxBORDER_NONE );
                    rule->SetName( wxS( "LixteenSkipTheme" ) );
                    rule->SetBackgroundColour( uiPal.hairline );
                    m_layersOuterSizer->Add( rule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 10 ) );
                }
                wxStaticText* hdr = new wxStaticText( m_windowLayers, wxID_ANY,
                                                      wxString::FromUTF8( aTitleUtf8 ) );
                hdr->SetName( wxS( "Lixteen3DSectionHdr" ) );
                hdr->SetFont( secFnt );
                hdr->SetBackgroundColour( uiPal.surfaceBg );
                hdr->SetForegroundColour( uiPal.textSecondary );
                m_layersOuterSizer->Add( hdr, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );
            };

    appendSectionHeader( "板层与工艺", false );

    {
        std::vector<Lixteen3DPresetGrid::Chip> chips;
        constexpr int count = static_cast<int>( sizeof( kBoardFinishPresets ) / sizeof( kBoardFinishPresets[0] ) );
        chips.reserve( count );
        for( int i = 0; i < count; ++i )
        {
            const LixteenBoardFinishPreset& p = kBoardFinishPresets[i];
            Lixteen3DPresetGrid::Chip       c;
            c.label   = wxString::FromUTF8( p.shortLabelUtf8 );
            c.dotTop  = p.mask.ToColour();
            c.dotBot  = c.dotTop;
            c.tooltip = wxString::FromUTF8( "一键切换：" ) + wxString::FromUTF8( p.menuLabelUtf8 );
            chips.push_back( std::move( c ) );
        }
        m_boardPresetStrip = new Lixteen3DPresetGrid( m_windowLayers, 3, std::move( chips ),
                                                      [this]( int aIdx ) { applyBoardFinishPreset( aIdx ); } );
        m_layersOuterSizer->Add( m_boardPresetStrip, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );
    }

    m_envOuterSizer->Clear( true );

    auto appendLayer =
            [&]( const std::unique_ptr<APPEARANCE_SETTING_3D>& aSetting )
            {
                wxBoxSizer* sizer = new wxBoxSizer( wxHORIZONTAL );
                int         layer = aSetting->m_Id;

                aSetting->m_Visible = visibleLayers.test( layer );

                if( colors.count( layer ) )
                {
                    COLOR_SWATCH* swatch = new COLOR_SWATCH( m_windowLayers, colors[ layer ], layer,
                                                             COLOR4D::WHITE, defaultColors[ layer ],
                                                             SWATCH_SMALL, true );
                    swatch->SetDrawBorder( true );
                    swatch->SetToolTip( wxString::FromUTF8( "单击快速选择配色预设或自定义颜色" ) );
                    swatch->SetClickCallback(
                            [this, swatch, layer]()
                            {
                                openColorQuickMenu( swatch, layer );
                            } );

                    sizer->Add( swatch, 0,  wxALIGN_CENTER_VERTICAL, 0 );
                    swatchWidth = std::max( swatchWidth, swatch->GetBestSize().x );
                    aSetting->m_Ctl_color = swatch;

                    swatch->Bind( COLOR_SWATCH_CHANGED,
                            [this]( wxCommandEvent& event )
                            {
                                auto swatch = static_cast<COLOR_SWATCH*>( event.GetEventObject() );
                                onColorSwatchChanged( swatch );

                                passOnFocus();
                            } );
                }
                else
                {
                    sizer->AddSpacer( swatchWidth  );
                }

                sizer->AddSpacer( FromDIP( 6 ) );

                wxString     layerName = aSetting->GetLabel();
                PCB_LAYER_ID boardLayer = Map3DLayerToPCBLayer( layer );

                if( boardLayer != UNDEFINED_LAYER )
                    layerName = m_frame->GetBoard()->GetLayerName( boardLayer );

                wxStaticText* label = new wxStaticText( m_windowLayers, layer, layerName );
                label->SetFont( rowFnt );
                label->SetBackgroundColour( uiPal.surfaceBg );
                label->SetForegroundColour( uiPal.textPrimary );
                label->Wrap( -1 );
                label->SetToolTip( aSetting->GetTooltip() );

                if( layer == LAYER_3D_BACKGROUND_TOP || layer == LAYER_3D_BACKGROUND_BOTTOM )
                {
                    sizer->AddSpacer( visToggleWidth );
                    label->SetCursor( wxCursor( wxCURSOR_HAND ) );
                    label->SetToolTip( wxString::FromUTF8( "单击快速选择背景预设或自定义颜色" ) );
                    COLOR_SWATCH* bgSwatch = aSetting->m_Ctl_color;
                    label->Bind( wxEVT_LEFT_UP,
                            [this, bgSwatch, layer]( wxMouseEvent& )
                            {
                                openColorQuickMenu( bgSwatch, layer );
                            } );
                }
                else
                {
                    BITMAP_TOGGLE* btn_visible = new BITMAP_TOGGLE( m_windowLayers, layer,
                                                                    KiBitmapBundle( BITMAPS::visibility ),
                                                                    KiBitmapBundle( BITMAPS::visibility_off ),
                                                                    aSetting->m_Visible );

                    btn_visible->Bind( TOGGLE_CHANGED,
                            [this]( wxCommandEvent& aEvent )
                            {
                                int id = static_cast<wxWindow*>( aEvent.GetEventObject() )->GetId();
                                bool isVisible = aEvent.GetInt();
                                OnLayerVisibilityChanged( id, isVisible );

                                passOnFocus();
                            } );

                    wxString tip;
                    tip.Printf( _( "Show or hide %s" ), aSetting->GetLabel().Lower() );
                    btn_visible->SetToolTip( tip );

                    aSetting->m_Ctl_visibility = btn_visible;
                    visToggleWidth = std::max( visToggleWidth, btn_visible->GetBestSize().x );
                    sizer->Add( btn_visible, 0, wxALIGN_CENTER_VERTICAL, 0 );
                }

                sizer->AddSpacer( FromDIP( 6 ) );
                sizer->Add( label, 0, wxALIGN_CENTER_VERTICAL, 0 );

                m_layersOuterSizer->Add( sizer, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 10 ) );
                m_layersOuterSizer->AddSpacer( FromDIP( 4 ) );
            };

    static const char* kSectionTitles[3] = { "元器件模型", "丝印与标注", "视图与背景" };
    int                sectionIdx        = 0;

    for( const APPEARANCE_SETTING_3D& s_setting : s_layerSettings )
    {
        m_layerSettings.emplace_back( std::make_unique<APPEARANCE_SETTING_3D>( s_setting ) );
        std::unique_ptr<APPEARANCE_SETTING_3D>& setting = m_layerSettings.back();

        if( setting->m_Spacer )
        {
            if( sectionIdx < 3 )
                appendSectionHeader( kSectionTitles[sectionIdx++], true );
            else
                m_layersOuterSizer->AddSpacer( m_pointSize );
        }
        else if( setting->m_Id >= LAYER_3D_USER_1 && setting->m_Id <= LAYER_3D_USER_45 )
        {
            if( enabled.test( Map3DLayerToPCBLayer( setting->m_Id ) ) )
                appendLayer( setting );
        }
        else
        {
            appendLayer( setting );
        }

        m_layerSettingsMap[setting->m_Id] = setting.get();
    }

    {
        std::vector<Lixteen3DPresetGrid::Chip> bgChips;
        constexpr int count = static_cast<int>( sizeof( kBgPresets ) / sizeof( kBgPresets[0] ) );
        bgChips.reserve( count );
        for( int i = 0; i < count; ++i )
        {
            const LixteenBgPreset&    p = kBgPresets[i];
            Lixteen3DPresetGrid::Chip c;
            c.label    = wxString::FromUTF8( p.shortLabelUtf8 );
            c.dotTop   = p.top.ToColour();
            c.dotBot   = p.bot.ToColour();
            c.gradient = true;
            c.tooltip  = wxString::FromUTF8( "一键切换背景：" ) + wxString::FromUTF8( p.menuLabelUtf8 );
            bgChips.push_back( std::move( c ) );
        }
        m_bgPresetStrip = new Lixteen3DPresetGrid( m_windowLayers, 4, std::move( bgChips ),
                                                   [this]( int aIdx ) { applyBackgroundPreset( aIdx ); } );
        m_layersOuterSizer->AddSpacer( FromDIP( 4 ) );
        m_layersOuterSizer->Add( m_bgPresetStrip, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );
    }

    // ---- Lixteen Rigid-Flex / FPC 3D Bend Simulation & Video Export Section ----
    {
        appendSectionHeader( "软板与 3D 弯折仿真", true );

        auto* flexBox = new wxBoxSizer( wxVERTICAL );
        const wxFont rfFont = LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -1.0 );

        // Measure 4-CJK-char label width dynamically so "折叠进度" etc. never clip at any DPI/font scale.
        int flexLblW = FromDIP( 62 );
        {
            wxInfoDC mdc( m_windowLayers );
            mdc.SetFont( rfFont );
            for( const char* sample : { "板卡模式", "弯折形态", "曲线分段", "折叠进度" } )
            {
                int tw = 0, th = 0;
                mdc.GetTextExtent( wxString::FromUTF8( sample ), &tw, &th );
                flexLblW = std::max( flexLblW, tw + FromDIP( 6 ) );
            }
        }

        auto addFlexRow = [&]( const char* aLbl, wxWindow* aCtrl )
        {
            auto* r = new wxBoxSizer( wxHORIZONTAL );
            auto* st = new wxStaticText( m_windowLayers, wxID_ANY, wxString::FromUTF8( aLbl ),
                                         wxDefaultPosition, wxSize( flexLblW, -1 ) );
            st->SetFont( rfFont );
            st->SetForegroundColour( uiPal.textSecondary );
            aCtrl->SetMinSize( wxSize( 0, -1 ) );
            r->Add( st, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
            r->Add( aCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL );
            flexBox->Add( r, 0, wxEXPAND | wxBOTTOM, FromDIP( 4 ) );
        };

        wxArrayString modeChoices;
        modeChoices.Add( wxString::FromUTF8( "标准刚性板" ) );
        modeChoices.Add( wxString::FromUTF8( "纯 FPC 排线" ) );
        modeChoices.Add( wxString::FromUTF8( "软硬结合板" ) );
        m_chFlexMode = new wxChoice( m_windowLayers, wxID_ANY, wxDefaultPosition, wxDefaultSize, modeChoices );
        m_chFlexMode->SetFont( rfFont );
        m_chFlexMode->SetToolTip( wxString::FromUTF8( "切换刚性板、纯 FPC 柔性排线或软硬结合板 3D 仿真模式" ) );
        m_chFlexMode->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            if( m_syncingFlexUi ) return;
            auto cfg = m_frame->GetAdapter().GetRigidFlexConfig();
            const int sel = m_chFlexMode->GetSelection();
            cfg.board_mode = static_cast<lixteen::pcb::FlexBoardMode>( std::clamp( sel, 0, 2 ) );
            cfg.enabled    = ( cfg.board_mode != lixteen::pcb::FlexBoardMode::RigidOnly );
            if( cfg.enabled && cfg.regions.empty() )
            {
                double x0, y0, x1, y1;
                m_frame->GetAdapter().GetBoardBBoxMm( x0, y0, x1, y1 );
                const double tMm = m_frame->GetBoard()
                                           ? pcbIUScale.IUTomm( m_frame->GetBoard()->GetDesignSettings().GetBoardThickness() )
                                           : 1.60;
                cfg = lixteen::pcb::MakePresetRigidFlexConfig(
                        cfg.board_mode == lixteen::pcb::FlexBoardMode::PureFpc ? "pure_fpc_zif" : "rigid_flex_4r2f",
                        x0, y0, x1, y1, tMm );
            }
            m_frame->GetAdapter().SetRigidFlexConfig( cfg, true );
            SyncRigidFlexFoldUi( m_frame->GetAdapter().GetRigidFlexFoldRatio(), m_frame->IsBendAnimationRunning() );
            m_frame->Redraw();
            passOnFocus();
        } );
        addFlexRow( "板卡模式", m_chFlexMode );

        wxArrayString curveChoices;
        curveChoices.Add( wxString::FromUTF8( "整段圆弧" ) );
        curveChoices.Add( wxString::FromUTF8( "S 型双弧" ) );
        curveChoices.Add( wxString::FromUTF8( "U 型 180° 环" ) );
        curveChoices.Add( wxString::FromUTF8( "分段折弯" ) );
        m_chFlexCurve = new wxChoice( m_windowLayers, wxID_ANY, wxDefaultPosition, wxDefaultSize, curveChoices );
        m_chFlexCurve->SetFont( rfFont );
        m_chFlexCurve->SetToolTip( wxString::FromUTF8( "选择软板弯折形态：整段自然大弧 / S 型平行错层 / U 型 180° 环 / 多段折弯" ) );
        m_chFlexCurve->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            if( m_syncingFlexUi ) return;
            auto cfg = m_frame->GetAdapter().GetRigidFlexConfig();
            cfg.curve_profile = static_cast<lixteen::pcb::BendCurveProfile>( std::clamp( m_chFlexCurve->GetSelection(), 0, 3 ) );
            m_frame->GetAdapter().SetRigidFlexConfig( cfg, true );
            SyncRigidFlexFoldUi( m_frame->GetAdapter().GetRigidFlexFoldRatio(), m_frame->IsBendAnimationRunning() );
            m_frame->Redraw();
            passOnFocus();
        } );
        addFlexRow( "弯折形态", m_chFlexCurve );

        wxArrayString subChoices;
        subChoices.Add( wxString::FromUTF8( "12 段 (折面)" ) );
        subChoices.Add( wxString::FromUTF8( "24 段 (标准)" ) );
        subChoices.Add( wxString::FromUTF8( "36 段 (高精)" ) );
        subChoices.Add( wxString::FromUTF8( "48 段 (顺滑)" ) );
        m_chFlexSubdiv = new wxChoice( m_windowLayers, wxID_ANY, wxDefaultPosition, wxDefaultSize, subChoices );
        m_chFlexSubdiv->SetFont( rfFont );
        m_chFlexSubdiv->SetToolTip( wxString::FromUTF8( "控制弯折弧面网格细分精度（段数越高圆弧越顺滑）" ) );
        m_chFlexSubdiv->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            if( m_syncingFlexUi ) return;
            static constexpr int kSub[4] = { 12, 24, 36, 48 };
            auto cfg = m_frame->GetAdapter().GetRigidFlexConfig();
            cfg.bend_subdivisions = kSub[std::clamp( m_chFlexSubdiv->GetSelection(), 0, 3 )];
            m_frame->GetAdapter().SetRigidFlexConfig( cfg, true );
            m_frame->Redraw();
            passOnFocus();
        } );
        addFlexRow( "曲线分段", m_chFlexSubdiv );

        // Fold slider row
        auto* slRow = new wxBoxSizer( wxHORIZONTAL );
        auto* slLbl = new wxStaticText( m_windowLayers, wxID_ANY, wxString::FromUTF8( "折叠进度" ),
                                        wxDefaultPosition, wxSize( flexLblW, -1 ) );
        slLbl->SetFont( rfFont );
        slLbl->SetForegroundColour( uiPal.textSecondary );
        m_slFlexFold = new wxSlider( m_windowLayers, wxID_ANY, 75, 0, 100 );
        m_slFlexFold->SetMinSize( wxSize( FromDIP( 48 ), -1 ) );
        int pctW = FromDIP( 36 );
        {
            wxInfoDC mdc( m_windowLayers );
            mdc.SetFont( rfFont );
            int tw = 0, th = 0;
            mdc.GetTextExtent( wxS( "100%" ), &tw, &th );
            pctW = std::max( pctW, tw + FromDIP( 4 ) );
        }
        m_txtFlexFoldPct = new wxStaticText( m_windowLayers, wxID_ANY, wxS( "75%" ),
                                             wxDefaultPosition, wxSize( pctW, -1 ), wxALIGN_RIGHT );
        m_txtFlexFoldPct->SetFont( rfFont );
        m_txtFlexFoldPct->SetForegroundColour( uiPal.textPrimary );
        m_slFlexFold->Bind( wxEVT_SLIDER, [this]( wxCommandEvent& )
        {
            if( m_syncingFlexUi ) return;
            m_frame->SetBendFoldRatio( static_cast<double>( m_slFlexFold->GetValue() ) / 100.0, true );
        } );
        slRow->Add( slLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
        slRow->Add( m_slFlexFold, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
        slRow->Add( m_txtFlexFoldPct, 0, wxALIGN_CENTER_VERTICAL );
        flexBox->Add( slRow, 0, wxEXPAND | wxBOTTOM, FromDIP( 4 ) );

        // Quick 0% / 100% / Play Animation row (wxBU_EXACTFIT + MinWidth=0 avoids Win32 88px overflow)
        auto* animRow = new wxBoxSizer( wxHORIZONTAL );
        m_btnFlexPlay = new wxButton( m_windowLayers, wxID_ANY, wxString::FromUTF8( "▶ 播放" ),
                                      wxDefaultPosition, FromDIP( wxSize( -1, 24 ) ), wxBU_EXACTFIT );
        m_btnFlexPlay->SetFont( rfFont );
        m_btnFlexPlay->SetMinSize( wxSize( 0, FromDIP( 24 ) ) );
        auto* btnFlat = new wxButton( m_windowLayers, wxID_ANY, wxString::FromUTF8( "展平" ),
                                      wxDefaultPosition, FromDIP( wxSize( -1, 24 ) ), wxBU_EXACTFIT );
        btnFlat->SetFont( rfFont );
        btnFlat->SetMinSize( wxSize( 0, FromDIP( 24 ) ) );
        auto* btnFold = new wxButton( m_windowLayers, wxID_ANY, wxString::FromUTF8( "弯折" ),
                                      wxDefaultPosition, FromDIP( wxSize( -1, 24 ) ), wxBU_EXACTFIT );
        btnFold->SetFont( rfFont );
        btnFold->SetMinSize( wxSize( 0, FromDIP( 24 ) ) );

        m_btnFlexPlay->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            if( m_frame->IsBendAnimationRunning() )
            {
                m_frame->StopBendAnimation();
            }
            else
            {
                const bool pingPong = ( !m_chFlexAnimMode || m_chFlexAnimMode->GetSelection() == 0 );
                static constexpr double kSpd[3] = { 0.5, 1.0, 1.8 };
                const double spd = m_chFlexAnimSpeed ? kSpd[std::clamp( m_chFlexAnimSpeed->GetSelection(), 0, 2 )] : 1.0;
                m_frame->StartBendAnimation( pingPong, spd, false );
            }
            passOnFocus();
        } );
        btnFlat->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { m_frame->SetBendFoldRatio( 0.0, true ); passOnFocus(); } );
        btnFold->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { m_frame->SetBendFoldRatio( 1.0, true ); passOnFocus(); } );

        animRow->Add( m_btnFlexPlay, 5, wxEXPAND | wxRIGHT, FromDIP( 4 ) );
        animRow->Add( btnFlat, 3, wxEXPAND | wxRIGHT, FromDIP( 4 ) );
        animRow->Add( btnFold, 3, wxEXPAND );
        flexBox->Add( animRow, 0, wxEXPAND | wxBOTTOM, FromDIP( 4 ) );

        // Animation mode & speed + Export Video row
        auto* optRow = new wxBoxSizer( wxHORIZONTAL );
        wxArrayString amChoices;
        amChoices.Add( wxString::FromUTF8( "往返循环" ) );
        amChoices.Add( wxString::FromUTF8( "单次 0→100%" ) );
        m_chFlexAnimMode = new wxChoice( m_windowLayers, wxID_ANY, wxDefaultPosition, wxDefaultSize, amChoices );
        m_chFlexAnimMode->SetFont( rfFont );
        m_chFlexAnimMode->SetMinSize( wxSize( 0, -1 ) );
        m_chFlexAnimMode->SetSelection( 0 );

        wxArrayString spChoices;
        spChoices.Add( wxS( "0.5x" ) );
        spChoices.Add( wxS( "1.0x" ) );
        spChoices.Add( wxS( "1.8x" ) );
        m_chFlexAnimSpeed = new wxChoice( m_windowLayers, wxID_ANY, wxDefaultPosition, wxDefaultSize, spChoices );
        m_chFlexAnimSpeed->SetFont( rfFont );
        m_chFlexAnimSpeed->SetMinSize( wxSize( 0, -1 ) );
        m_chFlexAnimSpeed->SetSelection( 1 );

        auto syncAnimOpt = [this]( wxCommandEvent& )
        {
            static constexpr double kSpd[3] = { 0.5, 1.0, 1.8 };
            const bool pingPong = ( m_chFlexAnimMode->GetSelection() == 0 );
            const double spd = kSpd[std::clamp( m_chFlexAnimSpeed->GetSelection(), 0, 2 )];
            m_frame->SetBendAnimOptions( pingPong, spd );
        };
        m_chFlexAnimMode->Bind( wxEVT_CHOICE, syncAnimOpt );
        m_chFlexAnimSpeed->Bind( wxEVT_CHOICE, syncAnimOpt );

        optRow->Add( m_chFlexAnimMode, 3, wxEXPAND | wxRIGHT, FromDIP( 4 ) );
        optRow->Add( m_chFlexAnimSpeed, 2, wxEXPAND );
        flexBox->Add( optRow, 0, wxEXPAND | wxBOTTOM, FromDIP( 5 ) );

        auto* btnExportVid = new wxButton( m_windowLayers, wxID_ANY,
                                           wxString::FromUTF8( "导出弯折视频 (MP4/AVI)" ),
                                           wxDefaultPosition, FromDIP( wxSize( -1, 26 ) ), wxBU_EXACTFIT );
        btnExportVid->SetFont( rfFont );
        btnExportVid->SetMinSize( wxSize( 0, FromDIP( 26 ) ) );
        btnExportVid->SetToolTip( wxString::FromUTF8( "导出软硬结合板 3D 弯折动画视频 (MP4 / AVI)" ) );
        btnExportVid->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            m_frame->LaunchExportBendVideoDialog();
            passOnFocus();
        } );
        flexBox->Add( btnExportVid, 0, wxEXPAND | wxBOTTOM, FromDIP( 5 ) );

        // Visibility & Auto-play checkboxes
        m_cbFlexAutoPlay = new wxCheckBox( m_windowLayers, wxID_ANY, wxString::FromUTF8( "打开 3D 自动播放弯折" ) );
        m_cbFlexAutoPlay->SetToolTip( wxString::FromUTF8( "打开 3D 预览时自动播放软板弯折动画" ) );
        m_cbFlexStiff    = new wxCheckBox( m_windowLayers, wxID_ANY, wxString::FromUTF8( "显示补强板 (PI/FR4/金属)" ) );
        m_cbFlexStiff->SetToolTip( wxString::FromUTF8( "显示 PI / FR4 / 不锈钢片 / 铝片补强板" ) );
        m_cbFlexPsa      = new wxCheckBox( m_windowLayers, wxID_ANY, wxString::FromUTF8( "显示 3M 背胶层 (PSA)" ) );
        m_cbFlexGuide    = new wxCheckBox( m_windowLayers, wxID_ANY, wxString::FromUTF8( "显示弯折区域与中线" ) );

        auto bindFlexCb = [&]( wxCheckBox* cb, bool lixteen::pcb::RigidFlexConfig::* mem )
        {
            cb->SetFont( rfFont );
            cb->SetMinSize( wxSize( 0, -1 ) );
            cb->SetForegroundColour( uiPal.textPrimary );
            cb->Bind( wxEVT_CHECKBOX, [this, cb, mem]( wxCommandEvent& )
            {
                if( m_syncingFlexUi ) return;
                auto cfg = m_frame->GetAdapter().GetRigidFlexConfig();
                cfg.*mem = cb->GetValue();
                m_frame->GetAdapter().SetRigidFlexConfig( cfg, true );
                m_frame->Redraw();
                passOnFocus();
            } );
            flexBox->Add( cb, 0, wxEXPAND | wxBOTTOM, FromDIP( 3 ) );
        };
        bindFlexCb( m_cbFlexAutoPlay, &lixteen::pcb::RigidFlexConfig::auto_play_on_3d_open );
        bindFlexCb( m_cbFlexStiff,    &lixteen::pcb::RigidFlexConfig::show_stiffeners_3d );
        bindFlexCb( m_cbFlexPsa,      &lixteen::pcb::RigidFlexConfig::show_psa_3d );
        bindFlexCb( m_cbFlexGuide,    &lixteen::pcb::RigidFlexConfig::show_bend_overlay );

        m_txtFlexRmin = new wxStaticText( m_windowLayers, wxID_ANY, wxEmptyString );
        m_txtFlexRmin->SetFont( rfFont );
        m_txtFlexRmin->SetMinSize( wxSize( 0, -1 ) );
        m_txtFlexRmin->SetForegroundColour( uiPal.textSecondary );
        flexBox->Add( m_txtFlexRmin, 0, wxEXPAND | wxTOP, FromDIP( 2 ) );

        m_layersOuterSizer->Add( flexBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );
    }

    refreshQuickPresetStrips();
    SyncRigidFlexFoldUi( m_frame->GetAdapter().GetRigidFlexFoldRatio(), m_frame->IsBendAnimationRunning() );
    layoutScrolledLayers();
    m_sizerOuter->Layout();
}


void APPEARANCE_CONTROLS_3D::SyncRigidFlexFoldUi( double aFoldRatio, bool aAnimRunning )
{
    if( !m_chFlexMode )
        return;

    m_syncingFlexUi = true;
    const auto& adapter = m_frame->GetAdapter();
    const auto& cfg     = adapter.GetRigidFlexConfig();
    const bool  active  = adapter.IsRigidFlexActive();

    m_chFlexMode->SetSelection( static_cast<int>( cfg.board_mode ) );
    if( m_chFlexCurve )
    {
        m_chFlexCurve->SetSelection( static_cast<int>( cfg.curve_profile ) );
        m_chFlexCurve->Enable( active );
    }
    if( m_chFlexSubdiv )
    {
        int idx = 1;
        if( cfg.bend_subdivisions <= 14 ) idx = 0;
        else if( cfg.bend_subdivisions <= 28 ) idx = 1;
        else if( cfg.bend_subdivisions <= 40 ) idx = 2;
        else idx = 3;
        m_chFlexSubdiv->SetSelection( idx );
        m_chFlexSubdiv->Enable( active );
    }
    const int pct = std::clamp( static_cast<int>( std::lround( aFoldRatio * 100.0 ) ), 0, 100 );
    if( m_slFlexFold )
    {
        m_slFlexFold->SetValue( pct );
        m_slFlexFold->Enable( active );
    }
    if( m_txtFlexFoldPct )
        m_txtFlexFoldPct->SetLabel( wxString::Format( wxS( "%d%%" ), pct ) );
    if( m_btnFlexPlay )
    {
        m_btnFlexPlay->SetLabel( wxString::FromUTF8( aAnimRunning ? "⏸ 暂停" : "▶ 播放" ) );
        m_btnFlexPlay->Enable( active );
    }
    if( m_cbFlexAutoPlay ) { m_cbFlexAutoPlay->SetValue( cfg.auto_play_on_3d_open ); m_cbFlexAutoPlay->Enable( active ); }
    if( m_cbFlexStiff )    { m_cbFlexStiff->SetValue( cfg.show_stiffeners_3d );      m_cbFlexStiff->Enable( active ); }
    if( m_cbFlexPsa )      { m_cbFlexPsa->SetValue( cfg.show_psa_3d );               m_cbFlexPsa->Enable( active ); }
    if( m_cbFlexGuide )    { m_cbFlexGuide->SetValue( cfg.show_bend_overlay );       m_cbFlexGuide->Enable( active ); }
    if( m_txtFlexRmin )
    {
        if( !active )
            m_flexRminRaw = wxString::FromUTF8( "切换到 FPC 或软硬结合板可启用弯折仿真" );
        else if( !adapter.HasNonZeroRigidFlexBend() )
            m_flexRminRaw = wxString::FromUTF8( "当前：0% 展平态 · 拖动滑块或点播放体验弯折" );
        else
            m_flexRminRaw = wxString::Format( wxString::FromUTF8( "当前最小曲率半径 Rmin = %.2f mm" ),
                                              adapter.GetRigidFlexSolver().MinCurvatureRadiusMm() );
        m_txtFlexRmin->SetLabel( m_flexRminRaw );
        if( m_windowLayers )
        {
            const int cw = m_windowLayers->GetClientSize().x;
            if( cw > FromDIP( 130 ) )
                m_txtFlexRmin->Wrap( cw - FromDIP( 20 ) );
        }
    }
    m_syncingFlexUi = false;
    layoutScrolledLayers();
}


void APPEARANCE_CONTROLS_3D::UpdateLayerCtls()
{
    EDA_3D_VIEWER_SETTINGS*   cfg = m_frame->GetAdapter().m_Cfg;
    std::bitset<LAYER_3D_END> visibleLayers = m_frame->GetAdapter().GetVisibleLayers();
    std::map<int, COLOR4D>    colors = m_frame->GetAdapter().GetLayerColors();

    for( std::unique_ptr<APPEARANCE_SETTING_3D>& setting : m_layerSettings )
    {
        if( setting->m_Spacer )
            continue;

        if( setting->m_Ctl_visibility )
            setting->m_Ctl_visibility->SetValue( visibleLayers.test( setting->m_Id ) );

        if( setting->m_Ctl_color )
        {
            setting->m_Ctl_color->SetSwatchColor( colors[ setting->m_Id ], false );
            setting->m_Ctl_color->SetReadOnly( false );
        }
    }

    if( cfg )
    {
        m_cbUseBoardStackupColors->SetValue( cfg->m_UseStackupColors );
        m_cbUseBoardEditorCopperColors->SetValue( cfg->m_Render.use_board_editor_copper_colors );
    }

    refreshQuickPresetStrips();
    SyncRigidFlexFoldUi( m_frame->GetAdapter().GetRigidFlexFoldRatio(), m_frame->IsBendAnimationRunning() );
}


void APPEARANCE_CONTROLS_3D::rebuildLayerPresetsWidget( bool aReset )
{
    m_presetsLabel->SetLabel( wxString::Format( _( "Presets (%s+Tab):" ),
                                                KeyNameFromKeyCode( PRESET_SWITCH_KEY ) ) );

    m_cbLayerPresets->Clear();

    // Build the layers preset list.

    m_cbLayerPresets->Append( _( "Follow PCB Editor" ) );
    m_cbLayerPresets->Append( _( "Follow PCB Plot Settings" ) );

    if( !m_frame->GetAdapter().m_Cfg->m_LayerPresets.empty() )
        m_cbLayerPresets->Append( wxT( "---" ) );

    for( const LAYER_PRESET_3D& preset : m_frame->GetAdapter().m_Cfg->m_LayerPresets )
        m_cbLayerPresets->Append( preset.name );

    m_cbLayerPresets->Append( wxT( "---" ) );
    m_cbLayerPresets->Append( _( "Save preset..." ) );
    m_cbLayerPresets->Append( _( "Delete preset..." ) );

    if( aReset )
        updateLayerPresetWidget( m_frame->GetAdapter().m_Cfg->m_CurrentPreset );
}


void APPEARANCE_CONTROLS_3D::syncLayerPresetSelection()
{
    m_frame->GetAdapter().m_Cfg->m_CurrentPreset = wxEmptyString;

    std::vector<LAYER_PRESET_3D>& presets = m_frame->GetAdapter().m_Cfg->m_LayerPresets;
    std::bitset<LAYER_3D_END>     visibleLayers = m_frame->GetAdapter().GetVisibleLayers();
    std::map<int, COLOR4D>        colors = m_frame->GetAdapter().GetLayerColors();

    auto it = std::find_if(
            presets.begin(), presets.end(),
            [&]( const LAYER_PRESET_3D& aPreset )
            {
                if( aPreset.name.Lower() == _( "legacy colors" ) && m_cbUseBoardStackupColors->GetValue() )
                    return false;

                for( int layer = LAYER_3D_BOARD; layer < LAYER_3D_END; ++layer )
                {
                    if( aPreset.layers.test( layer ) != visibleLayers.test( layer ) )
                        return false;
                }

                for( int layer : { LAYER_FP_REFERENCES, LAYER_FP_VALUES, LAYER_FP_TEXT } )
                {
                    if( aPreset.layers.test( layer ) != visibleLayers.test( layer ) )
                        return false;
                }

                for( int layer = LAYER_3D_START + 1; layer < LAYER_3D_END; ++layer )
                {
                    auto it1 = aPreset.colors.find( layer );
                    auto it2 = colors.find( layer );

                    if( it1 != aPreset.colors.end() && it2 != colors.end() && *it1 != *it2 )
                        return false;
                }

                return true;
            } );

    if( it != presets.end() )
    {
        m_frame->GetAdapter().m_Cfg->m_CurrentPreset = it->name;
        m_cbLayerPresets->SetStringSelection( it->name );
    }
    else
    {
        m_cbLayerPresets->SetSelection( m_cbLayerPresets->GetCount() - 3 ); // separator
    }
}


void APPEARANCE_CONTROLS_3D::updateLayerPresetWidget( const wxString& aName )
{
    if( aName == FOLLOW_PCB )
        m_cbLayerPresets->SetSelection( 0 );
    else if( aName == FOLLOW_PLOT_SETTINGS )
        m_cbLayerPresets->SetSelection( 1 );
    else if( !m_cbLayerPresets->SetStringSelection( aName ) )
        m_cbLayerPresets->SetSelection( m_cbLayerPresets->GetCount() - 3 ); // separator
}


void APPEARANCE_CONTROLS_3D::onLayerPresetChanged( wxCommandEvent& aEvent )
{
    EDA_3D_VIEWER_SETTINGS*   cfg = m_frame->GetAdapter().m_Cfg;
    int                       count = m_cbLayerPresets->GetCount();
    int                       index = m_cbLayerPresets->GetSelection();
    wxString                  name;

    auto resetSelection =
            [&]()
            {
                updateLayerPresetWidget( cfg->m_CurrentPreset );
            };

    if( index == 0 )
    {
        doApplyLayerPreset( FOLLOW_PCB );
    }
    else if( index == 1 )
    {
        doApplyLayerPreset( FOLLOW_PLOT_SETTINGS );
    }
    else if( index == count - 2 )
    {
        wxTextEntryDialog dlg( wxGetTopLevelParent( this ), _( "Layer preset name:" ),
                               _( "Save Layer Preset" ) );

        if( dlg.ShowModal() != wxID_OK )
        {
            resetSelection();
            return;
        }

        std::bitset<LAYER_3D_END> visibleLayers = m_frame->GetAdapter().GetVisibleLayers();
        std::map<int, COLOR4D>    colors = m_frame->GetAdapter().GetLayerColors();

        name = dlg.GetValue();

        if( LAYER_PRESET_3D* preset = cfg->FindPreset( name ) )
        {
            if( !IsOK( wxGetTopLevelParent( this ), _( "Overwrite existing preset?" ) ) )
            {
                resetSelection();
                return;
            }

            preset->layers = visibleLayers;
            preset->colors = colors;
            m_cbLayerPresets->SetSelection( m_cbLayerPresets->FindString( name ) );
        }
        else
        {
            cfg->m_LayerPresets.emplace_back( name, visibleLayers, colors );
            rebuildLayerPresetsWidget( false );
            m_cbLayerPresets->SetStringSelection( name );
        }

        cfg->m_CurrentPreset = name;
        m_presetMRU.Insert( name, 0 );

        return;
    }
    else if( index == count - 1 )
    {
        wxArrayString              headers;
        std::vector<wxArrayString> items;

        headers.Add( _( "Presets" ) );

        for( LAYER_PRESET_3D& preset : cfg->m_LayerPresets )
        {
            wxArrayString item;
            item.Add( preset.name );
            items.emplace_back( item );
        }

        EDA_LIST_DIALOG dlg( m_frame, _( "Delete Preset" ), headers, items );
        dlg.SetListLabel( _( "Select preset:" ) );

        if( dlg.ShowModal() == wxID_OK )
        {
            name = dlg.GetTextSelection();

            if( m_cbLayerPresets->FindString( name ) != wxNOT_FOUND )
                m_cbLayerPresets->Delete( m_cbLayerPresets->FindString( name ) );

            std::erase_if( cfg->m_LayerPresets,
                    [name]( const LAYER_PRESET_3D& preset )
                    {
                        return preset.name == name;
                    } );

            if( cfg->m_CurrentPreset == name )
                cfg->m_CurrentPreset = wxEmptyString;

            if( m_presetMRU.Index( name ) >= 0 )
                m_presetMRU.Remove( name );
        }

        resetSelection();
        return;
    }
    else if( m_cbLayerPresets->GetString( index ) == wxT( "---" ) )
    {
        // Separator: reject the selection
        resetSelection();
        return;
    }
    else
    {
        doApplyLayerPreset( m_cbLayerPresets->GetStringSelection() );
    }

    // Move to front of MRU list
    if( m_presetMRU.Index( name ) != wxNOT_FOUND )
        m_presetMRU.Remove( name );

    m_presetMRU.Insert( name, 0 );

    passOnFocus();
}


void APPEARANCE_CONTROLS_3D::doApplyLayerPreset( const wxString& aPresetName )
{
    BOARD_ADAPTER& adapter = m_frame->GetAdapter();

    if( aPresetName == FOLLOW_PCB || aPresetName == FOLLOW_PLOT_SETTINGS )
    {
        adapter.m_Cfg->m_CurrentPreset = aPresetName;
        adapter.SetVisibleLayers( adapter.GetVisibleLayers() );
    }
    else if( LAYER_PRESET_3D* preset = adapter.m_Cfg->FindPreset( aPresetName ) )
    {
        adapter.m_Cfg->m_CurrentPreset = aPresetName;
        adapter.SetVisibleLayers( preset->layers );
        adapter.SetLayerColors( preset->colors );

        if( preset->name.Lower() == _( "legacy colors" ) )
            adapter.m_Cfg->m_UseStackupColors = false;
    }
    else
    {
        return;
    }

    UpdateLayerCtls();
    m_frame->NewDisplay( true );
}


void APPEARANCE_CONTROLS_3D::rebuildViewportsWidget()
{
    m_viewportsLabel->SetLabel( wxString::Format( _( "Viewports (%s+Tab):" ),
                                                  KeyNameFromKeyCode( VIEWPORT_SWITCH_KEY ) ) );

    m_cbViewports->Clear();

    for( std::pair<const wxString, VIEWPORT3D>& pair : m_viewports )
        m_cbViewports->Append( pair.first, static_cast<void*>( &pair.second ) );

    m_cbViewports->Append( wxT( "---" ) );
    m_cbViewports->Append( _( "Save viewport..." ) );
    m_cbViewports->Append( _( "Delete viewport..." ) );

    m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 );
    m_lastSelectedViewport = nullptr;
}


void APPEARANCE_CONTROLS_3D::onViewportChanged( wxCommandEvent& aEvent )
{
    int count = m_cbViewports->GetCount();
    int index = m_cbViewports->GetSelection();

    if( index >= 0 && index < count - 3 )
    {
        VIEWPORT3D* viewport = static_cast<VIEWPORT3D*>( m_cbViewports->GetClientData( index ) );

        wxCHECK( viewport, /* void */ );

        doApplyViewport( *viewport );

        if( !viewport->name.IsEmpty() )
        {
            if( m_viewportMRU.Index( viewport->name ) != wxNOT_FOUND )
                m_viewportMRU.Remove( viewport->name );

            m_viewportMRU.Insert( viewport->name, 0 );
        }
    }
    else if( index == count - 2 )
    {
        // Save current state to new preset
        wxString name;

        wxTextEntryDialog dlg( wxGetTopLevelParent( this ), _( "Viewport name:" ),
                               _( "Save Viewport" ), name );

        if( dlg.ShowModal() != wxID_OK )
        {
            if( m_lastSelectedViewport )
                m_cbViewports->SetStringSelection( m_lastSelectedViewport->name );
            else
                m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 );

            return;
        }

        name = dlg.GetValue();
        bool exists = m_viewports.count( name );

        if( !exists )
        {
            m_viewports[name] = VIEWPORT3D( name, m_frame->GetCurrentCamera().GetViewMatrix() );

            index = m_cbViewports->Insert( name, index-1, static_cast<void*>( &m_viewports[name] ) );
        }
        else
        {
            m_viewports[name].matrix = m_frame->GetCurrentCamera().GetViewMatrix();
            index = m_cbViewports->FindString( name );

            if( m_viewportMRU.Index( name ) != wxNOT_FOUND )
                m_viewportMRU.Remove( name );
        }

        m_cbViewports->SetSelection( index );
        m_viewportMRU.Insert( name, 0 );

        return;
    }
    else if( index == count - 1 )
    {
        // Delete an existing viewport
        wxArrayString headers;
        std::vector<wxArrayString> items;

        headers.Add( _( "Viewports" ) );

        for( std::pair<const wxString, VIEWPORT3D>& pair : m_viewports )
        {
            wxArrayString item;
            item.Add( pair.first );
            items.emplace_back( item );
        }

        EDA_LIST_DIALOG dlg( m_frame, _( "Delete Viewport" ), headers, items );
        dlg.SetListLabel( _( "Select viewport:" ) );

        if( dlg.ShowModal() == wxID_OK )
        {
            wxString viewportName = dlg.GetTextSelection();
            int idx = m_cbViewports->FindString( viewportName );

            if( idx != wxNOT_FOUND )
            {
                m_viewports.erase( viewportName );
                m_cbViewports->Delete( idx );
            }

            if( m_viewportMRU.Index( viewportName ) != wxNOT_FOUND )
                m_viewportMRU.Remove( viewportName );
        }

        if( m_lastSelectedViewport )
            m_cbViewports->SetStringSelection( m_lastSelectedViewport->name );
        else
            m_cbViewports->SetSelection( m_cbViewports->GetCount() - 3 );

        return;
    }

    passOnFocus();
}


void APPEARANCE_CONTROLS_3D::onUpdateViewportsCb( wxUpdateUIEvent& aEvent )
{
    int count = m_cbViewports->GetCount();
    int index = m_cbViewports->GetSelection();

    if( index >= 0 && index < count - 3 )
    {
        VIEWPORT3D* viewport = static_cast<VIEWPORT3D*>( m_cbViewports->GetClientData( index ) );

        wxCHECK( viewport, /* void */ );

        if( m_frame->GetCurrentCamera().GetViewMatrix() != viewport->matrix )
            m_cbViewports->SetSelection( -1 );
    }
}


void APPEARANCE_CONTROLS_3D::doApplyViewport( const VIEWPORT3D& aViewport )
{
    m_frame->GetCurrentCamera().SetViewMatrix( aViewport.matrix );

    if( m_frame->GetAdapter().m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
        m_frame->GetCanvas()->Request_refresh();
    else
        m_frame->GetCanvas()->RenderRaytracingRequest();
}


void APPEARANCE_CONTROLS_3D::passOnFocus()
{
    m_focusOwner->SetFocus();
}
