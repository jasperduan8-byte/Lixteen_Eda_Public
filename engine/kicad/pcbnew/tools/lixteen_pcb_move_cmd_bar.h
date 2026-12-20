#pragma once

#include "../../../../src/lixteen/include/lixteen/workbench/pcb_move_cmd_parser.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <base_units.h>
#include <board_item.h>
#include <eda_units.h>
#include <footprint.h>
#include <fmt/format.h>
#include <gal/graphics_abstraction_layer.h>
#include <layer_ids.h>
#include <lixteen_theme_bridge.h>
#include <pcb_base_edit_frame.h>
#include <pcb_draw_panel_gal.h>
#include <view/view.h>
#include <view/view_item.h>

#include <wx/button.h>
#include <wx/dcbuffer.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

namespace lixteen::pcb
{

inline lixteen::workbench::PcbMoveUnit ToPcbMoveUnit( EDA_UNITS aUnits ) noexcept
{
    switch( aUnits )
    {
    case EDA_UNITS::MM:   return lixteen::workbench::PcbMoveUnit::Mm;
    case EDA_UNITS::MILS: return lixteen::workbench::PcbMoveUnit::Mil;
    case EDA_UNITS::INCH: return lixteen::workbench::PcbMoveUnit::Inch;
    case EDA_UNITS::UM:   return lixteen::workbench::PcbMoveUnit::Um;
    default:              return lixteen::workbench::PcbMoveUnit::Mm;
    }
}

inline const char* MoveUnitSuffix( EDA_UNITS aUnits ) noexcept
{
    switch( aUnits )
    {
    case EDA_UNITS::MM:   return "mm";
    case EDA_UNITS::MILS: return "mil";
    case EDA_UNITS::INCH: return "in";
    case EDA_UNITS::UM:   return "um";
    default:              return "mm";
    }
}

inline double IUToUnitValue( int aIU, EDA_UNITS aUnits ) noexcept
{
    const double mm = pcbIUScale.IUTomm( aIU );
    const double f  = lixteen::workbench::PcbMoveUnitToMmFactor( ToPcbMoveUnit( aUnits ) );
    return f > 0.0 ? ( mm / f ) : mm;
}

inline VECTOR2I ComputeDeltaIUFromMoveCmd( const lixteen::workbench::PcbMoveCommandResult& aCmd,
                                           const VECTOR2I&                                 aOriginBoardAnchor,
                                           PCB_BASE_EDIT_FRAME*                            aFrame )
{
    if( !aCmd.ok )
        return VECTOR2I( 0, 0 );

    const VECTOR2I dispOrigin = aFrame ? aFrame->GetOriginTransforms().ToDisplayAbs( aOriginBoardAnchor )
                                       : aOriginBoardAnchor;

    int dispDeltaX = 0;
    int dispDeltaY = 0;

    if( aCmd.hasAbsX )
        dispDeltaX = pcbIUScale.mmToIU( aCmd.absXMm ) - dispOrigin.x;

    if( aCmd.hasAbsY )
        dispDeltaY = pcbIUScale.mmToIU( aCmd.absYMm ) - dispOrigin.y;

    if( aCmd.hasRelX )
        dispDeltaX += pcbIUScale.mmToIU( aCmd.relXMm );

    if( aCmd.hasRelY )
        dispDeltaY += pcbIUScale.mmToIU( aCmd.relYMm );

    if( aFrame )
        return aFrame->GetOriginTransforms().FromDisplayRel( VECTOR2I( dispDeltaX, dispDeltaY ) );

    return VECTOR2I( dispDeltaX, dispDeltaY );
}

struct MoveCmdSharedState
{
    enum class Phase
    {
        Picking = 0,
        Active,
        ConfirmRequested,
        CancelRequested,
    };

    Phase                                    phase         = Phase::Picking;
    bool                                     closed        = false;
    bool                                     hasTarget     = false;
    bool                                     cmdHasText    = false;
    bool                                     hasValidCmd   = false;
    bool                                     invalidCmd    = false;
    lixteen::workbench::PcbMoveCommandResult parsed;
    std::string                              rawInput;
    std::string                              targetLabel;
    VECTOR2I                                 originAnchor { 0, 0 };
    VECTOR2I                                 appliedCmdDelta { 0, 0 };
};

class LIXTEEN_MOVE_CENTER_OVERLAY final : public KIGFX::VIEW_ITEM
{
public:
    explicit LIXTEEN_MOVE_CENTER_OVERLAY( PCB_BASE_EDIT_FRAME* aFrame )
        : VIEW_ITEM( false, false ),
          m_frame( aFrame )
    {
    }

    void SetMoveHighlightState( bool            aActive,
                                const VECTOR2I& aOriginAnchor,
                                const VECTOR2I& aCurrentAnchor,
                                const BOX2I&    aTargetBBox,
                                const wxString& aLabel )
    {
        m_active        = aActive;
        m_originAnchor  = aOriginAnchor;
        m_currentAnchor = aCurrentAnchor;
        m_targetBBox    = aTargetBBox;
        m_label         = aLabel;
    }

    void ClearState()
    {
        m_active = false;
        m_label.clear();
    }

    const BOX2I ViewBBox() const override
    {
        BOX2I b;
        b.SetMaximum();
        return b;
    }

    std::vector<int> ViewGetLayers() const override
    {
        return { LAYER_GP_OVERLAY };
    }

    void ViewDraw( int aLayer, KIGFX::VIEW* aView ) const override
    {
        if( !m_active || !aView || !aView->GetGAL() )
            return;

        KIGFX::GAL*             gal = aView->GetGAL();
        KIGFX::GAL_SCOPED_ATTRS scoped( *gal, KIGFX::GAL_SCOPED_ATTRS::ALL_ATTRS );

        const double invScale   = 1.0 / std::max( 1e-9, gal->GetWorldScale() );
        const double px2world   = invScale;
        const bool   lightTheme = LixteenGetActiveThemeMode() != LIXTEEN_THEME_MODE::DARK;

        const KIGFX::COLOR4D goldCore( 0.96, 0.62, 0.04, 0.98 );
        const KIGFX::COLOR4D goldGlow( 0.99, 0.78, 0.22, 0.22 );
        const KIGFX::COLOR4D goldGuide( 0.96, 0.62, 0.04, 0.78 );
        const KIGFX::COLOR4D cyanOrigin( 0.14, 0.65, 0.96, 0.85 );
        const KIGFX::COLOR4D haloColor = lightTheme ? KIGFX::COLOR4D( 1.0, 1.0, 1.0, 0.90 )
                                                    : KIGFX::COLOR4D( 0.06, 0.08, 0.12, 0.90 );

        // 1. Subtle component bounding corner brackets + inner soft highlight around current position
        if( m_targetBBox.GetWidth() > 0 && m_targetBBox.GetHeight() > 0 )
        {
            const VECTOR2I delta   = m_currentAnchor - m_originAnchor;
            BOX2I          curBox  = m_targetBBox;
            curBox.Offset( delta );
            const double   pad     = 5.0 * px2world;
            const double   l       = static_cast<double>( curBox.GetLeft() ) - pad;
            const double   r       = static_cast<double>( curBox.GetRight() ) + pad;
            const double   t       = static_cast<double>( curBox.GetTop() ) - pad;
            const double   b       = static_cast<double>( curBox.GetBottom() ) + pad;
            const double   corner  = std::clamp( std::min( r - l, b - t ) * 0.24, 6.0 * px2world, 22.0 * px2world );

            gal->SetIsFill( true );
            gal->SetIsStroke( false );
            gal->SetFillColor( goldGlow );
            gal->DrawRectangle( VECTOR2D( l, t ), VECTOR2D( r, b ) );

            gal->SetIsFill( false );
            gal->SetIsStroke( true );
            gal->SetStrokeColor( goldCore );
            gal->SetLineWidth( 2.2 * px2world );

            // Top-left bracket
            gal->DrawLine( VECTOR2D( l, t + corner ), VECTOR2D( l, t ) );
            gal->DrawLine( VECTOR2D( l, t ), VECTOR2D( l + corner, t ) );
            // Top-right bracket
            gal->DrawLine( VECTOR2D( r - corner, t ), VECTOR2D( r, t ) );
            gal->DrawLine( VECTOR2D( r, t ), VECTOR2D( r, t + corner ) );
            // Bottom-left bracket
            gal->DrawLine( VECTOR2D( l, b - corner ), VECTOR2D( l, b ) );
            gal->DrawLine( VECTOR2D( l, b ), VECTOR2D( l + corner, b ) );
            // Bottom-right bracket
            gal->DrawLine( VECTOR2D( r - corner, b ), VECTOR2D( r, b ) );
            gal->DrawLine( VECTOR2D( r, b ), VECTOR2D( r, b - corner ) );
        }

        // 2. If moved from original center, draw origin marker + displacement guide line
        const VECTOR2D origD( m_originAnchor );
        const VECTOR2D curD( m_currentAnchor );
        if( m_currentAnchor != m_originAnchor )
        {
            const double origR = 5.5 * px2world;
            gal->SetIsFill( false );
            gal->SetIsStroke( true );
            gal->SetStrokeColor( cyanOrigin );
            gal->SetLineWidth( 1.6 * px2world );
            gal->DrawCircle( origD, origR );
            gal->DrawLine( VECTOR2D( origD.x - origR * 1.4, origD.y ),
                           VECTOR2D( origD.x + origR * 1.4, origD.y ) );
            gal->DrawLine( VECTOR2D( origD.x, origD.y - origR * 1.4 ),
                           VECTOR2D( origD.x, origD.y + origR * 1.4 ) );

            // Guide vector from origin center -> live preview center
            gal->SetStrokeColor( haloColor );
            gal->SetLineWidth( 3.2 * px2world );
            gal->DrawLine( origD, curD );

            gal->SetStrokeColor( goldGuide );
            gal->SetLineWidth( 1.8 * px2world );
            gal->DrawLine( origD, curD );
        }

        // 3. Prominent glowing center capture reticle at current grabbed center
        const double outerR = 11.0 * px2world;
        const double innerR = 4.5 * px2world;
        const double arm    = 17.0 * px2world;

        // Contrast outer halo
        gal->SetIsFill( false );
        gal->SetIsStroke( true );
        gal->SetStrokeColor( haloColor );
        gal->SetLineWidth( 4.0 * px2world );
        gal->DrawCircle( curD, outerR );
        gal->DrawLine( VECTOR2D( curD.x - arm, curD.y ), VECTOR2D( curD.x + arm, curD.y ) );
        gal->DrawLine( VECTOR2D( curD.x, curD.y - arm ), VECTOR2D( curD.x, curD.y + arm ) );

        // Gold core ring + crosshair + center dot
        gal->SetStrokeColor( goldCore );
        gal->SetLineWidth( 2.0 * px2world );
        gal->DrawCircle( curD, outerR );
        gal->DrawLine( VECTOR2D( curD.x - arm, curD.y ), VECTOR2D( curD.x - innerR, curD.y ) );
        gal->DrawLine( VECTOR2D( curD.x + innerR, curD.y ), VECTOR2D( curD.x + arm, curD.y ) );
        gal->DrawLine( VECTOR2D( curD.x, curD.y - arm ), VECTOR2D( curD.x, curD.y - innerR ) );
        gal->DrawLine( VECTOR2D( curD.x, curD.y + innerR ), VECTOR2D( curD.x, curD.y + arm ) );

        gal->SetIsFill( true );
        gal->SetFillColor( goldCore );
        gal->DrawCircle( curD, 2.8 * px2world );

        // 4. Compact world-anchored readout next to grabbed center
        if( !m_label.IsEmpty() )
        {
            gal->ResetTextAttributes();
            gal->SetTextMirrored( false );
            gal->SetGlyphSize( VECTOR2I( static_cast<int>( std::llround( 13.0 * px2world ) ),
                                         static_cast<int>( std::llround( 13.0 * px2world ) ) ) );
            gal->SetFontBold( true );
            gal->SetHorizontalJustify( GR_TEXT_H_ALIGN_LEFT );
            gal->SetVerticalJustify( GR_TEXT_V_ALIGN_BOTTOM );
            gal->SetStrokeColor( goldCore );
            gal->BitmapText( m_label,
                             VECTOR2I( static_cast<int>( std::llround( curD.x + 15.0 * px2world ) ),
                                       static_cast<int>( std::llround( curD.y - 12.0 * px2world ) ) ),
                             ANGLE_0 );
        }
    }

    wxString GetClass() const override { return wxT( "LIXTEEN_MOVE_CENTER_OVERLAY" ); }
#if defined(DEBUG)
    void Show( int, std::ostream& ) const override {}
#endif

private:
    PCB_BASE_EDIT_FRAME* m_frame = nullptr;
    bool                 m_active = false;
    VECTOR2I             m_originAnchor { 0, 0 };
    VECTOR2I             m_currentAnchor { 0, 0 };
    BOX2I                m_targetBBox;
    wxString             m_label;
};

class LixteenMoveCommandPopup final : public wxFrame
{
    class CompactActionPill final : public wxPanel
    {
    public:
        CompactActionPill( wxWindow*             aParent,
                           const wxString&       aLabel,
                           bool                  aPrimary,
                           std::function<void()> aOnClick )
            : wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE ),
              m_label( aLabel ),
              m_primary( aPrimary ),
              m_onClick( std::move( aOnClick ) )
        {
            SetBackgroundStyle( wxBG_STYLE_PAINT );
            SetCursor( wxCursor( wxCURSOR_HAND ) );
            Bind( wxEVT_PAINT, &CompactActionPill::onPaint, this );
            Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
            Bind( wxEVT_ENTER_WINDOW, [this]( wxMouseEvent& ) { m_hovered = true; Refresh( false ); } );
            Bind( wxEVT_LEAVE_WINDOW, [this]( wxMouseEvent& ) { m_hovered = false; m_pressed = false; Refresh( false ); } );
            Bind( wxEVT_LEFT_DOWN, [this]( wxMouseEvent& ) {
                if( !IsEnabled() ) return;
                m_pressed = true;
                Refresh( false );
            } );
            Bind( wxEVT_LEFT_UP, [this]( wxMouseEvent& aEvt ) {
                const bool fire = m_pressed && IsEnabled() && GetClientRect().Contains( aEvt.GetPosition() );
                m_pressed = false;
                Refresh( false );
                if( fire && m_onClick )
                    m_onClick();
            } );
        }

        void SetPalette( const wxColour& aParentBg,
                         const wxColour& aFill,
                         const wxColour& aHoverFill,
                         const wxColour& aBorder,
                         const wxColour& aFg,
                         const wxColour& aDisabledFg )
        {
            m_parentBg   = aParentBg;
            m_fill       = aFill;
            m_hoverFill  = aHoverFill;
            m_border     = aBorder;
            m_fg         = aFg;
            m_disabledFg = aDisabledFg;
            Refresh( false );
        }

    private:
        void onPaint( wxPaintEvent& )
        {
            wxAutoBufferedPaintDC dc( this );
            const wxSize          sz = GetClientSize();
            dc.SetBrush( wxBrush( m_parentBg ) );
            dc.SetPen( *wxTRANSPARENT_PEN );
            dc.DrawRectangle( wxRect( wxPoint( 0, 0 ), sz ) );

            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
                return;
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

            const bool     en   = IsEnabled();
            const wxColour fill = !en ? m_parentBg : ( m_hovered ? m_hoverFill : m_fill );
            const wxColour fg   = en ? m_fg : m_disabledFg;
            const double   rad  = FromDIP( 5 );

            gc->SetBrush( wxBrush( fill ) );
            gc->SetPen( m_border.IsOk() ? wxPen( m_border, 1.0 ) : *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.0, rad );

            wxFont f = GetFont();
            f.SetPointSize( 8 );
            if( m_primary )
                f.SetWeight( wxFONTWEIGHT_SEMIBOLD );
            gc->SetFont( f, fg );
            double tw = 0, th = 0, td = 0, te = 0;
            gc->GetTextExtent( m_label, &tw, &th, &td, &te );
            gc->DrawText( m_label, ( sz.x - tw ) * 0.5, ( sz.y - th ) * 0.5 );
        }

        wxString              m_label;
        bool                  m_primary = false;
        bool                  m_hovered = false;
        bool                  m_pressed = false;
        wxColour              m_parentBg;
        wxColour              m_fill;
        wxColour              m_hoverFill;
        wxColour              m_border;
        wxColour              m_fg;
        wxColour              m_disabledFg;
        std::function<void()> m_onClick;
    };

public:
    LixteenMoveCommandPopup( PCB_BASE_EDIT_FRAME*                aParentFrame,
                             std::shared_ptr<MoveCmdSharedState> aState,
                             std::function<void()>               aOnPreview,
                             std::function<void()>               aOnConfirm,
                             std::function<void()>               aOnCancel )
        : wxFrame( aParentFrame,
                   wxID_ANY,
                   wxEmptyString,
                   wxDefaultPosition,
                   wxDefaultSize,
                   wxFRAME_TOOL_WINDOW | wxFRAME_NO_TASKBAR | wxBORDER_NONE | wxFRAME_FLOAT_ON_PARENT ),
          m_parentFrame( aParentFrame ),
          m_state( std::move( aState ) ),
          m_onPreview( std::move( aOnPreview ) ),
          m_onConfirm( std::move( aOnConfirm ) ),
          m_onCancel( std::move( aOnCancel ) )
    {
        buildUi();
        bindEvents();
        RefreshThemeAndLayout();
        PositionBottomLeftOnCanvas();
    }

    void SetPickingPrompt()
    {
        m_hasTarget = false;
        if( m_targetLabel )
            m_targetLabel->SetLabel( wxString::FromUTF8( "等待拾取 · 请点击器件或过孔" ) );

        if( m_originLabel )
            m_originLabel->SetLabel( wxString::FromUTF8( "Esc 退出" ) );

        if( m_deltaLabel )
        {
            m_deltaLabel->SetLabel( wxString::FromUTF8( "支持 ix / iy / x / y" ) );
            m_deltaLabel->SetForegroundColour( m_mutedColor );
        }

        if( m_input )
        {
            m_input->Enable( false );
            m_input->ChangeValue( wxEmptyString );
            m_input->SetHint( wxString::FromUTF8( "先点击画布中的器件或过孔..." ) );
        }

        if( m_confirmBtn )
            m_confirmBtn->Enable( false );

        refreshTargetChipStyle();
        PositionBottomLeftOnCanvas();
    }

    void SetGrabbedTarget( const std::string& aTargetName,
                           const VECTOR2I&    aOriginBoardPos,
                           EDA_UNITS          aUnits,
                           bool               aFocusInput )
    {
        m_units     = aUnits;
        m_hasTarget = true;

        if( m_targetLabel )
        {
            wxString lbl = wxString::FromUTF8( aTargetName.empty() ? "已选对象" : aTargetName );
            m_targetLabel->SetLabel( lbl );
        }

        if( m_originLabel && m_parentFrame )
        {
            const VECTOR2I disp = m_parentFrame->GetOriginTransforms().ToDisplayAbs( aOriginBoardAnchorFallback( aOriginBoardPos ) );
            const double   ux   = IUToUnitValue( disp.x, aUnits );
            const double   uy   = IUToUnitValue( disp.y, aUnits );
            m_originLabel->SetLabel( wxString::FromUTF8(
                    fmt::format( "({:.2f}, {:.2f}) {}", ux, uy, MoveUnitSuffix( aUnits ) ) ) );
        }

        if( m_input )
        {
            m_input->Enable( true );
            m_input->SetHint( wxString::FromUTF8( "ix 5 / iy 10 / r 45 / flip，回车执行" ) );
        }

        if( m_confirmBtn )
            m_confirmBtn->Enable( true );

        refreshTargetChipStyle();
        UpdateLiveStatusBadge( VECTOR2I( 0, 0 ) );
        PositionBottomLeftOnCanvas();

        if( aFocusInput && m_input )
        {
            m_input->SetFocus();
            m_input->SetInsertionPointEnd();
        }
    }

    void UpdateLiveStatusBadge( const VECTOR2I& aAppliedDeltaBoard )
    {
        if( !m_deltaLabel || !m_state )
            return;

        if( m_state->invalidCmd && !m_state->parsed.errorMsg.empty() )
        {
            m_deltaLabel->SetLabel( wxString::FromUTF8( m_state->parsed.errorMsg ) );
            m_deltaLabel->SetForegroundColour( m_errColor );
        }
        else if( m_state->parsed.incomplete )
        {
            m_deltaLabel->SetLabel( wxString::FromUTF8( "继续输入数值..." ) );
            m_deltaLabel->SetForegroundColour( m_amberColor );
        }
        else
        {
            const VECTOR2I dispRel = m_parentFrame
                                           ? m_parentFrame->GetOriginTransforms().ToDisplayRel( aAppliedDeltaBoard )
                                           : aAppliedDeltaBoard;
            const double   dx = IUToUnitValue( dispRel.x, m_units );
            const double   dy = IUToUnitValue( dispRel.y, m_units );

            if( m_state->hasValidCmd )
            {
                m_deltaLabel->SetLabel( wxString::FromUTF8(
                        fmt::format( "ΔX {:+.2f}  ΔY {:+.2f} {}", dx, dy, MoveUnitSuffix( m_units ) ) ) );
                m_deltaLabel->SetForegroundColour( m_okColor );
            }
            else if( std::abs( dx ) > 1e-4 || std::abs( dy ) > 1e-4 )
            {
                m_deltaLabel->SetLabel( wxString::FromUTF8(
                        fmt::format( "ΔX {:+.2f}  ΔY {:+.2f} {}", dx, dy, MoveUnitSuffix( m_units ) ) ) );
                m_deltaLabel->SetForegroundColour( m_textColor );
            }
            else
            {
                m_deltaLabel->SetLabel( wxString::FromUTF8( "输入 ix/iy 或点击落放" ) );
                m_deltaLabel->SetForegroundColour( m_mutedColor );
            }
        }

        if( m_rootPanel )
        {
            m_rootPanel->Layout();
            PositionBottomLeftOnCanvas();
        }
    }

    void PositionBottomLeftOnCanvas()
    {
        if( !m_parentFrame || !m_rootPanel )
            return;

        m_rootPanel->Fit();
        wxSize best = m_rootPanel->GetBestSize();
        best.x      = std::max( best.x, FromDIP( 430 ) );
        best.y      = std::max( best.y, FromDIP( 68 ) );

        wxWindow* anchorWin = m_parentFrame->GetCanvas() ? static_cast<wxWindow*>( m_parentFrame->GetCanvas() )
                                                         : static_cast<wxWindow*>( m_parentFrame );
        const wxRect sr     = anchorWin->GetScreenRect();
        const int    padX   = FromDIP( 14 );
        const int    padY   = FromDIP( 14 );
        const int    maxW   = std::max( FromDIP( 300 ), sr.width - padX * 2 );
        const int    w      = std::min( best.x, maxW );
        const int    h      = best.y;
        const int    x      = sr.x + padX;
        const int    y      = std::max( sr.y + padY, sr.GetBottom() - h - padY );

        SetSize( x, y, w, h );
        m_rootPanel->SetSize( 0, 0, w, h );
        m_rootPanel->Layout();
        if( m_inputShell )
            m_inputShell->Refresh( false );
        m_rootPanel->Refresh( false );
    }

    void PositionTopCenterOnCanvas() { PositionBottomLeftOnCanvas(); }

    void RefreshThemeAndLayout()
    {
        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        if( mode == LIXTEEN_THEME_MODE::DARK )
        {
            m_bgColor        = wxColour( 26, 30, 38 );
            m_borderColor    = wxColour( 64, 74, 92 );
            m_accentColor    = wxColour( 59, 130, 246 );
            m_inputBgColor   = wxColour( 18, 21, 27 );
            m_inputBorder    = wxColour( 54, 63, 79 );
            m_badgeBgColor   = wxColour( 30, 58, 108 );
            m_badgeFgColor   = wxColour( 147, 197, 253 );
            m_chipBgColor    = wxColour( 42, 48, 60 );
            m_chipActiveBg   = wxColour( 58, 42, 18 );
            m_chipActiveFg   = wxColour( 252, 211, 77 );
            m_textColor      = wxColour( 241, 245, 249 );
            m_mutedColor     = wxColour( 148, 163, 184 );
            m_okColor        = wxColour( 52, 211, 153 );
            m_amberColor     = wxColour( 251, 191, 36 );
            m_errColor       = wxColour( 248, 113, 113 );
        }
        else if( mode == LIXTEEN_THEME_MODE::EYECARE )
        {
            m_bgColor        = wxColour( 244, 248, 240 );
            m_borderColor    = wxColour( 189, 205, 182 );
            m_accentColor    = wxColour( 37, 99, 235 );
            m_inputBgColor   = wxColour( 252, 254, 249 );
            m_inputBorder    = wxColour( 194, 209, 188 );
            m_badgeBgColor   = wxColour( 219, 234, 254 );
            m_badgeFgColor   = wxColour( 29, 78, 216 );
            m_chipBgColor    = wxColour( 232, 240, 227 );
            m_chipActiveBg   = wxColour( 254, 243, 199 );
            m_chipActiveFg   = wxColour( 146, 64, 14 );
            m_textColor      = wxColour( 28, 39, 33 );
            m_mutedColor     = wxColour( 92, 108, 97 );
            m_okColor        = wxColour( 5, 150, 105 );
            m_amberColor     = wxColour( 180, 83, 9 );
            m_errColor       = wxColour( 220, 38, 38 );
        }
        else
        {
            m_bgColor        = wxColour( 255, 255, 255 );
            m_borderColor    = wxColour( 203, 213, 225 );
            m_accentColor    = wxColour( 37, 99, 235 );
            m_inputBgColor   = wxColour( 248, 250, 252 );
            m_inputBorder    = wxColour( 203, 213, 225 );
            m_badgeBgColor   = wxColour( 239, 246, 255 );
            m_badgeFgColor   = wxColour( 29, 78, 216 );
            m_chipBgColor    = wxColour( 241, 245, 249 );
            m_chipActiveBg   = wxColour( 254, 243, 199 );
            m_chipActiveFg   = wxColour( 180, 83, 9 );
            m_textColor      = wxColour( 15, 23, 42 );
            m_mutedColor     = wxColour( 100, 116, 139 );
            m_okColor        = wxColour( 5, 150, 105 );
            m_amberColor     = wxColour( 217, 119, 6 );
            m_errColor       = wxColour( 220, 38, 38 );
        }

        SetBackgroundColour( m_bgColor );
        if( m_rootPanel )
            m_rootPanel->SetBackgroundColour( m_bgColor );
        if( m_titleBadge )
        {
            m_titleBadge->SetBackgroundColour( m_badgeBgColor );
            m_titleBadge->SetForegroundColour( m_badgeFgColor );
        }
        if( m_originLabel )
        {
            m_originLabel->SetBackgroundColour( m_bgColor );
            m_originLabel->SetForegroundColour( m_mutedColor );
        }
        if( m_promptGlyph )
        {
            m_promptGlyph->SetBackgroundColour( m_inputBgColor );
            m_promptGlyph->SetForegroundColour( m_accentColor );
        }
        if( m_input )
        {
            m_input->SetBackgroundColour( m_inputBgColor );
            m_input->SetForegroundColour( m_textColor );
        }
        if( m_deltaLabel )
            m_deltaLabel->SetBackgroundColour( m_bgColor );

        if( m_confirmBtn )
        {
            m_confirmBtn->SetPalette( m_bgColor,
                                      m_accentColor,
                                      m_accentColor.ChangeLightness( 92 ),
                                      m_accentColor,
                                      *wxWHITE,
                                      m_mutedColor );
        }
        if( m_cancelBtn )
        {
            const wxColour hoverCol = ( mode == LIXTEEN_THEME_MODE::DARK )
                                            ? wxColour( 50, 58, 72 )
                                            : wxColour( 226, 232, 240 );
            m_cancelBtn->SetPalette( m_bgColor,
                                     m_bgColor,
                                     hoverCol,
                                     wxNullColour,
                                     m_mutedColor,
                                     m_mutedColor );
        }

        refreshTargetChipStyle();
        Refresh( false );
    }

private:
    static VECTOR2I aOriginBoardAnchorFallback( const VECTOR2I& v ) { return v; }

    void refreshTargetChipStyle()
    {
        if( m_targetChip )
        {
            m_targetChip->SetBackgroundColour( m_bgColor );
            m_targetChip->Refresh( false );
        }
        if( m_targetLabel )
        {
            m_targetLabel->SetBackgroundColour( m_hasTarget ? m_chipActiveBg : m_chipBgColor );
            m_targetLabel->SetForegroundColour( m_hasTarget ? m_chipActiveFg : m_textColor );
            m_targetLabel->Refresh( false );
        }
    }

    void buildUi()
    {
        m_rootPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER );
        m_rootPanel->SetBackgroundStyle( wxBG_STYLE_PAINT );

        auto* outer = new wxBoxSizer( wxVERTICAL );

        // Row 1: Compact HUD header (M 移动 pill | Selected Target Chip | Origin coords | × close)
        auto* topRow = new wxBoxSizer( wxHORIZONTAL );

        m_titleBadge = new wxStaticText( m_rootPanel, wxID_ANY, wxString::FromUTF8( " M 移动 " ),
                                         wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL );
        wxFont badgeFont = m_titleBadge->GetFont();
        badgeFont.SetPointSize( 8 );
        badgeFont.SetWeight( wxFONTWEIGHT_BOLD );
        m_titleBadge->SetFont( badgeFont );
        topRow->Add( m_titleBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        m_targetChip = new wxPanel( m_rootPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE );
        m_targetChip->SetBackgroundStyle( wxBG_STYLE_PAINT );
        auto* chipSz = new wxBoxSizer( wxHORIZONTAL );
        m_targetLabel = new wxStaticText( m_targetChip, wxID_ANY, wxString::FromUTF8( "等待拾取" ) );
        wxFont targetFont = m_targetLabel->GetFont();
        targetFont.SetPointSize( 8 );
        targetFont.SetWeight( wxFONTWEIGHT_BOLD );
        m_targetLabel->SetFont( targetFont );
        chipSz->Add( m_targetLabel, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 4 ) );
        m_targetChip->SetSizer( chipSz );
        topRow->Add( m_targetChip, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

        m_originLabel = new wxStaticText( m_rootPanel, wxID_ANY, wxString::FromUTF8( "(0.00, 0.00) mm" ),
                                          wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
        wxFont origFont = m_originLabel->GetFont();
        origFont.SetPointSize( 8 );
        m_originLabel->SetFont( origFont );
        topRow->Add( m_originLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        m_cancelBtn = new CompactActionPill( m_rootPanel, wxString::FromUTF8( "×" ), false, [this]() {
            if( m_onCancel )
                m_onCancel();
        } );
        m_cancelBtn->SetMinSize( FromDIP( wxSize( 22, 20 ) ) );
        m_cancelBtn->SetToolTip( wxString::FromUTF8( "取消移动 (Esc)" ) );
        topRow->Add( m_cancelBtn, 0, wxALIGN_CENTER_VERTICAL );

        outer->Add( topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

        // Row 2: Command input shell + Live delta preview + Execute pill
        auto* cmdRow = new wxBoxSizer( wxHORIZONTAL );

        m_inputShell = new wxPanel( m_rootPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE );
        m_inputShell->SetBackgroundStyle( wxBG_STYLE_PAINT );
        m_inputShell->SetMinSize( FromDIP( wxSize( 210, 28 ) ) );
        auto* inpSz = new wxBoxSizer( wxHORIZONTAL );

        m_promptGlyph = new wxStaticText( m_inputShell, wxID_ANY, wxString::FromUTF8( "›" ) );
        wxFont pgFont = m_promptGlyph->GetFont();
        pgFont.SetPointSize( 10 );
        pgFont.SetWeight( wxFONTWEIGHT_BOLD );
        m_promptGlyph->SetFont( pgFont );
        inpSz->Add( m_promptGlyph, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 6 ) );

        m_input = new wxTextCtrl( m_inputShell,
                                  wxID_ANY,
                                  wxEmptyString,
                                  wxDefaultPosition,
                                  FromDIP( wxSize( 185, 19 ) ),
                                  wxTE_PROCESS_ENTER | wxBORDER_NONE );
        wxFont inpFont = m_input->GetFont();
        inpFont.SetPointSize( 9 );
        m_input->SetFont( inpFont );
        m_input->SetHint( wxString::FromUTF8( "ix 5 / iy 10 / r 45 / flip" ) );
        inpSz->Add( m_input, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
        m_inputShell->SetSizer( inpSz );

        cmdRow->Add( m_inputShell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

        m_deltaLabel = new wxStaticText( m_rootPanel, wxID_ANY, wxString::FromUTF8( "输入 ix/iy" ) );
        wxFont dFont = m_deltaLabel->GetFont();
        dFont.SetPointSize( 8 );
        m_deltaLabel->SetFont( dFont );
        cmdRow->Add( m_deltaLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

        m_confirmBtn = new CompactActionPill( m_rootPanel, wxString::FromUTF8( "执行 ↵" ), true, [this]() {
            handleConfirmPressed();
        } );
        m_confirmBtn->SetMinSize( FromDIP( wxSize( 58, 28 ) ) );
        cmdRow->Add( m_confirmBtn, 0, wxALIGN_CENTER_VERTICAL );

        outer->Add( cmdRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );
        m_rootPanel->SetSizer( outer );
    }

    void bindEvents()
    {
        m_rootPanel->Bind( wxEVT_PAINT, [this]( wxPaintEvent& ) {
            wxAutoBufferedPaintDC dc( m_rootPanel );
            const wxSize          sz = m_rootPanel->GetClientSize();
            dc.SetBrush( wxBrush( m_bgColor ) );
            dc.SetPen( wxPen( m_borderColor, 1 ) );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );

            // Crisp 3px left accent indicator bar
            dc.SetBrush( wxBrush( m_hasTarget ? m_accentColor : m_amberColor ) );
            dc.SetPen( *wxTRANSPARENT_PEN );
            dc.DrawRectangle( 1, 1, FromDIP( 3 ), std::max( 0, sz.y - 2 ) );
        } );

        m_targetChip->Bind( wxEVT_PAINT, [this]( wxPaintEvent& ) {
            wxAutoBufferedPaintDC dc( m_targetChip );
            const wxSize          sz = m_targetChip->GetClientSize();
            dc.SetBrush( wxBrush( m_bgColor ) );
            dc.SetPen( *wxTRANSPARENT_PEN );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );

            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
                return;
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( wxBrush( m_hasTarget ? m_chipActiveBg : m_chipBgColor ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( 0.0, 0.0, sz.x, sz.y, FromDIP( 4 ) );
        } );

        Bind( wxEVT_CHAR_HOOK, [this]( wxKeyEvent& aEvt ) {
            if( aEvt.GetKeyCode() == WXK_ESCAPE )
            {
                if( m_onCancel )
                    m_onCancel();
                return;
            }
            aEvt.Skip();
        } );

        m_inputShell->Bind( wxEVT_PAINT, [this]( wxPaintEvent& ) {
            wxAutoBufferedPaintDC dc( m_inputShell );
            const wxSize          sz = m_inputShell->GetClientSize();
            dc.SetBrush( wxBrush( m_bgColor ) );
            dc.SetPen( *wxTRANSPARENT_PEN );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );

            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( !gc )
                return;
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const bool     focused = m_input && ( wxWindow::FindFocus() == m_input );
            const wxColour border  = focused ? m_accentColor : m_inputBorder;
            gc->SetBrush( wxBrush( m_inputBgColor ) );
            gc->SetPen( wxPen( border, focused ? 1.35 : 1.0 ) );
            gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP( 5 ) );
        } );

        m_input->Bind( wxEVT_SET_FOCUS, [this]( wxFocusEvent& aEvt ) {
            if( m_inputShell )
                m_inputShell->Refresh( false );
            aEvt.Skip();
        } );
        m_input->Bind( wxEVT_KILL_FOCUS, [this]( wxFocusEvent& aEvt ) {
            if( m_inputShell )
                m_inputShell->Refresh( false );
            aEvt.Skip();
        } );

        m_input->Bind( wxEVT_TEXT, [this]( wxCommandEvent& aEvt ) {
            aEvt.Skip();
            handleTextEdited();
        } );

        m_input->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& ) {
            handleConfirmPressed();
        } );

        m_input->Bind( wxEVT_KEY_DOWN, [this]( wxKeyEvent& aEvt ) {
            const int kc = aEvt.GetKeyCode();
            if( kc == WXK_ESCAPE )
            {
                if( m_onCancel )
                    m_onCancel();
                return;
            }
            if( kc == WXK_RETURN || kc == WXK_NUMPAD_ENTER )
            {
                handleConfirmPressed();
                return;
            }
            aEvt.Skip();
        } );
    }

    void handleTextEdited()
    {
        if( !m_state || m_state->closed || !m_input )
            return;

        const std::string raw = m_input->GetValue().ToUTF8().data();
        m_state->rawInput     = raw;
        m_state->parsed       = lixteen::workbench::ParsePcbMoveCommand( raw, ToPcbMoveUnit( m_units ) );
        m_state->cmdHasText   = !m_state->parsed.empty;
        m_state->hasValidCmd  = m_state->parsed.ok;
        m_state->invalidCmd   = !m_state->parsed.empty && !m_state->parsed.ok && !m_state->parsed.incomplete;

        if( m_onPreview )
            m_onPreview();
    }

    void handleConfirmPressed()
    {
        if( !m_state || m_state->closed
            || m_state->phase == MoveCmdSharedState::Phase::ConfirmRequested
            || m_state->phase == MoveCmdSharedState::Phase::CancelRequested )
        {
            return;
        }

        if( m_input )
        {
            const std::string raw = m_input->GetValue().ToUTF8().data();
            m_state->rawInput     = raw;
            m_state->parsed       = lixteen::workbench::ParsePcbMoveCommand( raw, ToPcbMoveUnit( m_units ) );
            m_state->cmdHasText   = !m_state->parsed.empty;
            m_state->hasValidCmd  = m_state->parsed.ok;
            m_state->invalidCmd   = !m_state->parsed.empty && !m_state->parsed.ok;
        }

        if( m_state->invalidCmd )
        {
            UpdateLiveStatusBadge( m_state->appliedCmdDelta );
            wxBell();
            if( m_input )
                m_input->SetFocus();
            return;
        }

        if( m_onConfirm )
            m_onConfirm();
    }

private:
    PCB_BASE_EDIT_FRAME*                m_parentFrame = nullptr;
    std::shared_ptr<MoveCmdSharedState> m_state;
    std::function<void()>               m_onPreview;
    std::function<void()>               m_onConfirm;
    std::function<void()>               m_onCancel;

    wxPanel*           m_rootPanel   = nullptr;
    wxStaticText*      m_titleBadge  = nullptr;
    wxPanel*           m_targetChip  = nullptr;
    wxStaticText*      m_targetLabel = nullptr;
    wxStaticText*      m_originLabel = nullptr;
    wxPanel*           m_inputShell  = nullptr;
    wxStaticText*      m_promptGlyph = nullptr;
    wxTextCtrl*        m_input       = nullptr;
    wxStaticText*      m_deltaLabel  = nullptr;
    CompactActionPill* m_confirmBtn  = nullptr;
    CompactActionPill* m_cancelBtn   = nullptr;

    bool      m_hasTarget = false;
    EDA_UNITS m_units     = EDA_UNITS::MM;
    wxColour  m_bgColor;
    wxColour  m_borderColor;
    wxColour  m_accentColor;
    wxColour  m_inputBgColor;
    wxColour  m_inputBorder;
    wxColour  m_badgeBgColor;
    wxColour  m_badgeFgColor;
    wxColour  m_chipBgColor;
    wxColour  m_chipActiveBg;
    wxColour  m_chipActiveFg;
    wxColour  m_textColor;
    wxColour  m_mutedColor;
    wxColour  m_okColor;
    wxColour  m_amberColor;
    wxColour  m_errColor;
};

} // namespace lixteen::pcb
