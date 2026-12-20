/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

#include <panel_setup_pinmap.h>

#include <erc/erc.h>
#include <lixteen_theme_bridge.h>
#include <sch_edit_frame.h>
#include <schematic.h>
#include <widgets/paged_dialog.h>

#include <wx/button.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <memory>

namespace
{
// NC is checked separately by ERC; matrix covers the 11 active electrical pin types
constexpr int kPinMapCount = ELECTRICAL_PINTYPES_TOTAL - 1;

static const char* kPinTypeShortZh[kPinMapCount] = {
    "输入", "输出", "双向", "三态", "无源", "自由",
    "未指定", "电源入", "电源出", "集电极开路", "发射极开路"
};

static const char* kPinTypeFullZh[kPinMapCount] = {
    "输入引脚 (Input)",
    "输出引脚 (Output)",
    "双向引脚 (Bidirectional)",
    "三态引脚 (Tri-State)",
    "无源引脚 (Passive · 阻容/连接器)",
    "自由引脚 (Free · 任意连接)",
    "未指定类型 (Unspecified)",
    "电源输入 (Power Input · VCC/GND)",
    "电源输出 (Power Output · 稳压源)",
    "集电极开路 (Open Collector · 如 I2C)",
    "发射极开路 (Open Emitter)"
};

static const char* kPinTypeBadgeCode[kPinMapCount] = {
    "IN", "OUT", "BI", "3S", "PAS", "FREE", "UNS", "P-IN", "P-OUT", "OC", "OE"
};

static wxString ExplainPinPairZh( int aRow, int aCol, PIN_ERROR aErr )
{
    const int r = std::max( aRow, aCol );
    const int c = std::min( aRow, aCol );

    if( r == 1 && c == 1 )
        return _( "两个推挽输出直接短接会导致高低电平对顶烧毁芯片，强烈建议保持「错误」。" );
    if( r == 8 && c == 8 )
        return _( "两个电源输出引脚（如两路 LDO 输出）直接并联会引起倒灌与过流，建议保持「错误」。" );
    if( r == 8 && c == 1 )
        return _( "普通信号输出与电源输出直连存在短路风险，建议保持「错误」。" );
    if( r == 8 && c == 7 )
        return _( "电源输出驱动芯片电源输入是标准供电拓扑，安全允许连接。" );
    if( r == 7 && c == 7 )
        return _( "多个芯片电源输入并联在同一电源轨（如 +3V3/GND）完全正常，供电由电源端口或稳压源提供。" );
    if( r == 9 && c == 9 )
        return _( "多个集电极/漏极开路引脚（如 I2C SDA/SCL）允许线与并联，外加上拉电阻即可。" );
    if( r == 4 || c == 4 )
        return _( "电阻、电容、磁珠与连接器等无源引脚通常允许与各类信号/电源安全连接。" );
    if( r == 6 || c == 6 )
        return _( "外部导入或旧符号库中常见「未指定」引脚，严格审查可设警告，外部导入兼容可放宽为正常。" );

    if( aErr == PIN_ERROR::PP_ERROR )
        return _( "当前配置为「错误」：存在电气驱动冲突或短路风险，ERC 运行时将阻断通过。" );
    if( aErr == PIN_ERROR::WARNING )
        return _( "当前配置为「警告」：可能存在电平兼容或总线争用隐患，建议结合实际电路复核。" );
    return _( "当前配置为「正常」：该组合在电路设计中允许直接相连，不产生 ERC 告警。" );
}

static void SizePinMapBtn( wxButton* aBtn, int aMinW )
{
    if( !aBtn )
        return;
    const int    tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
    const wxSize sz( std::max( aBtn->FromDIP( aMinW ), tw + aBtn->FromDIP( 22 ) ),
                     aBtn->FromDIP( 28 ) );
    aBtn->SetMinSize( sz );
    aBtn->SetSize( sz );
}
} // namespace


// =============================================================================
// High-DPI 3-Theme Interactive Lower-Triangular Pin Conflict Matrix Canvas
// =============================================================================
class PANEL_SETUP_PINMAP::PinMatrixCanvas : public wxPanel
{
public:
    PinMatrixCanvas( wxWindow* aParent, SCHEMATIC* aSch,
                     std::function<void( int, int )> aOnHoverOrSelect,
                     std::function<void( int, int )> aOnToggle ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) ),
            m_schematic( aSch ),
            m_onSelect( std::move( aOnHoverOrSelect ) ),
            m_onToggle( std::move( aOnToggle ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 455 ), FromDIP( 378 ) ) );

        Bind( wxEVT_PAINT, &PinMatrixCanvas::onPaint, this );
        Bind( wxEVT_MOTION, &PinMatrixCanvas::onMouseMove, this );
        Bind( wxEVT_LEAVE_WINDOW, &PinMatrixCanvas::onMouseLeave, this );
        Bind( wxEVT_LEFT_DOWN, &PinMatrixCanvas::onMouseClick, this );
    }

    void SetSelectedCell( int aRow, int aCol )
    {
        m_selRow = std::clamp( aRow, 0, kPinMapCount - 1 );
        m_selCol = std::clamp( aCol, 0, m_selRow );
        Refresh( false );
    }

private:
    struct LayoutGeom
    {
        double padX     = 12.0;
        double padY     = 12.0;
        double rowLblW  = 84.0;
        double colHdrH  = 54.0;
        double cellSize = 27.0;
        double gap      = 4.0;
    };

    LayoutGeom computeGeom() const
    {
        const wxSize sz = GetClientSize();
        LayoutGeom   g;
        g.padX    = FromDIP( 12 );
        g.padY    = FromDIP( 10 );
        g.rowLblW = FromDIP( 86 );
        g.colHdrH = FromDIP( 54 );
        g.gap     = FromDIP( 4 );

        const double availW = std::max( 200.0, sz.x - g.padX * 2.0 - g.rowLblW - FromDIP( 68 ) );
        const double availH = std::max( 200.0, sz.y - g.padY * 2.0 - g.colHdrH );
        const double stepW  = availW / kPinMapCount;
        const double stepH  = availH / kPinMapCount;
        const double step   = std::clamp( std::min( stepW, stepH ),
                                          static_cast<double>( FromDIP( 24 ) ),
                                          static_cast<double>( FromDIP( 34 ) ) );
        g.cellSize          = std::max( static_cast<double>( FromDIP( 20 ) ), step - g.gap );
        return g;
    }

    bool hitTest( const wxPoint& aPt, int& aOutRow, int& aOutCol ) const
    {
        const LayoutGeom g    = computeGeom();
        const double     step = g.cellSize + g.gap;
        const double     gx0  = g.padX + g.rowLblW;
        const double     gy0  = g.padY + g.colHdrH;

        const double rx = aPt.x - gx0;
        const double ry = aPt.y - gy0;
        if( rx < 0.0 || ry < 0.0 )
            return false;

        const int col = static_cast<int>( rx / step );
        const int row = static_cast<int>( ry / step );
        if( row < 0 || row >= kPinMapCount || col < 0 || col > row )
            return false;

        const double inX = rx - col * step;
        const double inY = ry - row * step;
        if( inX > g.cellSize || inY > g.cellSize )
            return false;

        aOutRow = row;
        aOutCol = col;
        return true;
    }

    void onMouseMove( wxMouseEvent& aEvent )
    {
        int r = -1, c = -1;
        if( hitTest( aEvent.GetPosition(), r, c ) )
        {
            if( r != m_hoverRow || c != m_hoverCol )
            {
                m_hoverRow = r;
                m_hoverCol = c;
                SetCursor( wxCursor( wxCURSOR_HAND ) );
                if( m_onSelect )
                    m_onSelect( r, c );
                Refresh( false );
            }
        }
        else if( m_hoverRow >= 0 )
        {
            m_hoverRow = -1;
            m_hoverCol = -1;
            SetCursor( wxNullCursor );
            Refresh( false );
        }
    }

    void onMouseLeave( wxMouseEvent& )
    {
        if( m_hoverRow >= 0 )
        {
            m_hoverRow = -1;
            m_hoverCol = -1;
            SetCursor( wxNullCursor );
            Refresh( false );
        }
    }

    void onMouseClick( wxMouseEvent& aEvent )
    {
        int r = -1, c = -1;
        if( hitTest( aEvent.GetPosition(), r, c ) )
        {
            m_selRow = r;
            m_selCol = c;
            if( m_onToggle )
                m_onToggle( r, c );
            Refresh( false );
        }
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc || !m_schematic )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        // Card backdrop
        gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ), std::max( 2.0, sz.y - 1.0 ),
                                  FromDIP( 10 ) );

        const LayoutGeom g    = computeGeom();
        const double     step = g.cellSize + g.gap;
        const double     gx0  = g.padX + g.rowLblW;
        const double     gy0  = g.padY + g.colHdrH;

        const int activeRow = ( m_hoverRow >= 0 ) ? m_hoverRow : m_selRow;
        const int activeCol = ( m_hoverCol >= 0 ) ? m_hoverCol : m_selCol;

        wxFont lblF = GetFont();
        lblF.SetPointSize( std::max( 8, lblF.GetPointSize() - 1 ) );
        wxFont boldF = lblF;
        boldF.SetWeight( wxFONTWEIGHT_BOLD );
        wxFont symF = GetFont();
        symF.SetPointSize( std::max( 9, symF.GetPointSize() ) );
        symF.SetWeight( wxFONTWEIGHT_BOLD );

        const wxColour okBg   = pal.dark ? wxColour( 26, 62, 44 ) : wxColour( 224, 247, 232 );
        const wxColour okFg   = pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 21, 128, 61 );
        const wxColour warBg  = pal.dark ? wxColour( 72, 54, 22 ) : wxColour( 254, 243, 199 );
        const wxColour warFg  = pal.dark ? wxColour( 251, 191, 36 ) : wxColour( 180, 83, 9 );
        const wxColour errBg  = pal.dark ? wxColour( 78, 30, 34 ) : wxColour( 254, 226, 226 );
        const wxColour errFg  = pal.dark ? wxColour( 248, 113, 113 ) : wxColour( 185, 28, 28 );

        // Crosshair subtle highlight bands behind active row & col
        if( activeRow >= 0 )
        {
            const double ry = gy0 + activeRow * step - g.gap * 0.5;
            gc->SetBrush( gc->CreateBrush( wxBrush( pal.accentBlueSoftBg ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( g.padX - FromDIP( 2 ), ry,
                                      g.rowLblW + ( activeRow + 1 ) * step + FromDIP( 2 ),
                                      g.cellSize + g.gap, FromDIP( 5 ) );
        }
        if( activeCol >= 0 )
        {
            const double cx = gx0 + activeCol * step - g.gap * 0.5;
            const double cy = gy0 + activeCol * step - g.gap * 0.5;
            gc->SetBrush( gc->CreateBrush( wxBrush( pal.accentBlueSoftBg ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( cx, cy, g.cellSize + g.gap,
                                      ( kPinMapCount - activeCol ) * step + FromDIP( 2 ), FromDIP( 5 ) );
        }

        // Top column header labels (cleanly stacked directly above each column diagonal!)
        for( int j = 0; j < kPinMapCount; ++j )
        {
            const double   cx     = gx0 + j * step + g.cellSize * 0.5;
            const double   diagY  = gy0 + j * step;
            const bool     isAct  = ( j == activeCol || j == activeRow );
            const wxString colLbl = wxString::FromUTF8( kPinTypeShortZh[j] );

            // Draw short leader tick from column label down to diagonal cell
            const double tickTop = std::max( g.padY + FromDIP( 22 ), diagY - FromDIP( 24 ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( isAct ? pal.accentBlue : pal.hairline,
                                                          isAct ? 1.5 : 1.0 ) ) );
            gc->StrokeLine( cx, tickTop + FromDIP( 12 ), cx, diagY - FromDIP( 2 ) );

            gc->SetFont( isAct ? boldF : lblF, isAct ? pal.accentBlue : pal.textSecondary );
            double tw = 0, th = 0;
            gc->GetTextExtent( colLbl, &tw, &th );
            // Place column label neatly right above the diagonal staircase (no overlap with adjacent cols!)
            const double lx = ( j == 0 ) ? std::max( gx0, cx - tw * 0.5 )
                                         : ( cx + FromDIP( 4 ) );
            const double ly = diagY - th - FromDIP( 6 );
            if( j == 0 )
                gc->DrawText( colLbl, cx - tw * 0.5, g.padY + FromDIP( 28 ) - th );
            else
                gc->DrawText( colLbl, lx, ly );
        }

        // Row labels + matrix cells
        const ERC_SETTINGS& erc = m_schematic->ErcSettings();
        for( int i = 0; i < kPinMapCount; ++i )
        {
            const double ry    = gy0 + i * step;
            const bool   isAct = ( i == activeRow );

            const wxString rowLbl = wxString::FromUTF8( kPinTypeShortZh[i] );
            gc->SetFont( isAct ? boldF : lblF, isAct ? pal.accentBlue : pal.textPrimary );
            double tw = 0, th = 0;
            gc->GetTextExtent( rowLbl, &tw, &th );
            gc->DrawText( rowLbl, gx0 - FromDIP( 10 ) - tw, ry + ( g.cellSize - th ) * 0.5 );

            for( int j = 0; j <= i; ++j )
            {
                const double    cx  = gx0 + j * step;
                const PIN_ERROR st  = erc.GetPinMapValue( i, j );
                wxColour        bg  = okBg;
                wxColour        fg  = okFg;
                wxString        sym = wxS( "✓" );

                if( st == PIN_ERROR::WARNING )
                {
                    bg  = warBg;
                    fg  = warFg;
                    sym = wxS( "!" );
                }
                else if( st == PIN_ERROR::PP_ERROR )
                {
                    bg  = errBg;
                    fg  = errFg;
                    sym = wxS( "×" );
                }

                const bool isSel = ( i == m_selRow && j == m_selCol );
                const bool isHov = ( i == m_hoverRow && j == m_hoverCol );

                gc->SetBrush( gc->CreateBrush( wxBrush( bg ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo(
                        ( isSel || isHov ) ? pal.accentBlue : fg,
                        ( isSel || isHov ) ? 2.0 : 0.8 ) ) );
                gc->DrawRoundedRectangle( cx, ry, g.cellSize, g.cellSize, FromDIP( 6 ) );

                gc->SetFont( symF, fg );
                gc->GetTextExtent( sym, &tw, &th );
                gc->DrawText( sym, cx + ( g.cellSize - tw ) * 0.5, ry + ( g.cellSize - th ) * 0.5 );
            }
        }
    }

    SCHEMATIC*                      m_schematic = nullptr;
    std::function<void( int, int )> m_onSelect;
    std::function<void( int, int )> m_onToggle;
    int                             m_selRow    = 1;
    int                             m_selCol    = 1;
    int                             m_hoverRow  = -1;
    int                             m_hoverCol  = -1;
};


// =============================================================================
// Live Pin-to-Pin Physical Circuit Illustration Panel (Right Card)
// =============================================================================
class PANEL_SETUP_PINMAP::PinCircuitDiagramPanel : public wxPanel
{
public:
    explicit PinCircuitDiagramPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 256 ), FromDIP( 378 ) ) );
        Bind( wxEVT_PAINT, &PinCircuitDiagramPanel::onPaint, this );
    }

    void SetPairState( int aRow, int aCol, PIN_ERROR aErr )
    {
        m_row = std::clamp( aRow, 0, kPinMapCount - 1 );
        m_col = std::clamp( aCol, 0, kPinMapCount - 1 );
        m_err = aErr;
        Refresh( false );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        const double W = sz.x;
        const double H = sz.y;

        // Card backdrop
        gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, W - 1.0 ), std::max( 2.0, H - 1.0 ),
                                  FromDIP( 10 ) );

        wxFont titleF = GetFont();
        titleF.SetWeight( wxFONTWEIGHT_BOLD );
        wxFont boldF = GetFont();
        boldF.SetPointSize( std::max( 8, boldF.GetPointSize() - 1 ) );
        boldF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
        wxFont smallF = GetFont();
        smallF.SetPointSize( std::max( 8, smallF.GetPointSize() - 1 ) );

        const double pad = FromDIP( 14 );

        // Header
        gc->SetFont( titleF, pal.textPrimary );
        gc->DrawText( _( "当前引脚组合电路图解" ), pad, pad );

        // Status badge pill
        wxColour stBg, stFg;
        wxString stText;
        if( m_err == PIN_ERROR::PP_ERROR )
        {
            stBg   = pal.dark ? wxColour( 78, 30, 34 ) : wxColour( 254, 226, 226 );
            stFg   = pal.dark ? wxColour( 248, 113, 113 ) : wxColour( 185, 28, 28 );
            stText = _( "× 错误（阻断 ERC 签核）" );
        }
        else if( m_err == PIN_ERROR::WARNING )
        {
            stBg   = pal.dark ? wxColour( 72, 54, 22 ) : wxColour( 254, 243, 199 );
            stFg   = pal.dark ? wxColour( 251, 191, 36 ) : wxColour( 180, 83, 9 );
            stText = _( "! 警告（建议人工复核）" );
        }
        else
        {
            stBg   = pal.dark ? wxColour( 26, 62, 44 ) : wxColour( 224, 247, 232 );
            stFg   = pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 21, 128, 61 );
            stText = _( "✓ 正常（允许直接连接）" );
        }

        const double badgeY = pad + FromDIP( 26 );
        const double badgeH = FromDIP( 26 );
        gc->SetBrush( gc->CreateBrush( wxBrush( stBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( stFg, 1.0 ) ) );
        gc->DrawRoundedRectangle( pad, badgeY, W - pad * 2.0, badgeH, FromDIP( 6 ) );
        double tw = 0, th = 0;
        gc->SetFont( boldF, stFg );
        gc->GetTextExtent( stText, &tw, &th );
        gc->DrawText( stText, pad + ( W - pad * 2.0 - tw ) * 0.5, badgeY + ( badgeH - th ) * 0.5 );

        // Inner schematic diagram canvas
        const double diagY = badgeY + badgeH + FromDIP( 12 );
        const double diagH = FromDIP( 132 );
        const wxColour canvasBg = pal.dark ? wxColour( 24, 29, 38 ) : wxColour( 245, 248, 252 );
        gc->SetBrush( gc->CreateBrush( wxBrush( canvasBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( pad, diagY, W - pad * 2.0, diagH, FromDIP( 8 ) );

        // Draw Left IC (Pin A) <-> Wire <-> Right IC (Pin B)
        const double midY = diagY + diagH * 0.52;
        const double icW  = FromDIP( 64 );
        const double icH  = FromDIP( 54 );
        const double u1X  = pad + FromDIP( 14 );
        const double u2X  = W - pad - FromDIP( 14 ) - icW;

        gc->SetBrush( gc->CreateBrush( wxBrush( pal.subBarBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.accentBlue, 1.5 ) ) );
        gc->DrawRoundedRectangle( u1X, midY - icH * 0.5, icW, icH, FromDIP( 6 ) );
        gc->DrawRoundedRectangle( u2X, midY - icH * 0.5, icW, icH, FromDIP( 6 ) );

        // Pin labels inside IC blocks
        const wxString codeA = wxString::FromUTF8( kPinTypeBadgeCode[m_row] );
        const wxString codeB = wxString::FromUTF8( kPinTypeBadgeCode[m_col] );
        gc->SetFont( boldF, pal.textPrimary );
        gc->GetTextExtent( wxS( "器件 A" ), &tw, &th );
        gc->DrawText( wxS( "器件 A" ), u1X + ( icW - tw ) * 0.5, midY - icH * 0.5 + FromDIP( 8 ) );
        gc->GetTextExtent( wxS( "器件 B" ), &tw, &th );
        gc->DrawText( wxS( "器件 B" ), u2X + ( icW - tw ) * 0.5, midY - icH * 0.5 + FromDIP( 8 ) );

        gc->SetFont( boldF, pal.accentBlue );
        gc->GetTextExtent( codeA, &tw, &th );
        gc->DrawText( codeA, u1X + ( icW - tw ) * 0.5, midY + FromDIP( 4 ) );
        gc->GetTextExtent( codeB, &tw, &th );
        gc->DrawText( codeB, u2X + ( icW - tw ) * 0.5, midY + FromDIP( 4 ) );

        // Connecting wire
        const double w1 = u1X + icW;
        const double w2 = u2X;
        const wxColour wireCol = ( m_err == PIN_ERROR::PP_ERROR )
                                 ? stFg
                                 : ( m_err == PIN_ERROR::WARNING ? stFg : pal.accentBlue );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( wireCol, 2.2 ) ) );
        gc->StrokeLine( w1, midY, w2, midY );

        // Direction arrows for outputs / power outputs
        const auto isDriverType = []( int t ) { return t == 1 || t == 8 || t == 2 || t == 3; };
        const double cxMid = ( w1 + w2 ) * 0.5;
        if( isDriverType( m_row ) )
        {
            const double ax = w1 + ( w2 - w1 ) * 0.25;
            gc->StrokeLine( ax, midY, ax - FromDIP( 5 ), midY - FromDIP( 4 ) );
            gc->StrokeLine( ax, midY, ax - FromDIP( 5 ), midY + FromDIP( 4 ) );
        }
        if( isDriverType( m_col ) )
        {
            const double ax = w2 - ( w2 - w1 ) * 0.25;
            gc->StrokeLine( ax, midY, ax + FromDIP( 5 ), midY - FromDIP( 4 ) );
            gc->StrokeLine( ax, midY, ax + FromDIP( 5 ), midY + FromDIP( 4 ) );
        }

        // Center status node
        const double rNode = FromDIP( 11 );
        gc->SetBrush( gc->CreateBrush( wxBrush( stBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( stFg, 1.8 ) ) );
        gc->DrawEllipse( cxMid - rNode, midY - rNode, rNode * 2.0, rNode * 2.0 );
        const wxString midSym = ( m_err == PIN_ERROR::PP_ERROR ) ? wxS( "×" )
                                                                 : ( m_err == PIN_ERROR::WARNING ? wxS( "!" ) : wxS( "✓" ) );
        gc->SetFont( titleF, stFg );
        gc->GetTextExtent( midSym, &tw, &th );
        gc->DrawText( midSym, cxMid - tw * 0.5, midY - th * 0.5 );

        // Pin detail rows below diagram
        double yCur = diagY + diagH + FromDIP( 14 );
        gc->SetFont( boldF, pal.textPrimary );
        gc->DrawText( wxString::Format( _( "引脚 A：%s" ), wxString::FromUTF8( kPinTypeFullZh[m_row] ) ),
                      pad, yCur );
        yCur += FromDIP( 22 );
        gc->DrawText( wxString::Format( _( "引脚 B：%s" ), wxString::FromUTF8( kPinTypeFullZh[m_col] ) ),
                      pad, yCur );
        yCur += FromDIP( 26 );

        // Wrapped explanation text
        const wxString note = ExplainPinPairZh( m_row, m_col, m_err );
        gc->SetFont( smallF, pal.textSecondary );
        const double maxLineW = std::max( 120.0, W - pad * 2.0 );
        wxString     line;
        for( size_t idx = 0; idx < note.size(); ++idx )
        {
            wxString test = line + note[idx];
            gc->GetTextExtent( test, &tw, &th );
            if( tw > maxLineW && !line.IsEmpty() )
            {
                gc->DrawText( line, pad, yCur );
                yCur += th + FromDIP( 4 );
                line = note[idx];
            }
            else
            {
                line = test;
            }
        }
        if( !line.IsEmpty() )
            gc->DrawText( line, pad, yCur );

        // Footer tip (two compact lines so it never clips at narrow card widths)
        gc->SetFont( smallF, pal.textSecondary );
        gc->DrawText( _( "提示：点击左侧任意矩阵格" ), pad, H - pad - FromDIP( 30 ) );
        gc->DrawText( _( "循环切换 ✓ 正常 → ! 警告 → × 错误" ), pad, H - pad - FromDIP( 14 ) );
    }

    int       m_row = 1;
    int       m_col = 1;
    PIN_ERROR m_err = PIN_ERROR::PP_ERROR;
};


PANEL_SETUP_PINMAP::PANEL_SETUP_PINMAP( wxWindow* aWindow, SCH_EDIT_FRAME* parent ) :
        PANEL_SETUP_PINMAP_BASE( aWindow ),
        m_parent( parent ),
        m_schematic( parent ? &parent->Schematic() : nullptr )
{
    buildModernPinMapUi();
    ApplyThemeColors( false );
}


PANEL_SETUP_PINMAP::~PANEL_SETUP_PINMAP() = default;


void PANEL_SETUP_PINMAP::buildModernPinMapUi()
{
    if( !m_matrixPanel )
        return;

    wxBoxSizer* rootV = new wxBoxSizer( wxVERTICAL );

    // Top preset & legend bar
    wxBoxSizer* topRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* preLbl = new wxStaticText( m_matrixPanel, wxID_ANY, _( "矩阵策略：" ) );
    wxFont boldF = preLbl->GetFont();
    boldF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    preLbl->SetFont( boldF );
    topRow->Add( preLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_btnStd     = new wxButton( m_matrixPanel, wxID_ANY, _( "标准严谨" ) );
    m_btnImport  = new wxButton( m_matrixPanel, wxID_ANY, _( "外部导入兼容" ) );
    m_btnRelaxed = new wxButton( m_matrixPanel, wxID_ANY, _( "草图宽松" ) );
    m_btnReset   = new wxButton( m_matrixPanel, wxID_ANY, _( "恢复默认" ) );
    SizePinMapBtn( m_btnStd, 82 );
    SizePinMapBtn( m_btnImport, 108 );
    SizePinMapBtn( m_btnRelaxed, 82 );
    SizePinMapBtn( m_btnReset, 82 );

    topRow->Add( m_btnStd, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    topRow->Add( m_btnImport, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    topRow->Add( m_btnRelaxed, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    topRow->Add( m_btnReset, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );
    topRow->AddStretchSpacer( 1 );

    m_statusLbl = new wxStaticText( m_matrixPanel, wxID_ANY,
                                    _( "✓ 正常  ·  ! 警告  ·  × 错误" ) );
    m_statusLbl->SetName( wxS( "LixteenMacMuted" ) );
    topRow->Add( m_statusLbl, 0, wxALIGN_CENTER_VERTICAL );
    rootV->Add( topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    // Main split: Left interactive matrix canvas + Right live circuit diagram card
    wxBoxSizer* splitH = new wxBoxSizer( wxHORIZONTAL );
    m_matrixView = new PinMatrixCanvas(
            m_matrixPanel, m_schematic,
            [this]( int r, int c )
            {
                m_selRow = r;
                m_selCol = c;
                updateSelectionSummary();
            },
            [this]( int r, int c )
            {
                if( !m_schematic )
                    return;
                m_selRow = r;
                m_selCol = c;
                ERC_SETTINGS& erc = m_schematic->ErcSettings();
                PIN_ERROR     cur = erc.GetPinMapValue( r, c );
                PIN_ERROR     nxt = PIN_ERROR::OK;
                if( cur == PIN_ERROR::OK )
                    nxt = PIN_ERROR::WARNING;
                else if( cur == PIN_ERROR::WARNING )
                    nxt = PIN_ERROR::PP_ERROR;
                else
                    nxt = PIN_ERROR::OK;

                erc.SetPinMapValue( r, c, nxt );
                erc.SetPinMapValue( c, r, nxt );
                if( auto* dlg = PAGED_DIALOG::GetDialog( this ) )
                    dlg->SetModified();
                updateSelectionSummary();
            } );

    m_diagramView = new PinCircuitDiagramPanel( m_matrixPanel );

    splitH->Add( m_matrixView, 3, wxEXPAND | wxRIGHT, FromDIP( 10 ) );
    splitH->Add( m_diagramView, 2, wxEXPAND );
    rootV->Add( splitH, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    m_matrixPanel->SetSizer( rootV );

    m_btnStd->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ApplyPinMapPreset( 0 ); } );
    m_btnImport->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ApplyPinMapPreset( 1 ); } );
    m_btnRelaxed->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ApplyPinMapPreset( 2 ); } );
    m_btnReset->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { ResetPanel(); } );

    SelectCell( 1, 1 );
}


void PANEL_SETUP_PINMAP::updateSelectionSummary()
{
    if( !m_schematic || !m_diagramView )
        return;

    const PIN_ERROR st = m_schematic->ErcSettings().GetPinMapValue( m_selRow, m_selCol );
    m_diagramView->SetPairState( m_selRow, m_selCol, st );
}


void PANEL_SETUP_PINMAP::SelectCell( int aRow, int aCol )
{
    m_selRow = std::clamp( aRow, 0, kPinMapCount - 1 );
    m_selCol = std::clamp( aCol, 0, m_selRow );
    if( m_matrixView )
        m_matrixView->SetSelectedCell( m_selRow, m_selCol );
    updateSelectionSummary();
}


void PANEL_SETUP_PINMAP::ApplyPinMapPreset( int aPresetIdx )
{
    if( !m_schematic )
        return;

    ERC_SETTINGS& erc = m_schematic->ErcSettings();
    erc.ResetPinMap();

    if( aPresetIdx == 1 )
    {
        // External import compatibility: relax Unspecified pins while keeping Output/Power shorts as Error
        const int unspec = static_cast<int>( ELECTRICAL_PINTYPE::PT_UNSPECIFIED );
        for( int i = 0; i < kPinMapCount; ++i )
        {
            erc.SetPinMapValue( unspec, i, PIN_ERROR::OK );
            erc.SetPinMapValue( i, unspec, PIN_ERROR::OK );
        }
        // Relax BiDi <-> PowerOut and TriState <-> PowerIn to OK for imported library variations
        erc.SetPinMapValue( ELECTRICAL_PINTYPE::PT_BIDI, ELECTRICAL_PINTYPE::PT_POWER_OUT, PIN_ERROR::OK );
        erc.SetPinMapValue( ELECTRICAL_PINTYPE::PT_POWER_OUT, ELECTRICAL_PINTYPE::PT_BIDI, PIN_ERROR::OK );
        erc.SetPinMapValue( ELECTRICAL_PINTYPE::PT_TRISTATE, ELECTRICAL_PINTYPE::PT_POWER_IN, PIN_ERROR::OK );
        erc.SetPinMapValue( ELECTRICAL_PINTYPE::PT_POWER_IN, ELECTRICAL_PINTYPE::PT_TRISTATE, PIN_ERROR::OK );
    }
    else if( aPresetIdx == 2 )
    {
        // Draft / prototype relaxed: convert all warnings to OK; keep hard Out<->Out & PwrO<->PwrO errors
        for( int i = 0; i < kPinMapCount; ++i )
        {
            for( int j = 0; j < kPinMapCount; ++j )
            {
                if( erc.GetPinMapValue( i, j ) == PIN_ERROR::WARNING )
                    erc.SetPinMapValue( i, j, PIN_ERROR::OK );
            }
        }
    }

    if( auto* dlg = PAGED_DIALOG::GetDialog( this ) )
        dlg->SetModified();
    if( m_matrixView )
        m_matrixView->Refresh( false );
    updateSelectionSummary();
}


void PANEL_SETUP_PINMAP::ResetPanel()
{
    ApplyPinMapPreset( 0 );
}


void PANEL_SETUP_PINMAP::ImportSettingsFrom( PIN_ERROR aPinMap[][ELECTRICAL_PINTYPES_TOTAL] )
{
    if( !m_schematic )
        return;

    for( int ii = 0; ii < ELECTRICAL_PINTYPES_TOTAL; ii++ )
    {
        for( int jj = 0; jj < ELECTRICAL_PINTYPES_TOTAL; jj++ )
            m_schematic->ErcSettings().SetPinMapValue( ii, jj, aPinMap[ii][jj] );
    }

    if( m_matrixView )
        m_matrixView->Refresh( false );
    updateSelectionSummary();
}


void PANEL_SETUP_PINMAP::ApplyThemeColors( bool /*aDark*/ )
{
    LixteenApplyRecursiveDialogTheme( this, false );
    if( m_matrixView )
        m_matrixView->Refresh( false );
    if( m_diagramView )
        m_diagramView->Refresh( false );
}
