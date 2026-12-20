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
#include <tool/actions.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_selection_tool.h>
#include <view/view.h>
#include <view/view_item.h>
#include <widgets/wx_infobar.h>

#include <wx/button.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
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

    // Identify center thermal EP pad heuristically (largest SMD pad near center with area >= 3x median)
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

        // Compute axis-aligned bounding size accounting for 90deg pad rotation
        const double rawW = pcbIUScale.IUTomm( pad->GetSize( F_Cu ).x );
        const double rawH = pcbIUScale.IUTomm( pad->GetSize( F_Cu ).y );
        const double deg  = std::fmod( std::abs( pad->GetOrientationDegrees() ), 180.0 );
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

    void SetEnabled( bool aEnable )
    {
        m_enabled = aEnable;
    }

    bool IsEnabled() const { return m_enabled; }

    wxString GetClass() const override { return wxT( "LixteenFpDimOverlay" ); }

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

        // Outer span Z dimension line above footprint
        gal->DrawLine( VECTOR2D( minX, topY ), VECTOR2D( maxX, topY ) );
        gal->DrawLine( VECTOR2D( minX, minY ), VECTOR2D( minX, topY ) );
        gal->DrawLine( VECTOR2D( maxX, minY ), VECTOR2D( maxX, topY ) );

        const double rightX = maxX + pcbIUScale.mmToIU( 0.85 );
        gal->DrawLine( VECTOR2D( rightX, minY ), VECTOR2D( rightX, maxY ) );
        gal->DrawLine( VECTOR2D( maxX, minY ), VECTOR2D( rightX, minY ) );
        gal->DrawLine( VECTOR2D( maxX, maxY ), VECTOR2D( rightX, maxY ) );

        // Draw crisp dimension readout using GAL stroke text
        gal->SetGlyphSize( VECTOR2D( pcbIUScale.mmToIU( 0.32 ), pcbIUScale.mmToIU( 0.32 ) ) );
        gal->SetHorizontalJustify( GR_TEXT_H_ALIGN_CENTER );
        gal->SetVerticalJustify( GR_TEXT_V_ALIGN_BOTTOM );

        auto fmtMm = []( double v ) -> wxString {
            return wxString::Format( "%.2fmm", v );
        };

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
// Sleek Sequoia Studio Quickbar Mounted Inside FOOTPRINT_EDIT_FRAME
// ============================================================================
class LixteenFpStudioBar final : public wxPanel
{
public:
    explicit LixteenFpStudioBar( FOOTPRINT_EDIT_FRAME* aFrame )
        : wxPanel( aFrame, wxID_ANY, wxDefaultPosition, wxSize( -1, 34 ) ),
          m_frame( aFrame )
    {
        SetMinSize( wxSize( 420, 34 ) );
        auto* sizer = new wxBoxSizer( wxHORIZONTAL );

        auto addPill = [&]( const char* aLabel, const char* aTip, std::function<void()> aCb ) -> wxButton*
        {
            auto* btn = new wxButton( this, wxID_ANY, wxString::FromUTF8( aLabel ),
                                      wxDefaultPosition, wxSize( -1, 24 ), wxBU_EXACTFIT );
            btn->SetToolTip( wxString::FromUTF8( aTip ) );
            btn->Bind( wxEVT_BUTTON, [cb = std::move( aCb )]( wxCommandEvent& ) { cb(); } );
            m_buttons.push_back( btn );
            sizer->Add( btn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4 );
            return btn;
        };

        addPill( "一焊盘阵列 (A)", "选中 1 个母焊盘一次生成双排 SOP / 四边 QFN+EP / BGA 镂空 / 单排阵列",
                 [this]() { RunMultiSideArray(); } );
        addPill( "焊盘栈 (Shift+P)", "可复用命名焊盘栈管理器，修改一处联动全封装同类焊盘并验算阻焊桥",
                 [this]() { RunPadstackManager(); } );
        addPill( "丝印裁切 (S)", "一键丝印避让焊盘裁切 (>=0.15mm) + 统一 0.10mm 细丝印 + 补齐 1 脚圆点",
                 [this]() { RunSilkscreenClip(); } );
        addPill( "占位+装配 (C)", "一键按当前密度余量生成标准 F.CrtYd 占位框与带 1 脚斜角 F.Fab 装配框",
                 [this]() { RunCourtyardAndFab(); } );
        addPill( "EP分窗 (Shift+V)", "为中心散热焊盘自动生成 62% 矩阵钢网开窗与防漏锡散热过孔阵列",
                 [this]() { RunEpStencilAndVias(); } );
        m_densityBtn = addPill( "密度: N (Alt+H)", "循环切换标准 N / 高密 _HD / 手焊 M 焊盘与占位尺寸",
                                [this]() { CycleDensity(); } );
        addPill( "原点归位 (Shift+O)", "一键将封装原点对齐至 SMD 焊盘中心或 THT 1 脚中心",
                [this]() { RunOriginSnap(); } );
        addPill( "一键规范 (Ctrl+Shift+K)", "一次执行原点归位 + 丝印避让裁切 + Courtyard/Fab + EP分窗 + 位号规范",
                 [this]() { RunCleanAll(); } );
        m_dimBtn = addPill( "标尺 (D)", "在画布实时叠加外跨距 Z / 内距 G / 间距 e / 阻焊桥尺寸标尺",
                            [this]() { ToggleDimensionsOverlay(); } );
        addPill( "mm/mil (Q)", "一键瞬切毫米与密耳单位",
                 [this]() { ToggleUnitMmMil(); } );
        addPill( "格点 (G)", "在 0.05 / 0.10 / 0.25 / 0.50 / 0.65 / 1.27 mm 封装常用格点间循环",
                 [this]() { CycleGrid(); } );

        sizer->AddStretchSpacer();

        m_lrcBtn = new wxButton( this, wxID_ANY, wxString::FromUTF8( "LRC 体检 (F9)" ),
                                 wxDefaultPosition, wxSize( -1, 24 ), wxBU_EXACTFIT );
        m_lrcBtn->SetToolTip( wxString::FromUTF8( "点击运行 10 项封装实时体检 (阻焊桥 / 丝印 / 占位框 / 原点 / EP)" ) );
        m_lrcBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { RunLrcReport( true ); } );
        sizer->Add( m_lrcBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, 6 );

        SetSizer( sizer );
        ApplyTheme();
    }

    ~LixteenFpStudioBar() override
    {
        detachOverlay();
    }

    void ApplyTheme()
    {
        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        const bool isDark = ( mode == LIXTEEN_THEME_MODE::DARK );
        const bool isEye  = ( mode == LIXTEEN_THEME_MODE::EYECARE );

        const wxColour bg  = isDark ? wxColour( 27, 31, 39 ) : ( isEye ? wxColour( 234, 242, 236 ) : wxColour( 245, 247, 250 ) );
        const wxColour bbg = isDark ? wxColour( 40, 46, 58 ) : ( isEye ? wxColour( 244, 248, 245 ) : wxColour( 255, 255, 255 ) );
        const wxColour fg  = isDark ? wxColour( 234, 239, 247 ) : wxColour( 24, 30, 42 );

        SetBackgroundColour( bg );
        for( wxButton* b : m_buttons )
        {
            b->SetBackgroundColour( bbg );
            b->SetForegroundColour( fg );
        }
        if( m_lrcBtn )
        {
            m_lrcBtn->SetBackgroundColour( isDark ? wxColour( 22, 68, 52 ) : wxColour( 220, 252, 231 ) );
            m_lrcBtn->SetForegroundColour( isDark ? wxColour( 110, 231, 183 ) : wxColour( 21, 128, 61 ) );
        }
        Refresh();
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
        {
            commit.Remove( masterPad );
        }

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

        // Add segmented paste apertures for EP if requested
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

        // Add thermal via pads inside EP if requested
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
        const auto     allInfo = CollectFootprintPads( fp );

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
                // All non-EP pads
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

    void CycleDensity()
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp ) return;

        const auto prev = m_density;
        if( m_density == library::FootprintDensityLevel::Nominal )
            m_density = library::FootprintDensityLevel::HighDensity;
        else if( m_density == library::FootprintDensityLevel::HighDensity )
            m_density = library::FootprintDensityLevel::HandSolder;
        else
            m_density = library::FootprintDensityLevel::Nominal;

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

        const char* lbl = ( m_density == library::FootprintDensityLevel::HighDensity )
                              ? "密度: _HD (Alt+H)"
                              : ( m_density == library::FootprintDensityLevel::HandSolder ? "密度: M (Alt+H)" : "密度: N (Alt+H)" );
        if( m_densityBtn ) m_densityBtn->SetLabel( wxString::FromUTF8( lbl ) );
        Layout();
        m_frame->GetCanvas()->ForceRefresh();
        RefreshLrcBadge();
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

        // Standardize Reference & Value font sizes (0.80mm x 0.80mm, thickness 0.12mm)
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
        if( m_dimBtn )
            m_dimBtn->SetLabel( wxString::FromUTF8( m_dimOverlay->IsEnabled() ? "标尺: 开 (D)" : "标尺 (D)" ) );
        Layout();
    }

    void ToggleUnitMmMil()
    {
        if( auto* tm = m_frame->GetToolManager() )
        {
            const bool isMm = ( m_frame->GetUserUnits() == EDA_UNITS::MM );
            tm->RunAction( isMm ? ACTIONS::milsUnits : ACTIONS::millimetersUnits, true );
        }
    }

    void CycleGrid()
    {
        static constexpr double kGridsMm[] = { 0.05, 0.10, 0.25, 0.50, 0.65, 1.27 };
        m_gridIdx = ( m_gridIdx + 1 ) % 6;
        if( m_frame->GetCanvas() && m_frame->GetCanvas()->GetGAL() )
        {
            const double g = kGridsMm[ m_gridIdx ];
            m_frame->GetCanvas()->GetGAL()->SetGridSize( VECTOR2D( pcbIUScale.mmToIU( g ), pcbIUScale.mmToIU( g ) ) );
            m_frame->GetCanvas()->ForceRefresh();
            showBanner( wxString::Format( wxString::FromUTF8( "封装格点已切换至 %.2f mm" ), g ) );
        }
    }

    void RunLrcReport( bool aShowBanner )
    {
        FOOTPRINT* fp = getFootprint();
        if( !fp )
        {
            if( m_lrcBtn ) m_lrcBtn->SetLabel( wxString::FromUTF8( "LRC 体检 (F9)" ) );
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

        if( m_lrcBtn )
        {
            if( errs == 0 && warns == 0 )
                m_lrcBtn->SetLabel( wxString::FromUTF8( "LRC 通过 ✓ (F9)" ) );
            else
                m_lrcBtn->SetLabel( wxString::Format( wxString::FromUTF8( "LRC: %d错/%d警 (F9)" ), errs, warns ) );
            Layout();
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

        // Remove old F_SilkS segments/rectangles before inserting clipped clean 0.10mm segments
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
            // Synthesize clean outline around pad bounds before clipping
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

        // Ensure Pin 1 polarity dot exists outside Pin 1 pad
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

        // Replace existing F_CrtYd and F_Fab rectangles/segments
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

        // Add F_CrtYd rectangle
        auto* crt = new PCB_SHAPE( aFp, SHAPE_T::RECTANGLE );
        crt->SetLayer( F_CrtYd );
        crt->SetWidth( pcbIUScale.mmToIU( 0.05 ) );
        crt->SetStart( VECTOR2I( pcbIUScale.mmToIU( m.recommended_courtyard.min_x ),
                                 pcbIUScale.mmToIU( m.recommended_courtyard.min_y ) ) );
        crt->SetEnd( VECTOR2I( pcbIUScale.mmToIU( m.recommended_courtyard.max_x ),
                               pcbIUScale.mmToIU( m.recommended_courtyard.max_y ) ) );
        aCommit.Add( crt );

        // Add F_Fab body outline with Pin-1 45deg chamfer bevel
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

        // Remove any prior paste-only stencil pads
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
    int                                   m_gridIdx    = 1;
    std::vector<wxButton*>                m_buttons;
    wxButton*                             m_densityBtn = nullptr;
    wxButton*                             m_dimBtn     = nullptr;
    wxButton*                             m_lrcBtn     = nullptr;
    std::unique_ptr<LixteenFpDimOverlay>  m_dimOverlay;
};

}  // namespace lixteen::fp_studio
