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


#include <algorithm>
#include <memory>

#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include <pcb_edit_frame.h>
#include <board_design_settings.h>
#include <dialogs/dialog_text_entry.h>
#include <lixteen_theme_bridge.h>
#include <panel_setup_mask_and_paste.h>

namespace
{
class DfmYieldDiagramPanel : public wxPanel
{
public:
    struct Metrics
    {
        double maskExpMm     = 0.05;
        double maskBridgeMm  = 0.10;
        double maskToCuMm    = 0.05;
        double pasteMarginMm = 0.0;
        double pasteRatioPct = 0.0;
        bool   tentFront     = false;
        bool   tentBack      = false;
        double annularMm     = 0.13;
        double edgeClrMm     = 0.30;
        double silkClrMm     = 0.15;
    };

    explicit DfmYieldDiagramPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 540 ), FromDIP( 126 ) ) );
        Bind( wxEVT_PAINT, &DfmYieldDiagramPanel::onPaint, this );
    }

    void SetMetrics( const Metrics& aM )
    {
        m_m = aM;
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

        const double W   = sz.x;
        const double H   = sz.y;
        const double gap = FromDIP( 8 );
        const double cw  = std::max( 140.0, ( W - gap * 2.0 ) / 3.0 );
        const double ch  = std::max( 104.0, H - FromDIP( 4 ) );

        const wxColour cardBg  = pal.cardBg;
        const wxColour fr4Col  = pal.dark ? wxColour( 34, 72, 52 ) : wxColour( 198, 232, 210 );
        const wxColour maskCol = pal.dark ? wxColour( 26, 128, 76 ) : wxColour( 34, 156, 92 );
        const wxColour padGold = pal.dark ? wxColour( 236, 186, 62 ) : wxColour( 212, 160, 24 );
        const wxColour pasteCol = pal.dark ? wxColour( 156, 163, 175 ) : wxColour( 107, 114, 128 );
        const wxColour okCol   = pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 );
        const wxColour warnCol = pal.dark ? wxColour( 251, 191, 36 ) : wxColour( 217, 119, 6 );

        wxFont titleF = GetFont();
        titleF.SetPointSize( std::max( 8, titleF.GetPointSize() - 1 ) );
        titleF.SetWeight( wxFONTWEIGHT_BOLD );
        wxFont smallF = GetFont();
        smallF.SetPointSize( std::max( 8, smallF.GetPointSize() - 1 ) );

        // Card 1: Solder Mask Expansion & Bridge Web
        {
            const double x = 0.0;
            const double y = 1.0;
            gc->SetBrush( gc->CreateBrush( wxBrush( cardBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( x + 0.5, y + 0.5, cw - 1.0, ch - 1.0, FromDIP( 8 ) );

            gc->SetFont( titleF, pal.textPrimary );
            gc->DrawText( _( "阻焊开窗与阻焊桥 (DFM)" ), x + FromDIP( 10 ), y + FromDIP( 7 ) );

            const double bx = x + FromDIP( 12 );
            const double bw = cw - FromDIP( 24 );
            const double frY = y + FromDIP( 62 );
            const double frH = FromDIP( 18 );

            // FR-4 base
            gc->SetBrush( gc->CreateBrush( wxBrush( fr4Col ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( bx, frY, bw, frH, FromDIP( 3 ) );

            // Two gold SMD pads on top of FR-4
            const double pw = bw * 0.24;
            const double ph = FromDIP( 10 );
            const double p1x = bx + bw * 0.14;
            const double p2x = bx + bw * 0.62;
            const double py  = frY - ph;
            gc->SetBrush( gc->CreateBrush( wxBrush( padGold ) ) );
            gc->DrawRoundedRectangle( p1x, py, pw, ph, 2.0 );
            gc->DrawRoundedRectangle( p2x, py, pw, ph, 2.0 );

            // Green solder mask segments (left, bridge in center, right)
            const double mh  = FromDIP( 8 );
            const double my  = frY - mh;
            const double expPx = FromDIP( 4 );
            gc->SetBrush( gc->CreateBrush( wxBrush( maskCol ) ) );
            gc->DrawRectangle( bx, my, std::max( 4.0, p1x - expPx - bx ), mh );
            const double brX = p1x + pw + expPx;
            const double brW = std::max( 6.0, ( p2x - expPx ) - brX );
            gc->DrawRectangle( brX, my, brW, mh );
            gc->DrawRectangle( p2x + pw + expPx, my, std::max( 4.0, ( bx + bw ) - ( p2x + pw + expPx ) ), mh );

            // Bridge dimension callout centered cleanly above the dimension line
            const double dimY = my - FromDIP( 7 );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.accentBlue, 1.3 ) ) );
            gc->StrokeLine( brX, dimY, brX + brW, dimY );
            gc->StrokeLine( brX, dimY - FromDIP( 3 ), brX, dimY + FromDIP( 3 ) );
            gc->StrokeLine( brX + brW, dimY - FromDIP( 3 ), brX + brW, dimY + FromDIP( 3 ) );
            gc->SetFont( smallF, pal.accentBlue );
            double btw = 0.0, bth = 0.0;
            gc->GetTextExtent( _( "阻焊桥" ), &btw, &bth );
            gc->DrawText( _( "阻焊桥" ), brX + ( brW - btw ) * 0.5, dimY - bth - FromDIP( 2 ) );

            const bool bridgeRisk = ( m_m.maskBridgeMm > 0.001 && m_m.maskBridgeMm < 0.08 );
            gc->SetFont( smallF, bridgeRisk ? warnCol : okCol );
            gc->DrawText( wxString::Format( _( "开窗 %.2f · 阻焊桥 %.2f mm" ),
                                            m_m.maskExpMm, m_m.maskBridgeMm ),
                          x + FromDIP( 10 ), y + ch - FromDIP( 22 ) );
        }

        // Card 2: Solder Paste Stencil Margin
        {
            const double x = cw + gap;
            const double y = 1.0;
            gc->SetBrush( gc->CreateBrush( wxBrush( cardBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( x + 0.5, y + 0.5, cw - 1.0, ch - 1.0, FromDIP( 8 ) );

            gc->SetFont( titleF, pal.textPrimary );
            gc->DrawText( _( "钢网锡膏缩扩 (SMT)" ), x + FromDIP( 10 ), y + FromDIP( 7 ) );

            const double padW = cw * 0.44;
            const double padH = FromDIP( 34 );
            const double padX = x + ( cw - padW ) * 0.5;
            const double padY = y + FromDIP( 34 );

            gc->SetBrush( gc->CreateBrush( wxBrush( padGold ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( padX, padY, padW, padH, FromDIP( 5 ) );

            // Inset paste aperture
            const double inset = FromDIP( 6 );
            gc->SetBrush( gc->CreateBrush( wxBrush( pasteCol ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.accentBlue, 1.2, wxPENSTYLE_SHORT_DASH ) ) );
            gc->DrawRoundedRectangle( padX + inset, padY + inset,
                                      std::max( 10.0, padW - inset * 2.0 ),
                                      std::max( 10.0, padH - inset * 2.0 ), FromDIP( 3 ) );

            gc->SetFont( smallF, *wxWHITE );
            double tw = 0, th = 0;
            gc->GetTextExtent( _( "锡膏开孔" ), &tw, &th );
            gc->DrawText( _( "锡膏开孔" ), padX + ( padW - tw ) * 0.5, padY + ( padH - th ) * 0.5 );

            gc->SetFont( smallF, pal.textSecondary );
            gc->DrawText( wxString::Format( _( "边距 %.2f mm · 比例 %.0f%%" ),
                                            m_m.pasteMarginMm, m_m.pasteRatioPct ),
                          x + FromDIP( 10 ), y + ch - FromDIP( 22 ) );
        }

        // Card 3: Via Tenting & Board Fab Yield Summary
        {
            const double x = ( cw + gap ) * 2.0;
            const double y = 1.0;
            gc->SetBrush( gc->CreateBrush( wxBrush( cardBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( x + 0.5, y + 0.5, cw - 1.0, ch - 1.0, FromDIP( 8 ) );

            gc->SetFont( titleF, pal.textPrimary );
            gc->DrawText( _( "过孔盖油与孔环良率" ), x + FromDIP( 10 ), y + FromDIP( 7 ) );

            // Mini via concentric ring illustration on left
            const double vcx = x + FromDIP( 34 );
            const double vcy = y + FromDIP( 56 );
            const double rOut = FromDIP( 18 );
            const double rIn  = FromDIP( 8 );
            gc->SetBrush( gc->CreateBrush( wxBrush( ( m_m.tentFront || m_m.tentBack ) ? maskCol : padGold ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.accentBlue, 1.2 ) ) );
            gc->DrawEllipse( vcx - rOut, vcy - rOut, rOut * 2.0, rOut * 2.0 );
            gc->SetBrush( gc->CreateBrush( wxBrush( cardBg ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawEllipse( vcx - rIn, vcy - rIn, rIn * 2.0, rIn * 2.0 );

            const double tx = x + FromDIP( 62 );
            gc->SetFont( smallF, ( m_m.tentFront || m_m.tentBack ) ? okCol : pal.textSecondary );
            gc->DrawText( wxString::Format( _( "顶:%s · 底:%s" ),
                                            m_m.tentFront ? _( "盖油" ) : _( "开窗" ),
                                            m_m.tentBack ? _( "盖油" ) : _( "开窗" ) ),
                          tx, y + FromDIP( 34 ) );
            gc->SetFont( smallF, pal.textPrimary );
            gc->DrawText( wxString::Format( _( "孔环 ≥ %.2f mm" ), m_m.annularMm ), tx, y + FromDIP( 54 ) );
            gc->SetFont( smallF, pal.textSecondary );
            gc->DrawText( wxString::Format( _( "板边 %.2f · 丝印 %.2f mm" ), m_m.edgeClrMm, m_m.silkClrMm ),
                          x + FromDIP( 10 ), y + ch - FromDIP( 22 ) );
        }
    }

    Metrics m_m;
};
} // namespace


PANEL_SETUP_MASK_AND_PASTE::PANEL_SETUP_MASK_AND_PASTE( wxWindow* aParentWindow,
                                                        PCB_EDIT_FRAME* aFrame ) :
        PANEL_SETUP_MASK_AND_PASTE_BASE( aParentWindow ),
        m_maskExpansion( aFrame, m_maskMarginLabel, m_maskMarginCtrl, m_maskMarginUnits ),
        m_maskMinWidth( aFrame, m_maskMinWidthLabel, m_maskMinWidthCtrl, m_maskMinWidthUnits ),
        m_maskToCopperClearance( aFrame, m_maskToCopperClearanceLabel, m_maskToCopperClearanceCtrl,
                                 m_maskToCopperClearanceUnits ),
        m_pasteMargin( aFrame, m_pasteMarginLabel, m_pasteMarginCtrl, m_pasteMarginUnits )
{
    m_Frame = aFrame;
    m_BrdSettings = &m_Frame->GetBoard()->GetDesignSettings();

    m_staticTextInfoPaste->SetFont( KIUI::GetInfoFont( this ).Italic() );

    // Update label text and tooltip for combined offset + ratio field
    m_pasteMarginLabel->SetLabel( _( "Solder paste clearance:" ) );
    m_pasteMarginLabel->SetToolTip( _( "Solder paste clearance relative to pad size.\n"
                                       "Enter an absolute value (e.g., -0.1mm), a percentage "
                                       "(e.g., -5%), or both (e.g., -0.1mm - 5%).\n"
                                       "This value can be superseded by local values for a "
                                       "footprint or a pad." ) );

    // Hide the old ratio controls - they're no longer needed
    m_pasteMarginRatioLabel->Show( false );
    m_pasteMarginRatioCtrl->Show( false );
    m_pasteMarginRatioUnits->Show( false );

    // P2-1 DFM Yield Visual Diagram Card at top of Mask & Paste panel
    if( wxSizer* rootSizer = GetSizer() )
    {
        auto* diag = new DfmYieldDiagramPanel( this );
        m_dfmDiagramPanel = diag;
        rootSizer->Insert( 0, diag, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );
    }

    auto bindLive = [this]( wxWindow* aCtrl, auto aEvt )
    {
        if( aCtrl )
            aCtrl->Bind( aEvt, [this]( wxCommandEvent& aE ) { updateDfmDiagram(); aE.Skip(); } );
    };
    bindLive( m_maskMarginCtrl, wxEVT_TEXT );
    bindLive( m_maskMinWidthCtrl, wxEVT_TEXT );
    bindLive( m_maskToCopperClearanceCtrl, wxEVT_TEXT );
    bindLive( m_pasteMarginCtrl, wxEVT_TEXT );
    bindLive( m_tentViasFront, wxEVT_CHECKBOX );
    bindLive( m_tentViasBack, wxEVT_CHECKBOX );
}


void PANEL_SETUP_MASK_AND_PASTE::updateDfmDiagram()
{
    auto* diag = dynamic_cast<DfmYieldDiagramPanel*>( m_dfmDiagramPanel );
    if( !diag || !m_BrdSettings )
        return;

    DfmYieldDiagramPanel::Metrics m;
    m.maskExpMm     = pcbIUScale.IUTomm( m_maskExpansion.GetIntValue() );
    m.maskBridgeMm  = pcbIUScale.IUTomm( m_maskMinWidth.GetIntValue() );
    m.maskToCuMm    = pcbIUScale.IUTomm( m_maskToCopperClearance.GetIntValue() );
    m.pasteMarginMm = pcbIUScale.IUTomm( m_pasteMargin.GetOffsetValue().value_or( 0 ) );
    m.pasteRatioPct = m_pasteMargin.GetRatioValue().value_or( 0.0 ) * 100.0;
    m.tentFront     = m_tentViasFront ? m_tentViasFront->GetValue() : false;
    m.tentBack      = m_tentViasBack ? m_tentViasBack->GetValue() : false;
    m.annularMm     = pcbIUScale.IUTomm( m_BrdSettings->m_ViasMinAnnularWidth );
    m.edgeClrMm     = pcbIUScale.IUTomm( m_BrdSettings->m_CopperEdgeClearance );
    m.silkClrMm     = pcbIUScale.IUTomm( m_BrdSettings->m_SilkClearance );
    diag->SetMetrics( m );
}


void PANEL_SETUP_MASK_AND_PASTE::ApplyThemeColors( bool /*aDark*/ )
{
    if( m_dfmDiagramPanel )
        m_dfmDiagramPanel->Refresh( false );
}


bool PANEL_SETUP_MASK_AND_PASTE::TransferDataToWindow()
{
    m_maskExpansion.SetValue( m_BrdSettings->m_SolderMaskExpansion );
    m_maskMinWidth.SetValue( m_BrdSettings->m_SolderMaskMinWidth );
    m_maskToCopperClearance.SetValue( m_BrdSettings->m_SolderMaskToCopperClearance );
    m_tentViasFront->SetValue( m_BrdSettings->m_TentViasFront );
    m_tentViasBack->SetValue( m_BrdSettings->m_TentViasBack );

    m_pasteMargin.SetOffsetValue( m_BrdSettings->m_SolderPasteMargin );
    m_pasteMargin.SetRatioValue( m_BrdSettings->m_SolderPasteMarginRatio );

    m_allowBridges->SetValue( m_BrdSettings->m_AllowSoldermaskBridgesInFPs );

    updateDfmDiagram();
    return true;
}


bool PANEL_SETUP_MASK_AND_PASTE::TransferDataFromWindow()
{
    // These are all stored in project file, not board, so no need for OnModify()
    m_BrdSettings->m_SolderMaskExpansion = m_maskExpansion.GetIntValue();
    m_BrdSettings->m_SolderMaskMinWidth = m_maskMinWidth.GetIntValue();
    m_BrdSettings->m_SolderMaskToCopperClearance = m_maskToCopperClearance.GetIntValue();
    m_BrdSettings->m_TentViasFront = m_tentViasFront->GetValue();
    m_BrdSettings->m_TentViasBack = m_tentViasBack->GetValue();

    m_BrdSettings->m_SolderPasteMargin = m_pasteMargin.GetOffsetValue().value_or( 0 );
    m_BrdSettings->m_SolderPasteMarginRatio = m_pasteMargin.GetRatioValue().value_or( 0.0 );

    m_BrdSettings->m_AllowSoldermaskBridgesInFPs = m_allowBridges->GetValue();

    return true;
}


void PANEL_SETUP_MASK_AND_PASTE::ImportSettingsFrom( BOARD* aBoard )
{
    BOARD_DESIGN_SETTINGS* savedSettings = m_BrdSettings;

    m_BrdSettings = &aBoard->GetDesignSettings();
    TransferDataToWindow();

    m_BrdSettings = savedSettings;
}
