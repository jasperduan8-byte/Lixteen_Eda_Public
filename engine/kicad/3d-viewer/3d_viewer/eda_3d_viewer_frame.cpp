/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2015-2016 Mario Luzeiro <mrluzeiro@ua.pt>
 * Copyright (C) 2023 CERN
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

#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/string.h>
#include <wx/wupdlock.h>
#include <wx/clipbrd.h>
#include <wx/filedlg.h>
#include <wx/dirdlg.h>
#include <wx/dialog.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/sizer.h>
#include <wx/utils.h>
#include <filesystem>
#include <cmath>
#include <pcbnew_settings.h>
#include <netinfo.h>
#include <project.h>
#include <project/project_file.h>
#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <algorithm>
#include <vector>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif
#include "eda_3d_viewer_frame.h"
#include "dialogs/appearance_controls_3D.h"
#include <dialogs/eda_view_switcher.h>
#include <eda_3d_viewer_settings.h>
#include <3d_rendering/raytracing/render_3d_raytrace_ram.h>
#include <3d_viewer_id.h>
#include <3d_viewer/tools/eda_3d_actions.h>
#include <3d_viewer/tools/eda_3d_controller.h>
#include <3d_viewer/tools/eda_3d_conditions.h>
#include <board.h>
#include <footprint.h>
#include <fmt/format.h>
#include <string_utils.h>
#include <advanced_config.h>
#include <bitmaps.h>
#include <board_design_settings.h>
#include <core/arraydim.h>
#include <dpi_scaling_common.h>
#include <pgm_base.h>
#include <lixteen_theme_bridge.h>
#include <lixteen/contracts/cross_probe_contract.h>
#include <json_common.h>
#include <kiway.h>
#include <mail_type.h>
#include <widgets/ui_common.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/common_settings.h>
#include <settings/settings_manager.h>
#include <tool/action_manager.h>
#include <tool/common_control.h>
#include <tool/tool_manager.h>
#include <tool/tool_dispatcher.h>
#include <tool/action_toolbar.h>
#include <widgets/wx_infobar.h>
#include <widgets/wx_aui_art_providers.h>
#include <widgets/wx_aui_utils.h>
#include <wildcards_and_files_ext.h>
#include <kiplatform/ui.h>
#include <project_pcb.h>
#include <toolbars_3d.h>
#include <lixteen/pcb/video_exporter.h>
#include <wx/filedlg.h>
#include <wx/progdlg.h>

#if defined(__linux__) || defined(__FreeBSD__)
#include <spacenav/libspnav_driver.h>
#include <3d_spacenav/spnav_viewer_plugin.h>
#else
#include <3d_navlib/nl_3d_viewer_plugin.h>
#endif

/**
 * Flag to enable 3D viewer main frame window debug tracing.
 *
 * Use "KI_TRACE_EDA_3D_VIEWER" to enable.
 *
 * @ingroup trace_env_vars
 */
namespace
{
class Lixteen3DTopNavBar : public wxPanel
{
public:
    explicit Lixteen3DTopNavBar( EDA_3D_VIEWER_FRAME* aViewer ) :
            wxPanel( aViewer, wxID_ANY, wxDefaultPosition,
                     wxSize( -1, aViewer->FromDIP( LixteenScaleUiDip( 42 ) ) ),
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE ),
            m_viewer( aViewer )
    {
        SetName( wxS( "LixteenSkipTheme" ) );
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( -1, aViewer->FromDIP( LixteenScaleUiDip( 42 ) ) ) );

        Bind( wxEVT_PAINT, &Lixteen3DTopNavBar::OnPaint, this );
        Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
        Bind( wxEVT_MOTION, &Lixteen3DTopNavBar::OnMotion, this );
        Bind( wxEVT_LEAVE_WINDOW, &Lixteen3DTopNavBar::OnLeave, this );
        Bind( wxEVT_LEFT_UP, &Lixteen3DTopNavBar::OnLeftUp, this );
    }

    wxSize DoGetBestSize() const override
    {
        const int h = m_viewer ? m_viewer->FromDIP( LixteenScaleUiDip( 42 ) ) : 42;
        return wxSize( m_viewer ? m_viewer->FromDIP( 960 ) : 960, h );
    }

    void SetCrossProbeHint( const wxString& aHint )
    {
        if( m_hint != aHint )
        {
            m_hint = aHint;
            Refresh( false );
        }
    }

    void SetMeasureState( bool aActive, bool aMetric, const wxString& aReadout )
    {
        if( m_measureActive != aActive || m_measureMetric != aMetric || m_measureReadout != aReadout )
        {
            m_measureActive  = aActive;
            m_measureMetric  = aMetric;
            m_measureReadout = aReadout;
            Refresh( false );
        }
    }

private:
    enum class HitZone
    {
        None = 0,
        BackTo2D,
        JumpToSch,
        ViewTop,
        ViewBottom,
        ViewFront,
        ViewIso,
        FitView,
        FlipBoard,
        ToggleOrtho,
        ToggleRaytrace,
        ToggleMeasure,
        ToggleUnits,
        ExportStep,
        ExportDxf,
        ExportPng,
        ExportMultiView,
        ToggleLayers,
        ClearHighlight,
        HintJumpSch
    };

    enum class GlyphKind
    {
        None = 0,
        BackArrow,
        FitFrame,
        FlipArrows,
        OrthoCube,
        RaySparkle,
        MeasureRuler,
        ExportCube,
        CameraShot,
        MultiViewGrid,
        SidebarRight
    };

    struct LayoutRects
    {
        wxRect backRect;
        wxRect schRect;
        wxRect viewSegTrack;
        wxRect viewTopRect;
        wxRect viewBotRect;
        wxRect viewFrontRect;
        wxRect viewIsoRect;
        wxRect fitRect;
        wxRect flipRect;
        wxRect orthoRect;
        wxRect rayRect;
        int    sepAfterViewX = -1;
        wxRect measureRect;
        wxRect unitRect;
        wxRect stepRect;
        wxRect dxfRect;
        wxRect pngRect;
        wxRect multiViewRect;
        int    sepBeforeLayersX = -1;
        wxRect layersRect;
        wxRect clearRect;
        wxRect hintRect;
    };

    LayoutRects computeRects() const
    {
        LayoutRects  r;
        const wxSize sz   = GetClientSize();
        const int    h    = std::max( FromDIP( 26 ), sz.y - FromDIP( 12 ) );
        const int    y    = ( sz.y - h ) / 2;
        const int    gap  = FromDIP( 4 );
        const int    icon = FromDIP( 28 );
        int          x    = FromDIP( 10 );

        // 1. Compact Apple Blue primary Return-to-2D pill + Jump-to-Schematic pill
        r.backRect = wxRect( x, y, FromDIP( 84 ), h );
        x          = r.backRect.GetRight() + gap;
        r.schRect  = wxRect( x, y, FromDIP( 64 ), h );
        x          = r.schRect.GetRight() + FromDIP( 8 );

        // 2. macOS Sequoia Segmented Camera Preset capsule: 顶 | 底 | 正 | 等轴
        const int segPad = FromDIP( 2 );
        const int segH   = h;
        const int wTop   = FromDIP( 32 );
        const int wBot   = FromDIP( 32 );
        const int wFront = FromDIP( 32 );
        const int wIso   = FromDIP( 44 );
        const int segW   = segPad * 2 + wTop + wBot + wFront + wIso;
        r.viewSegTrack   = wxRect( x, y, segW, segH );
        int sx           = x + segPad;
        const int sy     = y + segPad;
        const int sh     = std::max( 16, segH - segPad * 2 );
        r.viewTopRect    = wxRect( sx, sy, wTop, sh );
        sx += wTop;
        r.viewBotRect    = wxRect( sx, sy, wBot, sh );
        sx += wBot;
        r.viewFrontRect  = wxRect( sx, sy, wFront, sh );
        sx += wFront;
        r.viewIsoRect    = wxRect( sx, sy, wIso, sh );
        x                = r.viewSegTrack.GetRight() + FromDIP( 8 );

        // 3. Crisp SF-Symbol vector icon cluster: Fit, Flip, Ortho, Raytrace
        r.fitRect   = wxRect( x, y, icon, h );
        x           = r.fitRect.GetRight() + gap;
        r.flipRect  = wxRect( x, y, icon, h );
        x           = r.flipRect.GetRight() + gap;
        r.orthoRect = wxRect( x, y, icon, h );
        x           = r.orthoRect.GetRight() + gap;
        r.rayRect   = wxRect( x, y, icon, h );
        x           = r.rayRect.GetRight() + FromDIP( 8 );

        r.sepAfterViewX = x;
        x += FromDIP( 9 );

        // 4. Compact 3D Measure + Unit cluster
        r.measureRect = wxRect( x, y, FromDIP( 64 ), h );
        x             = r.measureRect.GetRight() + gap;
        r.unitRect    = wxRect( x, y, FromDIP( 42 ), h );
        x             = r.unitRect.GetRight() + FromDIP( 8 );

        // 5. Right-aligned Export & Inspector cluster (graceful collapse on very narrow windows)
        int       rx      = sz.x - FromDIP( 10 );
        const int layersW = FromDIP( 68 );
        const int mvW     = FromDIP( 66 );
        const int pngW    = FromDIP( 56 );
        const int dxfW    = FromDIP( 42 );
        const int stepW   = FromDIP( 60 );

        if( rx - layersW > x + FromDIP( 12 ) )
        {
            r.layersRect = wxRect( rx - layersW, y, layersW, h );
            rx           = r.layersRect.GetLeft() - FromDIP( 8 );
            r.sepBeforeLayersX = rx;
            rx -= FromDIP( 9 );
        }
        if( rx - mvW > x + FromDIP( 12 ) )
        {
            r.multiViewRect = wxRect( rx - mvW, y, mvW, h );
            rx              = r.multiViewRect.GetLeft() - gap;
        }
        if( rx - pngW > x + FromDIP( 12 ) )
        {
            r.pngRect = wxRect( rx - pngW, y, pngW, h );
            rx        = r.pngRect.GetLeft() - gap;
        }
        if( rx - dxfW > x + FromDIP( 12 ) )
        {
            r.dxfRect = wxRect( rx - dxfW, y, dxfW, h );
            rx        = r.dxfRect.GetLeft() - gap;
        }
        if( rx - stepW > x + FromDIP( 12 ) )
        {
            r.stepRect = wxRect( rx - stepW, y, stepW, h );
            rx         = r.stepRect.GetLeft() - FromDIP( 8 );
        }

        if( !m_measureActive && !m_hint.IsEmpty() && rx - FromDIP( 54 ) > x + FromDIP( 10 ) )
        {
            const int clearW = FromDIP( 54 );
            r.clearRect      = wxRect( rx - clearW, y, clearW, h );
            const int hintL  = r.unitRect.GetRight() + FromDIP( 8 );
            const int hintR  = r.clearRect.GetLeft() - FromDIP( 8 );
            if( hintR > hintL + FromDIP( 40 ) )
                r.hintRect = wxRect( hintL, y, hintR - hintL, h );
        }

        return r;
    }

    HitZone hitTest( const wxPoint& aPos ) const
    {
        const LayoutRects r = computeRects();
        if( r.backRect.Contains( aPos ) )
            return HitZone::BackTo2D;
        if( r.schRect.Contains( aPos ) )
            return HitZone::JumpToSch;
        if( r.viewTopRect.Contains( aPos ) )
            return HitZone::ViewTop;
        if( r.viewBotRect.Contains( aPos ) )
            return HitZone::ViewBottom;
        if( r.viewFrontRect.Contains( aPos ) )
            return HitZone::ViewFront;
        if( r.viewIsoRect.Contains( aPos ) )
            return HitZone::ViewIso;
        if( r.fitRect.Contains( aPos ) )
            return HitZone::FitView;
        if( r.flipRect.Contains( aPos ) )
            return HitZone::FlipBoard;
        if( r.orthoRect.Contains( aPos ) )
            return HitZone::ToggleOrtho;
        if( r.rayRect.Contains( aPos ) )
            return HitZone::ToggleRaytrace;
        if( r.measureRect.Contains( aPos ) )
            return HitZone::ToggleMeasure;
        if( r.unitRect.Contains( aPos ) )
            return HitZone::ToggleUnits;
        if( !r.stepRect.IsEmpty() && r.stepRect.Contains( aPos ) )
            return HitZone::ExportStep;
        if( !r.dxfRect.IsEmpty() && r.dxfRect.Contains( aPos ) )
            return HitZone::ExportDxf;
        if( !r.pngRect.IsEmpty() && r.pngRect.Contains( aPos ) )
            return HitZone::ExportPng;
        if( !r.multiViewRect.IsEmpty() && r.multiViewRect.Contains( aPos ) )
            return HitZone::ExportMultiView;
        if( !r.layersRect.IsEmpty() && r.layersRect.Contains( aPos ) )
            return HitZone::ToggleLayers;
        if( !r.clearRect.IsEmpty() && r.clearRect.Contains( aPos ) )
            return HitZone::ClearHighlight;
        if( !r.hintRect.IsEmpty() && r.hintRect.Contains( aPos ) )
            return HitZone::HintJumpSch;
        return HitZone::None;
    }

    wxString tooltipForZone( HitZone aZone ) const
    {
        switch( aZone )
        {
        case HitZone::BackTo2D:       return wxString::FromUTF8( "返回 2D PCB 编辑器 (Alt+2 / Esc)" );
        case HitZone::JumpToSch:      return wxString::FromUTF8( "跳转到原理图并联动高亮当前器件 / 网络 (F4 / Alt+1)" );
        case HitZone::HintJumpSch:    return wxString::FromUTF8( "点击跳转到原理图定位此联动目标 (F4)" );
        case HitZone::ViewTop:        return wxString::FromUTF8( "俯视图 · 查看板卡顶面 (Z)" );
        case HitZone::ViewBottom:     return wxString::FromUTF8( "仰视图 · 查看板卡底面 (Shift+Z)" );
        case HitZone::ViewFront:      return wxString::FromUTF8( "前视图 · 侧视检查器件高度 (Y)" );
        case HitZone::ViewIso:        return wxString::FromUTF8( "等轴视图并适配居中" );
        case HitZone::FitView:        return wxString::FromUTF8( "居中适配整板视角" );
        case HitZone::FlipBoard:      return wxString::FromUTF8( "翻转正反面 (F)" );
        case HitZone::ToggleOrtho:    return wxString::FromUTF8( "切换正交投影 / 透视投影" );
        case HitZone::ToggleRaytrace: return wxString::FromUTF8( "切换照片级光线追踪渲染" );
        case HitZone::ToggleMeasure:  return wxString::FromUTF8( "3D 空间距离与高度测量 (M)" );
        case HitZone::ToggleUnits:    return wxString::FromUTF8( "切换测量单位 mm / mil (U)" );
        case HitZone::ExportStep:     return wxString::FromUTF8( "导出整板 3D STEP 模型 (.step)" );
        case HitZone::ExportDxf:      return wxString::FromUTF8( "导出整板 2D 结构外框 (.dxf)" );
        case HitZone::ExportPng:      return wxString::FromUTF8( "自由拉框截图（支持标注、复制到剪贴板或另存为图片）" );
        case HitZone::ExportMultiView: return wxString::FromUTF8( "快速批量导出统一尺寸多视角 3D 视图（前后左右 / 顶底 / 等轴）" );
        case HitZone::ToggleLayers:   return wxString::FromUTF8( "显示 / 隐藏右侧 3D 外观与层管理面板" );
        case HitZone::ClearHighlight: return wxString::FromUTF8( "清除原理图联动高亮" );
        default:                      return wxEmptyString;
        }
    }

    void OnMotion( wxMouseEvent& aEvt )
    {
        const HitZone z = hitTest( aEvt.GetPosition() );
        if( z != m_hover )
        {
            m_hover = z;
            SetCursor( z == HitZone::None ? wxNullCursor : wxCursor( wxCURSOR_HAND ) );
            const wxString tip = tooltipForZone( z );
            if( tip.IsEmpty() )
                UnsetToolTip();
            else
                SetToolTip( tip );
            Refresh( false );
        }
        aEvt.Skip();
    }

    void OnLeave( wxMouseEvent& aEvt )
    {
        if( m_hover != HitZone::None )
        {
            m_hover = HitZone::None;
            SetCursor( wxNullCursor );
            UnsetToolTip();
            Refresh( false );
        }
        aEvt.Skip();
    }

    void OnLeftUp( wxMouseEvent& aEvt )
    {
        if( !m_viewer )
            return;

        TOOL_MANAGER* tm = m_viewer->GetToolManager();
        switch( hitTest( aEvt.GetPosition() ) )
        {
        case HitZone::BackTo2D:
            m_viewer->ReturnTo2DPcb();
            break;
        case HitZone::JumpToSch:
        case HitZone::HintJumpSch:
            m_viewer->JumpToSchematic();
            break;
        case HitZone::ViewTop:
            m_activeViewPreset = 0;
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::viewTop );
            Refresh( false );
            break;
        case HitZone::ViewBottom:
            m_activeViewPreset = 1;
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::viewBottom );
            Refresh( false );
            break;
        case HitZone::ViewFront:
            m_activeViewPreset = 2;
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::viewFront );
            Refresh( false );
            break;
        case HitZone::ViewIso:
            m_activeViewPreset = 3;
            m_viewer->ShowIsometricView();
            Refresh( false );
            break;
        case HitZone::FitView:
            if( tm )
                tm->RunAction( ACTIONS::zoomFitScreen );
            break;
        case HitZone::FlipBoard:
            if( EDA_3D_CANVAS* c = m_viewer->GetCanvas() )
                c->SetView3D( VIEW3D_TYPE::VIEW3D_FLIP );
            break;
        case HitZone::ToggleOrtho:
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::toggleOrtho );
            Refresh( false );
            break;
        case HitZone::ToggleRaytrace:
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::toggleRaytacing );
            Refresh( false );
            break;
        case HitZone::ToggleMeasure:
            m_viewer->ToggleMeasureMode();
            break;
        case HitZone::ToggleUnits:
            m_viewer->ToggleMeasureUnits();
            break;
        case HitZone::ExportStep:
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::exportBoardStep );
            break;
        case HitZone::ExportDxf:
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::exportBoardDxf );
            break;
        case HitZone::ExportPng:
            m_viewer->LaunchInteractiveScreenshot();
            break;
        case HitZone::ExportMultiView:
            m_viewer->LaunchMultiViewExportDialog();
            break;
        case HitZone::ToggleLayers:
            if( tm )
                tm->RunAction( EDA_3D_ACTIONS::showLayersManager );
            Refresh( false );
            break;
        case HitZone::ClearHighlight:
            m_viewer->ClearCrossProbeHighlight();
            break;
        default:
            aEvt.Skip();
            break;
        }
    }

    void drawVectorGlyph( wxGraphicsContext* aGc, GlyphKind aKind, double aCx, double aCy,
                          double aSz, const wxColour& aCol ) const
    {
        if( !aGc || aKind == GlyphKind::None )
            return;

        const double s      = aSz * 0.5;
        const double stroke = std::max( 1.35, aSz * 0.115 );

        const int  maxC      = std::max( { aCol.Red(), aCol.Green(), aCol.Blue() } );
        const int  minC      = std::min( { aCol.Red(), aCol.Green(), aCol.Blue() } );
        const bool isWhite   = ( minC >= 242 );
        const bool isNeutral = !isWhite && ( ( maxC - minC ) <= 28 );
        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        const bool               dark = ( mode == LIXTEEN_THEME_MODE::DARK );
        const bool               eye  = ( mode == LIXTEEN_THEME_MODE::EYECARE );

        const wxColour cBlue   = dark ? wxColour( 74, 168, 255 )  : ( eye ? wxColour( 14, 112, 219 ) : wxColour( 10, 122, 255 ) );
        const wxColour cTeal   = dark ? wxColour( 66, 214, 238 )  : ( eye ? wxColour( 12, 138, 156 ) : wxColour( 0, 154, 182 ) );
        const wxColour cGreen  = dark ? wxColour( 52, 214, 114 )  : ( eye ? wxColour( 26, 146, 76 )  : wxColour( 30, 168, 86 ) );
        const wxColour cAmber  = dark ? wxColour( 255, 166, 43 )  : ( eye ? wxColour( 206, 110, 10 ) : wxColour( 226, 122, 12 ) );
        const wxColour cIndigo = dark ? wxColour( 168, 138, 255 ) : ( eye ? wxColour( 98, 80, 206 )  : wxColour( 108, 86, 226 ) );

        const unsigned char fillA = isWhite ? 58 : ( dark ? 56 : 44 );
        auto pickAcc = [&]( const wxColour& ideal ) -> wxColour
        {
            return isWhite ? wxColour( 255, 255, 255 ) : ( isNeutral ? ideal : aCol );
        };
        auto alphaOf = [&]( const wxColour& c, unsigned char a ) -> wxColour
        {
            return wxColour( c.Red(), c.Green(), c.Blue(), a );
        };
        auto mkPen = [&]( const wxColour& c, double w )
        {
            return aGc->CreatePen( wxGraphicsPenInfo( c, w ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) );
        };

        aGc->SetPen( mkPen( aCol, stroke ) );
        aGc->SetBrush( *wxTRANSPARENT_BRUSH );

        switch( aKind )
        {
        case GlyphKind::BackArrow:
        {
            aGc->StrokeLine( aCx + s * 0.65, aCy, aCx - s * 0.55, aCy );
            wxPoint2DDouble head[3] = {
                wxPoint2DDouble( aCx - s * 0.08, aCy - s * 0.52 ),
                wxPoint2DDouble( aCx - s * 0.62, aCy ),
                wxPoint2DDouble( aCx - s * 0.08, aCy + s * 0.52 ),
            };
            aGc->StrokeLines( 3, head );
            break;
        }
        case GlyphKind::FitFrame:
        {
            const wxColour acc = pickAcc( cBlue );
            const double   d   = s * 0.78;
            const double   k   = s * 0.34;
            wxPoint2DDouble tl[3] = { { aCx - d, aCy - d + k }, { aCx - d, aCy - d }, { aCx - d + k, aCy - d } };
            wxPoint2DDouble tr[3] = { { aCx + d - k, aCy - d }, { aCx + d, aCy - d }, { aCx + d, aCy - d + k } };
            wxPoint2DDouble bl[3] = { { aCx - d, aCy + d - k }, { aCx - d, aCy + d }, { aCx - d + k, aCy + d } };
            wxPoint2DDouble br[3] = { { aCx + d - k, aCy + d }, { aCx + d, aCy + d }, { aCx + d, aCy + d - k } };
            aGc->StrokeLines( 3, tl );
            aGc->StrokeLines( 3, tr );
            aGc->StrokeLines( 3, bl );
            aGc->StrokeLines( 3, br );
            aGc->SetBrush( aGc->CreateBrush( wxBrush( alphaOf( acc, fillA ) ) ) );
            aGc->SetPen( mkPen( acc, stroke ) );
            aGc->DrawRoundedRectangle( aCx - s * 0.28, aCy - s * 0.28, s * 0.56, s * 0.56, s * 0.14 );
            break;
        }
        case GlyphKind::FlipArrows:
        {
            const wxColour acc1 = pickAcc( cIndigo );
            const wxColour acc2 = isWhite ? wxColour( 255, 255, 255 ) : ( isNeutral ? cBlue : aCol );
            aGc->SetPen( mkPen( acc1, stroke ) );
            aGc->StrokeLine( aCx - s * 0.72, aCy - s * 0.26, aCx + s * 0.68, aCy - s * 0.26 );
            wxPoint2DDouble rHead[3] = {
                { aCx + s * 0.34, aCy - s * 0.58 },
                { aCx + s * 0.72, aCy - s * 0.26 },
                { aCx + s * 0.34, aCy + s * 0.06 }
            };
            aGc->StrokeLines( 3, rHead );

            aGc->SetPen( mkPen( acc2, stroke ) );
            aGc->StrokeLine( aCx + s * 0.72, aCy + s * 0.30, aCx - s * 0.68, aCy + s * 0.30 );
            wxPoint2DDouble lHead[3] = {
                { aCx - s * 0.34, aCy - s * 0.02 },
                { aCx - s * 0.72, aCy + s * 0.30 },
                { aCx - s * 0.34, aCy + s * 0.62 }
            };
            aGc->StrokeLines( 3, lHead );
            break;
        }
        case GlyphKind::OrthoCube:
        {
            const wxColour acc = pickAcc( cGreen );
            const double   w   = s * 0.74;
            const double   h   = s * 0.42;
            const double   v   = s * 0.84;
            wxGraphicsPath top = aGc->CreatePath();
            top.MoveToPoint( aCx, aCy - v );
            top.AddLineToPoint( aCx + w, aCy - h );
            top.AddLineToPoint( aCx, aCy );
            top.AddLineToPoint( aCx - w, aCy - h );
            top.CloseSubpath();
            aGc->SetPen( *wxTRANSPARENT_PEN );
            aGc->SetBrush( aGc->CreateBrush( wxBrush( alphaOf( acc, fillA ) ) ) );
            aGc->FillPath( top );

            aGc->SetBrush( *wxTRANSPARENT_BRUSH );
            aGc->SetPen( mkPen( aCol, stroke ) );
            wxPoint2DDouble hex[7] = {
                { aCx,     aCy - v },
                { aCx + w, aCy - h },
                { aCx + w, aCy + h },
                { aCx,     aCy + v },
                { aCx - w, aCy + h },
                { aCx - w, aCy - h },
                { aCx,     aCy - v }
            };
            aGc->StrokeLines( 7, hex );
            aGc->SetPen( mkPen( acc, stroke ) );
            aGc->StrokeLine( aCx - w, aCy - h, aCx, aCy );
            aGc->StrokeLine( aCx + w, aCy - h, aCx, aCy );
            aGc->StrokeLine( aCx, aCy, aCx, aCy + v );
            break;
        }
        case GlyphKind::RaySparkle:
        {
            const wxColour acc = pickAcc( cAmber );
            wxGraphicsPath p   = aGc->CreatePath();
            const double   rOut = s * 0.86;
            const double   rIn  = s * 0.24;
            p.MoveToPoint( aCx, aCy - rOut );
            p.AddQuadCurveToPoint( aCx + rIn * 0.5, aCy - rIn * 0.5, aCx + rOut, aCy );
            p.AddQuadCurveToPoint( aCx + rIn * 0.5, aCy + rIn * 0.5, aCx, aCy + rOut );
            p.AddQuadCurveToPoint( aCx - rIn * 0.5, aCy + rIn * 0.5, aCx - rOut, aCy );
            p.AddQuadCurveToPoint( aCx - rIn * 0.5, aCy - rIn * 0.5, aCx, aCy - rOut );
            p.CloseSubpath();
            aGc->SetBrush( aGc->CreateBrush( wxBrush( alphaOf( acc, fillA + 20 ) ) ) );
            aGc->SetPen( mkPen( acc, stroke ) );
            aGc->DrawPath( p );
            break;
        }
        case GlyphKind::MeasureRuler:
        {
            const wxColour acc = pickAcc( cIndigo );
            const double   d   = s * 0.78;
            aGc->SetBrush( aGc->CreateBrush( wxBrush( alphaOf( acc, fillA ) ) ) );
            aGc->SetPen( mkPen( aCol, stroke ) );
            aGc->DrawRoundedRectangle( aCx - d, aCy - s * 0.42, d * 2.0, s * 0.84, s * 0.16 );
            aGc->SetPen( mkPen( acc, stroke * 0.9 ) );
            aGc->StrokeLine( aCx - d * 0.45, aCy - s * 0.40, aCx - d * 0.45, aCy + s * 0.04 );
            aGc->StrokeLine( aCx,            aCy - s * 0.40, aCx,            aCy + s * 0.16 );
            aGc->StrokeLine( aCx + d * 0.45, aCy - s * 0.40, aCx + d * 0.45, aCy + s * 0.04 );
            break;
        }
        case GlyphKind::ExportCube:
        {
            const wxColour acc = pickAcc( cBlue );
            const double   w   = s * 0.68;
            wxPoint2DDouble tray[4] = {
                { aCx - w, aCy + s * 0.08 },
                { aCx - w, aCy + s * 0.74 },
                { aCx + w, aCy + s * 0.74 },
                { aCx + w, aCy + s * 0.08 }
            };
            aGc->StrokeLines( 4, tray );
            aGc->SetPen( mkPen( acc, stroke ) );
            aGc->StrokeLine( aCx, aCy + s * 0.30, aCx, aCy - s * 0.72 );
            wxPoint2DDouble arrow[3] = {
                { aCx - s * 0.38, aCy - s * 0.34 },
                { aCx,            aCy - s * 0.76 },
                { aCx + s * 0.38, aCy - s * 0.34 }
            };
            aGc->StrokeLines( 3, arrow );
            break;
        }
        case GlyphKind::CameraShot:
        {
            const wxColour acc = pickAcc( cTeal );
            const double   w   = s * 0.82;
            const double   h   = s * 0.58;
            aGc->SetBrush( aGc->CreateBrush( wxBrush( alphaOf( acc, fillA ) ) ) );
            aGc->SetPen( mkPen( aCol, stroke ) );
            aGc->DrawRoundedRectangle( aCx - w, aCy - h * 0.72, w * 2.0, h * 1.62, s * 0.24 );
            aGc->StrokeLine( aCx - s * 0.30, aCy - h * 0.72, aCx - s * 0.16, aCy - h * 1.12 );
            aGc->StrokeLine( aCx - s * 0.16, aCy - h * 1.12, aCx + s * 0.16, aCy - h * 1.12 );
            aGc->StrokeLine( aCx + s * 0.16, aCy - h * 1.12, aCx + s * 0.30, aCy - h * 0.72 );
            aGc->SetPen( mkPen( acc, stroke ) );
            aGc->SetBrush( *wxTRANSPARENT_BRUSH );
            aGc->DrawEllipse( aCx - s * 0.30, aCy - s * 0.18, s * 0.60, s * 0.60 );
            break;
        }
        case GlyphKind::MultiViewGrid:
        {
            const wxColour acc = pickAcc( cGreen );
            const double   g   = s * 0.16;
            const double   box = s * 0.68;
            const double   r   = s * 0.16;
            aGc->SetBrush( aGc->CreateBrush( wxBrush( alphaOf( acc, fillA + 12 ) ) ) );
            aGc->SetPen( mkPen( acc, stroke ) );
            aGc->DrawRoundedRectangle( aCx - g * 0.5 - box, aCy - g * 0.5 - box, box, box, r );
            aGc->SetBrush( *wxTRANSPARENT_BRUSH );
            aGc->SetPen( mkPen( aCol, stroke ) );
            aGc->DrawRoundedRectangle( aCx + g * 0.5,       aCy - g * 0.5 - box, box, box, r );
            aGc->DrawRoundedRectangle( aCx - g * 0.5 - box, aCy + g * 0.5,       box, box, r );
            aGc->DrawRoundedRectangle( aCx + g * 0.5,       aCy + g * 0.5,       box, box, r );
            break;
        }
        case GlyphKind::SidebarRight:
        {
            const wxColour acc = pickAcc( cBlue );
            const double   w   = s * 0.80;
            const double   h   = s * 0.66;
            aGc->SetPen( *wxTRANSPARENT_PEN );
            aGc->SetBrush( aGc->CreateBrush( wxBrush( alphaOf( acc, fillA ) ) ) );
            aGc->DrawRoundedRectangle( aCx + w * 0.25, aCy - h, w * 0.75, h * 2.0, s * 0.16 );
            aGc->SetBrush( *wxTRANSPARENT_BRUSH );
            aGc->SetPen( mkPen( aCol, stroke ) );
            aGc->DrawRoundedRectangle( aCx - w, aCy - h, w * 2.0, h * 2.0, s * 0.24 );
            aGc->StrokeLine( aCx + w * 0.25, aCy - h, aCx + w * 0.25, aCy + h );
            break;
        }
        default:
            break;
        }
    }

    void OnPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const wxSize              sz  = GetClientSize();
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

        dc.SetBrush( wxBrush( pal.chromeBg ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        dc.SetPen( wxPen( pal.hairline, 1 ) );
        dc.DrawLine( 0, sz.y - 1, sz.x, sz.y - 1 );

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        wxFont regFont = GetFont();
        regFont.SetPointSize( std::max( 9, regFont.GetPointSize() ) );
        regFont.SetWeight( wxFONTWEIGHT_NORMAL );
        wxFont medFont = regFont;
        medFont.SetWeight( wxFONTWEIGHT_MEDIUM );
        wxFont semiFont = regFont;
        semiFont.SetWeight( wxFONTWEIGHT_SEMIBOLD );

        const LayoutRects rects = computeRects();
        const double      rad   = FromDIP( 7 );
        const double      icoSz = static_cast<double>( FromDIP( 13 ) );

        // Live 3D state queries for toggle highlights
        const bool isOrtho = m_viewer && ( m_viewer->GetCurrentCamera().GetProjection() == PROJECTION_TYPE::ORTHO );
        const bool isRay   = m_viewer && m_viewer->GetAdapter().m_Cfg
                             && ( m_viewer->GetAdapter().m_Cfg->m_Render.engine != RENDER_ENGINE::OPENGL );
        const bool layersShown = m_viewer && m_viewer->GetAdapter().m_Cfg
                                 && m_viewer->GetAdapter().m_Cfg->m_AuiPanels.show_layer_manager;

        auto drawPrimaryPill = [&]( const wxRect& aRc, GlyphKind aGlyph, const wxString& aLabel, bool aHot )
        {
            if( aRc.IsEmpty() )
                return;
            const double   x    = static_cast<double>( aRc.x );
            const double   y    = static_cast<double>( aRc.y );
            const double   w    = static_cast<double>( aRc.width );
            const double   h    = static_cast<double>( aRc.height );
            const wxColour base = aHot ? pal.accentBlue.ChangeLightness( 108 ) : pal.accentBlue;

            if( !pal.dark )
            {
                gc->SetBrush( wxBrush( wxColour( base.Red(), base.Green(), base.Blue(), 34 ) ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( x, y + 1.0, w, h, rad );
            }
            gc->SetBrush( gc->CreateLinearGradientBrush(
                    x, y, x, y + h, base.ChangeLightness( 112 ), base.ChangeLightness( 93 ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( x, y, w, h, rad );
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( wxPen( wxColour( 255, 255, 255, 62 ), 1.0 ) );
            gc->DrawRoundedRectangle( x + 0.6, y + 0.6, w - 1.2, h - 1.2, std::max( 2.0, rad - 0.6 ) );

            gc->SetFont( semiFont, *wxWHITE );
            double tw = 0.0, th = 0.0;
            gc->GetTextExtent( aLabel, &tw, &th );
            const double gap     = FromDIP( 4 );
            const double content = icoSz + gap + tw;
            const double cx0     = x + ( w - content ) * 0.5;
            drawVectorGlyph( gc.get(), aGlyph, cx0 + icoSz * 0.5, y + h * 0.5, icoSz, *wxWHITE );
            gc->DrawText( aLabel, cx0 + icoSz + gap, y + ( h - th ) * 0.5 );
        };

        auto drawBorderlessTool = [&]( const wxRect& aRc, GlyphKind aGlyph, const wxString& aLabel,
                                       bool aActive, bool aHot )
        {
            if( aRc.IsEmpty() )
                return;
            const double x = static_cast<double>( aRc.x );
            const double y = static_cast<double>( aRc.y );
            const double w = static_cast<double>( aRc.width );
            const double h = static_cast<double>( aRc.height );

            wxColour fg = pal.textToolbarIdle;
            if( aActive )
            {
                gc->SetBrush( wxBrush( aHot ? pal.accentBlue : pal.accentBlueSoftBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( x, y, w, h, rad );
                fg = aHot ? *wxWHITE : pal.accentBlueSoftFg;
            }
            else if( aHot )
            {
                gc->SetBrush( wxBrush( pal.btnHoverBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( x, y, w, h, rad );
                fg = pal.textPrimary;
            }

            if( aLabel.IsEmpty() )
            {
                drawVectorGlyph( gc.get(), aGlyph, x + w * 0.5, y + h * 0.5, icoSz, fg );
            }
            else if( aGlyph == GlyphKind::None )
            {
                gc->SetFont( aActive ? semiFont : medFont, fg );
                double tw = 0.0, th = 0.0;
                gc->GetTextExtent( aLabel, &tw, &th );
                gc->DrawText( aLabel, x + ( w - tw ) * 0.5, y + ( h - th ) * 0.5 );
            }
            else
            {
                gc->SetFont( aActive ? semiFont : medFont, fg );
                double tw = 0.0, th = 0.0;
                gc->GetTextExtent( aLabel, &tw, &th );
                const double gap     = FromDIP( 4 );
                const double content = icoSz + gap + tw;
                const double cx0     = x + ( w - content ) * 0.5;
                drawVectorGlyph( gc.get(), aGlyph, cx0 + icoSz * 0.5, y + h * 0.5, icoSz, fg );
                gc->DrawText( aLabel, cx0 + icoSz + gap, y + ( h - th ) * 0.5 );
            }
        };

        // 1. Primary Return to 2D button + Schematic cross-probe jump button
        drawPrimaryPill( rects.backRect, GlyphKind::BackArrow, wxString::FromUTF8( "返回 2D" ),
                         m_hover == HitZone::BackTo2D );
        drawBorderlessTool( rects.schRect, GlyphKind::None, wxString::FromUTF8( "原理图" ),
                            !m_hint.IsEmpty(), m_hover == HitZone::JumpToSch );

        // 2. macOS Sequoia Segmented Camera View Switcher (顶 | 底 | 正 | 等轴)
        {
            const wxRect& tr = rects.viewSegTrack;
            gc->SetBrush( wxBrush( pal.pillSlotBg ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( tr.x, tr.y, tr.width, tr.height, FromDIP( 8 ) );

            struct SegSpec { wxRect rc; const char* lbl; HitZone hz; int idx; };
            const SegSpec segs[4] = {
                { rects.viewTopRect,   "顶",   HitZone::ViewTop,    0 },
                { rects.viewBotRect,   "底",   HitZone::ViewBottom, 1 },
                { rects.viewFrontRect, "正",   HitZone::ViewFront,  2 },
                { rects.viewIsoRect,   "等轴", HitZone::ViewIso,    3 },
            };

            for( const SegSpec& s : segs )
            {
                const bool active = ( m_activeViewPreset == s.idx );
                const bool hot    = ( m_hover == s.hz );
                const double sr   = FromDIP( 6 );
                if( active )
                {
                    if( !pal.dark )
                    {
                        gc->SetBrush( wxBrush( wxColour( 0, 0, 0, 14 ) ) );
                        gc->SetPen( *wxTRANSPARENT_PEN );
                        gc->DrawRoundedRectangle( s.rc.x, s.rc.y + 1.0, s.rc.width, s.rc.height, sr );
                    }
                    gc->SetBrush( wxBrush( pal.pillActiveBg ) );
                    gc->SetPen( wxPen( pal.dark ? wxColour( 255, 255, 255, 22 ) : pal.pillActiveBorder, 1.0 ) );
                    gc->DrawRoundedRectangle( s.rc.x + 0.5, s.rc.y + 0.5,
                                              s.rc.width - 1.0, s.rc.height - 1.0, sr );
                }
                else if( hot )
                {
                    gc->SetBrush( wxBrush( pal.btnHoverBg ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( s.rc.x, s.rc.y, s.rc.width, s.rc.height, sr );
                }

                const wxColour fg = active ? pal.textPrimary : ( hot ? pal.textPrimary : pal.textSecondary );
                gc->SetFont( active ? semiFont : regFont, fg );
                const wxString txt = wxString::FromUTF8( s.lbl );
                double tw = 0.0, th = 0.0;
                gc->GetTextExtent( txt, &tw, &th );
                gc->DrawText( txt, s.rc.x + ( s.rc.width - tw ) * 0.5,
                              s.rc.y + ( s.rc.height - th ) * 0.5 );
            }
        }

        // 3. Borderless Apple SF-Symbol icon tools
        drawBorderlessTool( rects.fitRect,   GlyphKind::FitFrame,   wxEmptyString, false,   m_hover == HitZone::FitView );
        drawBorderlessTool( rects.flipRect,  GlyphKind::FlipArrows, wxEmptyString, false,   m_hover == HitZone::FlipBoard );
        drawBorderlessTool( rects.orthoRect, GlyphKind::OrthoCube,  wxEmptyString, isOrtho, m_hover == HitZone::ToggleOrtho );
        drawBorderlessTool( rects.rayRect,   GlyphKind::RaySparkle, wxEmptyString, isRay,   m_hover == HitZone::ToggleRaytrace );

        if( rects.sepAfterViewX > 0 )
        {
            gc->SetPen( wxPen( pal.hairline, 1.0 ) );
            gc->StrokeLine( rects.sepAfterViewX + 0.5, rects.backRect.y + FromDIP( 5 ),
                            rects.sepAfterViewX + 0.5, rects.backRect.GetBottom() - FromDIP( 5 ) );
        }

        // 4. Measure & Unit controls
        drawBorderlessTool( rects.measureRect, GlyphKind::MeasureRuler, wxString::FromUTF8( "测量" ),
                            m_measureActive, m_hover == HitZone::ToggleMeasure );
        drawBorderlessTool( rects.unitRect, GlyphKind::None,
                            wxString::FromUTF8( m_measureMetric ? "mm" : "mil" ),
                            false, m_hover == HitZone::ToggleUnits );

        // 5. Right-aligned export & right-sidebar inspector controls
        drawBorderlessTool( rects.stepRect, GlyphKind::ExportCube, wxString::FromUTF8( "STEP" ),
                            false, m_hover == HitZone::ExportStep );
        drawBorderlessTool( rects.dxfRect, GlyphKind::None, wxString::FromUTF8( "DXF" ),
                            false, m_hover == HitZone::ExportDxf );
        drawBorderlessTool( rects.pngRect, GlyphKind::CameraShot, wxString::FromUTF8( "截图" ),
                            false, m_hover == HitZone::ExportPng );
        drawBorderlessTool( rects.multiViewRect, GlyphKind::MultiViewGrid, wxString::FromUTF8( "多视图" ),
                            false, m_hover == HitZone::ExportMultiView );

        if( rects.sepBeforeLayersX > 0 )
        {
            gc->SetPen( wxPen( pal.hairline, 1.0 ) );
            gc->StrokeLine( rects.sepBeforeLayersX + 0.5, rects.backRect.y + FromDIP( 5 ),
                            rects.sepBeforeLayersX + 0.5, rects.backRect.GetBottom() - FromDIP( 5 ) );
        }

        drawBorderlessTool( rects.layersRect, GlyphKind::SidebarRight, wxString::FromUTF8( "层面板" ),
                            layersShown, m_hover == HitZone::ToggleLayers );

        // 6. Center dynamic readout pill (Measure or Cross-probe)
        const int centerLeft  = rects.unitRect.GetRight() + FromDIP( 8 );
        const int centerRight = ( !rects.clearRect.IsEmpty()
                                      ? rects.clearRect.GetLeft()
                                      : ( !rects.stepRect.IsEmpty() ? rects.stepRect.GetLeft() : sz.x ) )
                                - FromDIP( 8 );

        if( m_measureActive && !m_measureReadout.IsEmpty() && centerRight > centerLeft + FromDIP( 48 ) )
        {
            const double hx = static_cast<double>( centerLeft );
            const double hy = static_cast<double>( rects.backRect.y );
            const double hw = static_cast<double>( centerRight - centerLeft );
            const double hh = static_cast<double>( rects.backRect.height );
            gc->SetBrush( wxBrush( pal.accentBlueSoftBg ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( hx, hy, hw, hh, rad );
            gc->SetFont( semiFont, pal.accentBlueSoftFg );
            const wxString ellipsized = wxControl::Ellipsize(
                    m_measureReadout, dc, wxELLIPSIZE_END, std::max( 20, static_cast<int>( hw ) - FromDIP( 14 ) ) );
            double tw = 0.0, th = 0.0;
            gc->GetTextExtent( ellipsized, &tw, &th );
            gc->DrawText( ellipsized, hx + FromDIP( 8 ), hy + ( hh - th ) * 0.5 );
        }
        else if( !m_hint.IsEmpty() )
        {
            drawBorderlessTool( rects.clearRect, GlyphKind::None, wxString::FromUTF8( "清除" ),
                                false, m_hover == HitZone::ClearHighlight );
            if( centerRight > centerLeft + FromDIP( 40 ) )
            {
                const double hx = static_cast<double>( centerLeft );
                const double hy = static_cast<double>( rects.backRect.y );
                const double hw = static_cast<double>( centerRight - centerLeft );
                const double hh = static_cast<double>( rects.backRect.height );
                gc->SetBrush( wxBrush( pal.accentAmberSoftBg ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( hx, hy, hw, hh, rad );
                gc->SetFont( medFont, pal.accentAmberSoftFg );
                const wxString ellipsized = wxControl::Ellipsize(
                        wxString::FromUTF8( "联动: " ) + m_hint, dc, wxELLIPSIZE_END,
                        std::max( 20, static_cast<int>( hw ) - FromDIP( 14 ) ) );
                double tw = 0.0, th = 0.0;
                gc->GetTextExtent( ellipsized, &tw, &th );
                gc->DrawText( ellipsized, hx + FromDIP( 8 ), hy + ( hh - th ) * 0.5 );
            }
        }
    }

    EDA_3D_VIEWER_FRAME* m_viewer           = nullptr;
    HitZone              m_hover            = HitZone::None;
    int                  m_activeViewPreset = 3; // Default Isometric/Home
    wxString             m_hint;
    bool                 m_measureActive = false;
    bool                 m_measureMetric = true;
    wxString             m_measureReadout;
};
} // namespace

const wxChar* EDA_3D_VIEWER_FRAME::m_logTrace = wxT( "KI_TRACE_EDA_3D_VIEWER" );


BEGIN_EVENT_TABLE( EDA_3D_VIEWER_FRAME, KIWAY_PLAYER )

    EVT_ACTIVATE( EDA_3D_VIEWER_FRAME::OnActivate )
    EVT_SET_FOCUS( EDA_3D_VIEWER_FRAME::OnSetFocus )

    EVT_TOOL_RANGE( ID_START_COMMAND_3D, ID_MENU_COMMAND_END,
                    EDA_3D_VIEWER_FRAME::Process_Special_Functions )

    EVT_MENU( wxID_CLOSE, EDA_3D_VIEWER_FRAME::Exit3DFrame )
    EVT_MENU( ID_DISABLE_RAY_TRACING, EDA_3D_VIEWER_FRAME::onDisableRayTracing )

    EVT_CLOSE( EDA_3D_VIEWER_FRAME::OnCloseWindow )
END_EVENT_TABLE()


EDA_3D_VIEWER_FRAME::EDA_3D_VIEWER_FRAME( KIWAY* aKiway, PCB_BASE_FRAME* aParent,
                                          const wxString& aTitle, long style ) :
        KIWAY_PLAYER( aKiway, nullptr, FRAME_PCB_DISPLAY3D, aTitle, wxDefaultPosition,
                      wxDefaultSize, style, QUALIFIED_VIEWER3D_FRAMENAME( aParent ), unityScale ),
        m_pcbParent( aParent ),
        m_canvas( nullptr ),
        m_currentCamera( m_trackBallCamera ),
        m_trackBallCamera( 2 * RANGE_SCALE_3D )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::EDA_3D_VIEWER_FRAME %s" ), aTitle );

    m_disable_ray_tracing = false;
    m_aboutTitle = wxString::FromUTF8( "Lixteen EDA 3D 板卡预览" );
    SetMinSize( FromDIP( wxSize( 760, 500 ) ) );

    // Give it an icon
    LixteenApplyAppWindowIcon( this );

    m_flexAnimTimer.SetOwner( this );
    Bind( wxEVT_TIMER, &EDA_3D_VIEWER_FRAME::onFlexAnimTimer, this, m_flexAnimTimer.GetId() );

    // Create the status line
    static const int status_dims[5] = { -1, 170, 130, 130, 130 };

    wxStatusBar *status_bar = CreateStatusBar( arrayDim( status_dims ) );
    SetStatusWidths( arrayDim( status_dims ), status_dims );

    ANTIALIASING_MODE       aaMode = ANTIALIASING_MODE::AA_NONE;
    EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" );
    const LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE gfxProfile = LixteenGetEffectiveGraphicsProfile();
    const auto tierAa3d = static_cast<ANTIALIASING_MODE>(
            std::clamp( gfxProfile.aa3dMode, static_cast<int>( ANTIALIASING_MODE::AA_NONE ),
                        static_cast<int>( ANTIALIASING_MODE::AA_8X ) ) );

    if( cfg )
    {
        if( gfxProfile.requestedMode == LIXTEEN_GRAPHICS_PERF_MODE::HIGH_QUALITY )
        {
            aaMode = static_cast<ANTIALIASING_MODE>( cfg->m_Render.opengl_AA_mode );
        }
        else
        {
            // Cap 3D MSAA according to active performance profile / detected GPU tier
            // so integrated GPUs never allocate 8x MSAA renderbuffers by default.
            aaMode = std::min( static_cast<ANTIALIASING_MODE>( cfg->m_Render.opengl_AA_mode ),
                               tierAa3d );
            if( gfxProfile.disable3dAaOnMove )
            {
                cfg->m_Render.opengl_AA_disableOnMove        = true;
                cfg->m_Render.opengl_thickness_disableOnMove = true;
                cfg->m_Render.opengl_holes_disableOnMove     = true;
            }
        }
    }
    else
    {
        aaMode = tierAa3d;
    }

    m_canvas = new EDA_3D_CANVAS( this, OGL_ATT_LIST::GetAttributesList( aaMode, true ), m_boardAdapter,
                                  m_currentCamera, PROJECT_PCB::Get3DCacheManager( &Prj() ) );

    m_appearancePanel = new APPEARANCE_CONTROLS_3D( this, GetCanvas() );

    LoadSettings( GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ) );
    loadCommonSettings();

    m_appearancePanel->SetUserViewports( Prj().GetProjectFile().m_Viewports3D );

    // Create the manager
    m_toolManager = new TOOL_MANAGER;
    m_toolManager->SetEnvironment( GetBoard(), nullptr, nullptr,
                                   GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ), this );

    m_actions = new EDA_3D_ACTIONS();
    m_toolDispatcher = new TOOL_DISPATCHER( m_toolManager );
    m_canvas->SetEventDispatcher( m_toolDispatcher );

    // Register tools
    m_toolManager->RegisterTool( new COMMON_CONTROL );
    m_toolManager->RegisterTool( new EDA_3D_CONTROLLER );
    m_toolManager->InitTools();

    setupUIConditions();

    if( EDA_3D_CONTROLLER* ctrlTool = GetToolManager()->GetTool<EDA_3D_CONTROLLER>() )
        ctrlTool->SetRotationIncrement( cfg ? cfg->m_Camera.rotation_increment : 10.0 );

    // Run the viewer control tool, it is supposed to be always active
    m_toolManager->InvokeTool( "3DViewer.Control" );

    ReCreateMenuBar();

    m_toolbarSettings = Pgm().GetSettingsManager().GetToolbarSettings<EDA_3D_VIEWER_TOOLBAR_SETTINGS>( "3d_viewer-toolbars" );
    configureToolbars();
    RecreateToolbars();

    m_infoBar = new WX_INFOBAR( this, &m_auimgr );
    m_lixteenTopNavBar = new Lixteen3DTopNavBar( this );
    const int navBarH = FromDIP( LixteenScaleUiDip( 42 ) );

    m_auimgr.SetManagedWindow( this );
    m_auimgr.SetArtProvider( new WX_AUI_DOCK_ART() );

    m_auimgr.AddPane( m_lixteenTopNavBar, EDA_PANE().InfoBar().Name( wxS( "Lixteen3DNavBar" ) )
                      .Top().Layer( 7 ).Gripper( false ).Floatable( false )
                      .MinSize( -1, navBarH ).BestSize( -1, navBarH )
                      .MaxSize( -1, navBarH ) );
    // Hide the redundant legacy colorful bitmap toolbar row in favor of the unified Sequoia bar
    m_auimgr.AddPane( m_tbTopMain, EDA_PANE().HToolbar().Name( wxS( "TopMainToolbar" ) )
                      .Top().Layer( 6 ).Hide() );
    // Keep InfoBar hidden from the very first AUI layout pass so LayersManager never shifts
    // vertically by 28px and leaves double-caption ghosts during large-board loading.
    m_auimgr.AddPane( m_infoBar, EDA_PANE().InfoBar().Name( wxS( "InfoBar" ) )
                      .Top().Layer( 1 ).Hide() );
    m_auimgr.AddPane( m_appearancePanel, EDA_PANE().Name( "LayersManager" )
                      .Right().Layer( 3 )
                      .Caption( wxString::FromUTF8( "3D 外观与层管理" ) ).PaneBorder( false )
                      .MinSize( FromDIP( 232 ), -1 ).BestSize( FromDIP( 256 ), -1 ) );
    m_auimgr.AddPane( m_canvas, EDA_PANE().Canvas().Name( wxS( "DrawFrame" ) )
                      .Center() );

    wxAuiPaneInfo& layersManager = m_auimgr.GetPane( "LayersManager" );

    if( cfg && cfg->m_AuiPanels.right_panel_width > 0 )
        SetAuiPaneSize( m_auimgr, layersManager, cfg->m_AuiPanels.right_panel_width, -1 );

    if( cfg )
        layersManager.Show( cfg->m_AuiPanels.show_layer_manager );

    m_auimgr.Update();

    m_canvas->SetInfoBar( m_infoBar );
    m_canvas->SetStatusBar( status_bar );

    if( status_bar )
    {
        status_bar->SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.5 ) );
        status_bar->SetMinHeight( FromDIP( LixteenScaleUiDip( 26 ) ) );
    }

    LixteenDismissAllFloatingOverlays();
    SetTitle( wxString::FromUTF8( "Lixteen EDA 3D 板卡预览" ) );
    LixteenApplyWindowChromeTheme( this );
    if( m_appearancePanel )
    {
        m_appearancePanel->OnDarkModeToggle();
    }
    LixteenSyncMswControlSubtree( this );
    Bind( wxEVT_DPI_CHANGED, &EDA_3D_VIEWER_FRAME::OnDpiChanged, this );

    try
    {
#if defined(__linux__) || defined(__FreeBSD__)
        m_spaceMouse = std::make_unique<SPNAV_VIEWER_PLUGIN>( m_canvas );
#else
        m_spaceMouse = std::make_unique<NL_3D_VIEWER_PLUGIN>( m_canvas );
#endif
    }
    catch( const std::exception& e )
    {
        wxLogTrace( wxT( "KI_TRACE_NAVLIB" ), wxS( "%s" ), e.what() );
    }
    catch( ... )
    {
        wxLogTrace( wxT( "KI_TRACE_NAVLIB" ),
                    wxT( "Unknown exception during SpaceMouse initialization" ) );
    }

    // Fixes bug in Windows (XP and possibly others) where the canvas requires the focus
    // in order to receive mouse events.  Otherwise, the user has to click somewhere on
    // the canvas before it will respond to mouse wheel events.
    m_canvas->SetFocus();
}


EDA_3D_VIEWER_FRAME::~EDA_3D_VIEWER_FRAME()
{
    StopBendAnimation();

    // Shutdown all running tools
    if( m_toolManager )
        m_toolManager->ShutdownAllTools();

    if( m_appearancePanel && m_pcbParent && !m_pcbParent->IsBeingDeleted() )
        Prj().GetProjectFile().m_Viewports3D = m_appearancePanel->GetUserViewports();

    if( m_canvas )
        m_canvas->SetEventDispatcher( nullptr );

    m_auimgr.UnInit();
}


APP_SETTINGS_BASE* EDA_3D_VIEWER_FRAME::config() const
{
    return GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" );
}


void EDA_3D_VIEWER_FRAME::setupUIConditions()
{
    EDA_BASE_FRAME::setupUIConditions();

    ACTION_MANAGER*   mgr = m_toolManager->GetActionManager();
    EDA_3D_CONDITIONS cond( &m_boardAdapter );

// Helper to define check conditions
#define GridSizeCheck( x ) ACTION_CONDITIONS().Check( cond.GridSize( x ) )

    auto raytracing =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.engine != RENDER_ENGINE::OPENGL;
            };
    auto showTH =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.show_footprints_normal;
            };
    auto showSMD =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.show_footprints_insert;
            };
    auto showVirtual =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.show_footprints_virtual;
            };
    auto show_NotInPosfile =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.show_footprints_not_in_posfile;
            };
    auto show_DNP =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.show_footprints_dnp;
            };
    auto showBBoxes =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.show_model_bbox;
            };
    auto showNavig =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_Render.show_navigator;
            };
    auto ortho =
            [this]( const SELECTION& )
            {
                return m_currentCamera.GetProjection() == PROJECTION_TYPE::ORTHO;
            };

    auto appearances =
            [this]( const SELECTION& aSel )
            {
                return m_boardAdapter.m_Cfg->m_AuiPanels.show_layer_manager;
            };

    mgr->SetConditions( EDA_3D_ACTIONS::toggleRaytacing, ACTION_CONDITIONS().Check( raytracing ) );

    mgr->SetConditions( EDA_3D_ACTIONS::showTHT, ACTION_CONDITIONS().Check( showTH ) );
    mgr->SetConditions( EDA_3D_ACTIONS::showSMD, ACTION_CONDITIONS().Check( showSMD ) );
    mgr->SetConditions( EDA_3D_ACTIONS::showVirtual, ACTION_CONDITIONS().Check( showVirtual ) );
    mgr->SetConditions( EDA_3D_ACTIONS::showNotInPosFile,
                        ACTION_CONDITIONS().Check( show_NotInPosfile ) );
    mgr->SetConditions( EDA_3D_ACTIONS::showDNP, ACTION_CONDITIONS().Check( show_DNP ) );

    mgr->SetConditions( EDA_3D_ACTIONS::showBBoxes, ACTION_CONDITIONS().Check( showBBoxes ) );
    mgr->SetConditions( EDA_3D_ACTIONS::showNavigator, ACTION_CONDITIONS().Check( showNavig ) );

    mgr->SetConditions( EDA_3D_ACTIONS::noGrid, GridSizeCheck( GRID3D_TYPE::NONE ) );
    mgr->SetConditions( EDA_3D_ACTIONS::show10mmGrid, GridSizeCheck( GRID3D_TYPE::GRID_10MM ) );
    mgr->SetConditions( EDA_3D_ACTIONS::show5mmGrid, GridSizeCheck( GRID3D_TYPE::GRID_5MM ) );
    mgr->SetConditions( EDA_3D_ACTIONS::show2_5mmGrid, GridSizeCheck( GRID3D_TYPE::GRID_2P5MM ) );
    mgr->SetConditions( EDA_3D_ACTIONS::show1mmGrid, GridSizeCheck( GRID3D_TYPE::GRID_1MM ) );
    mgr->SetConditions( EDA_3D_ACTIONS::toggleOrtho, ACTION_CONDITIONS().Check( ortho ) );

    mgr->SetConditions( EDA_3D_ACTIONS::showLayersManager,
                        ACTION_CONDITIONS().Check( appearances ) );

#undef GridSizeCheck
}


bool EDA_3D_VIEWER_FRAME::TryBefore( wxEvent& aEvent )
{
    static bool s_presetSwitcherShown = false;
    static bool s_viewportSwitcherShown = false;

    // wxWidgets generates no key events for the tab key when the ctrl key is held down.  One
    // way around this is to look at all events and inspect the keyboard state of the tab key.
    // However, this runs into issues on some linux VMs where querying the keyboard state is
    // very slow.  Fortunately we only use ctrl-tab on Mac, so we implement this lovely hack:
#ifdef __WXMAC__
    if( wxGetKeyState( WXK_TAB ) )
#else
    if( ( aEvent.GetEventType() == wxEVT_CHAR || aEvent.GetEventType() == wxEVT_CHAR_HOOK )
            && static_cast<wxKeyEvent&>( aEvent ).GetKeyCode() == WXK_TAB )
#endif
    {
        if( !s_presetSwitcherShown && wxGetKeyState( PRESET_SWITCH_KEY ) )
        {
            if( m_appearancePanel && this->IsActive() )
            {
                wxArrayString mru = m_appearancePanel->GetLayerPresetsMRU();

                if( mru.size() > 0 )
                {
                    for( wxString& str : mru )
                    {
                        if( str == FOLLOW_PCB )
                            str = _( "Follow PCB Editor" );
                        else if( str == FOLLOW_PLOT_SETTINGS )
                            str = _( "Follow PCB Plot Settings" );
                    }

                    EDA_VIEW_SWITCHER switcher( this, mru, PRESET_SWITCH_KEY );

                    s_presetSwitcherShown = true;
                    switcher.ShowModal();
                    s_presetSwitcherShown = false;

                    int idx = switcher.GetSelection();

                    if( idx >= 0 && idx < (int) mru.size() )
                    {
                        wxString internalName = m_appearancePanel->GetLayerPresetsMRU()[idx];
                        m_appearancePanel->ApplyLayerPreset( internalName );
                    }

                    return true;
                }
            }
        }
        else if( !s_viewportSwitcherShown && wxGetKeyState( VIEWPORT_SWITCH_KEY ) )
        {
            if( this->IsActive() )
            {
                const wxArrayString& viewportMRU = m_appearancePanel->GetViewportsMRU();

                if( viewportMRU.size() > 0 )
                {
                    EDA_VIEW_SWITCHER switcher( this, viewportMRU, VIEWPORT_SWITCH_KEY );

                    s_viewportSwitcherShown = true;
                    switcher.ShowModal();
                    s_viewportSwitcherShown = false;

                    int idx = switcher.GetSelection();

                    if( idx >= 0 && idx < (int) viewportMRU.size() )
                        m_appearancePanel->ApplyViewport( viewportMRU[idx] );

                    return true;
                }
            }
        }
    }

    if( aEvent.GetEventType() == wxEVT_CHAR_HOOK )
    {
        const wxKeyEvent& keyEvt = static_cast<wxKeyEvent&>( aEvent );
        wxWindow*         focus  = wxWindow::FindFocus();
        const bool        inText = dynamic_cast<wxTextEntry*>( focus ) != nullptr;

        if( !inText )
        {
            const int  kc   = keyEvt.GetKeyCode();
            const bool alt  = keyEvt.AltDown() && !keyEvt.ControlDown();
            const bool bare = !keyEvt.AltDown() && !keyEvt.ControlDown() && !keyEvt.ShiftDown();

            if( ( bare && kc == WXK_ESCAPE ) || ( alt && ( kc == '2' || kc == WXK_NUMPAD2 ) ) )
            {
                if( bare && kc == WXK_ESCAPE && m_boardAdapter.IsMeasureModeActive() )
                {
                    if( m_boardAdapter.HasMeasureStart() )
                        ClearMeasure3D();
                    else
                        ToggleMeasureMode();
                    return true;
                }

                ReturnTo2DPcb();
                return true;
            }
            if( bare && ( kc == 'M' || kc == 'm' ) )
            {
                ToggleMeasureMode();
                return true;
            }
            if( bare && ( kc == 'U' || kc == 'u' ) )
            {
                ToggleMeasureUnits();
                return true;
            }

            if( bare && ( kc == 'F' || kc == 'f' ) && m_canvas )
            {
                m_canvas->SetView3D( VIEW3D_TYPE::VIEW3D_FLIP );
                return true;
            }
        }
    }

    return wxFrame::TryBefore( aEvent );
}


void EDA_3D_VIEWER_FRAME::ToggleMeasureMode()
{
    if( m_canvas )
        m_canvas->ToggleMeasure3DMode();
    else
        m_boardAdapter.SetMeasureModeActive( !m_boardAdapter.IsMeasureModeActive() );
    Update3DNavBar();
}


void EDA_3D_VIEWER_FRAME::ToggleMeasureUnits()
{
    if( m_canvas )
        m_canvas->ToggleMeasure3DUnits();
    else
        m_boardAdapter.ToggleMeasureMetric();
    Update3DNavBar();
}


void EDA_3D_VIEWER_FRAME::ClearMeasure3D()
{
    if( m_canvas )
        m_canvas->ClearMeasure3D();
    else
        m_boardAdapter.ClearMeasurePoints();
    Update3DNavBar();
}


void EDA_3D_VIEWER_FRAME::Update3DNavBar()
{
    if( auto* nav = dynamic_cast<Lixteen3DTopNavBar*>( m_lixteenTopNavBar ) )
    {
        nav->SetMeasureState( m_boardAdapter.IsMeasureModeActive(),
                              m_boardAdapter.IsMeasureMetric(),
                              wxString::FromUTF8( m_boardAdapter.FormatMeasureReadoutUtf8() ) );
    }
}


void EDA_3D_VIEWER_FRAME::SuspendForBackground()
{
    if( m_suspended )
        return;

    // Keep OpenGL context, compiled board geometry, and uploaded 3D STEP/WRL GPU meshes
    // hot in VRAM so switching back to 3D is instant (< 15 ms, zero reload on unchanged boards).
    // Only stop idle timers and hide the overlapping window so background CPU usage stays 0%.
    m_suspended          = true;
    m_suspendedByIconize = false;
    if( m_spaceMouse )
        m_spaceMouse->SetFocus( false );

    if( m_canvas )
        m_canvas->PauseIdleTimers();

    Show( false );
}


void EDA_3D_VIEWER_FRAME::ResumeFromSuspend()
{
    if( !m_suspended )
        return;

    m_suspended          = false;
    m_suspendedByIconize = false;

    if( m_canvas )
    {
        if( m_canvas->IsRenderSuspended() )
        {
            m_dirtyWhileSuspended = false;
            m_canvas->ResumeRenderResources( GetBoard(), PROJECT_PCB::Get3DCacheManager( &Prj() ) );
        }
        else if( NeedsBoardReload() )
        {
            m_dirtyWhileSuspended = false;
            m_canvas->ReloadRequest( GetBoard(), PROJECT_PCB::Get3DCacheManager( &Prj() ) );
            m_canvas->Request_refresh();
        }
        else
        {
            m_canvas->Request_refresh( true );
        }
    }

    if( m_appearancePanel )
        m_appearancePanel->UpdateLayerCtls();
}


bool EDA_3D_VIEWER_FRAME::NeedsBoardReload() const
{
    const BOARD* brd = ( m_pcbParent && !m_pcbParent->IsBeingDeleted() ) ? m_pcbParent->GetBoard() : nullptr;
    if( !brd || !m_sceneLoadedOnce )
        return true;

    if( m_dirtyWhileSuspended )
        return true;

    if( brd != m_lastSyncedBoard || brd->GetTimeStamp() != m_lastSyncedBoardTimeStamp )
        return true;

    if( m_canvas && ( m_canvas->IsRenderSuspended() || m_canvas->IsReloadRequestPending() ) )
        return true;

    return false;
}


void EDA_3D_VIEWER_FRAME::MarkBoardSynced( const BOARD* aBoard )
{
    if( !aBoard )
        return;

    m_lastSyncedBoard          = aBoard;
    m_lastSyncedBoardTimeStamp = aBoard->GetTimeStamp();
    m_sceneLoadedOnce          = true;
    m_dirtyWhileSuspended      = false;
}


void EDA_3D_VIEWER_FRAME::ReturnTo2DPcb()
{
    if( !m_pcbParent || m_pcbParent->IsBeingDeleted() )
    {
        Close( true );
        return;
    }

    wxWindow*         topWin  = wxGetTopLevelParent( m_pcbParent );
    wxTopLevelWindow* mainTlw = dynamic_cast<wxTopLevelWindow*>( topWin );

    // Single-monitor / overlapping window: suspend 3D rendering & free VRAM/RAM immediately
    // while keeping parsed STEP models cached in S3D_CACHE for fast Alt+3 reopen.
    const bool overlapsMain = ( !mainTlw || GetScreenRect().Intersects( mainTlw->GetScreenRect() ) );
    if( overlapsMain )
        SuspendForBackground();

    if( KIWAY_EMBEDDED_HOST* host = Kiway().GetEmbeddedHost() )
        host->ActivatePlayer( m_pcbParent, FRAME_PCB_EDITOR );

    if( mainTlw )
    {
        if( mainTlw->IsIconized() )
            mainTlw->Iconize( false );
        mainTlw->Raise();
#ifdef __WXMSW__
        if( HWND mainHwnd = reinterpret_cast<HWND>( mainTlw->GetHWND() ) )
            ::SetForegroundWindow( mainHwnd );
#endif
    }

    if( wxWindow* pcbCanvas = m_pcbParent->GetToolCanvas() )
        pcbCanvas->SetFocus();
    else
        m_pcbParent->SetFocus();
}


void EDA_3D_VIEWER_FRAME::JumpToSchematic()
{
    std::string refTarget;
    if( !m_boardAdapter.GetCrossProbedRefs().empty() )
        refTarget = *m_boardAdapter.GetCrossProbedRefs().begin();

    int netTarget = 0;
    if( !m_boardAdapter.GetCrossProbedNetCodes().empty() )
        netTarget = *m_boardAdapter.GetCrossProbedNetCodes().begin();

    BOARD* board = GetBoard();
    if( refTarget.empty() && board )
    {
        for( const FOOTPRINT* fp : board->Footprints() )
        {
            if( fp && fp->IsSelected() && !fp->GetReference().IsEmpty() )
            {
                refTarget = TO_UTF8( fp->GetReference() );
                break;
            }
        }
    }
    if( netTarget <= 0 && board && board->IsHighLightNetON() && !board->GetHighLightNetCodes().empty() )
        netTarget = *board->GetHighLightNetCodes().begin();

    std::string netName;
    if( netTarget > 0 && board )
    {
        if( NETINFO_ITEM* ni = board->FindNet( netTarget ); ni && !ni->GetNetname().IsEmpty() )
            netName = TO_UTF8( ni->GetNetname() );
    }

    wxWindow*         anchor  = m_pcbParent ? static_cast<wxWindow*>( m_pcbParent ) : nullptr;
    wxTopLevelWindow* mainTlw = anchor ? dynamic_cast<wxTopLevelWindow*>( wxGetTopLevelParent( anchor ) ) : nullptr;

    // Suspend 3D & free heavy GPU/RAM buffers on overlapping single-monitor switch
    const bool overlapsMain = ( !mainTlw || mainTlw == this
                                || GetScreenRect().Intersects( mainTlw->GetScreenRect() ) );
    if( overlapsMain )
        SuspendForBackground();

    if( KIWAY_EMBEDDED_HOST* host = Kiway().GetEmbeddedHost() )
    {
        // Route directly through the embedded workbench host so Schematic is cold-opened if needed,
        // activated directly (never bouncing to PCB!), focused, and cross-probed cleanly.
        auto escapeJson = []( const std::string& aStr ) -> std::string
        {
            std::string out;
            out.reserve( aStr.size() + 8 );
            for( char c : aStr )
            {
                if( c == '\\' || c == '"' )
                    out.push_back( '\\' );
                out.push_back( c );
            }
            return out;
        };

        const std::string ctxJson = std::string( "{\"action\":\"jump_to_schematic_from_3d\",\"ref\":\"" )
                                    + escapeJson( refTarget ) + "\",\"net_name\":\""
                                    + escapeJson( netName ) + "\"}";
        host->NotifyEditorLinkContext( FRAME_PCB_DISPLAY3D, ctxJson );
        return;
    }

    // Standalone fallback (outside Lixteen embedded workbench)
    KIWAY_PLAYER* schPl = Kiway().Player( FRAME_SCH, true );
    if( !refTarget.empty() )
    {
        lixteen::contracts::CrossProbeSelectMessage selMsg;
        selMsg.force_focus = true;
        selMsg.tokens.push_back( lixteen::contracts::CrossProbeSelectToken{
                lixteen::contracts::CrossProbeTargetKind::Footprint, refTarget, {} } );
        std::string cmd = lixteen::contracts::EncodeSelectMail( selMsg );
        Kiway().ExpressMail( FRAME_SCH, MAIL_SELECTION_FORCE, cmd, this );
    }
    else if( !netName.empty() )
    {
        std::string cmd = lixteen::contracts::EncodeNetMail( netName );
        Kiway().ExpressMail( FRAME_SCH, MAIL_CROSS_PROBE, cmd, this );
    }

    if( schPl )
    {
        schPl->Raise();
        if( wxWindow* schCanvas = schPl->GetToolCanvas() )
            schCanvas->SetFocus();
        else
            schPl->SetFocus();
    }
}


void EDA_3D_VIEWER_FRAME::SyncCrossProbeHighlight( const std::vector<wxString>& aFootprintRefs,
                                                   const std::vector<int>&      aNetCodes,
                                                   bool                         aAutoFlipSide,
                                                   const wxString&              aStatusHint,
                                                   bool                         aAllowCameraFlip )
{
    std::vector<std::string> refsUtf8;
    refsUtf8.reserve( aFootprintRefs.size() );

    for( const wxString& r : aFootprintRefs )
    {
        const wxScopedCharBuffer buf = r.ToUTF8();
        if( buf && *buf.data() )
            refsUtf8.emplace_back( buf.data(), buf.length() );
    }

    m_boardAdapter.SetCrossProbeTargets( refsUtf8, aNetCodes );

    if( !aStatusHint.IsEmpty() )
        m_lixteenCrossProbeHint = aStatusHint;
    else if( !aFootprintRefs.empty() )
        m_lixteenCrossProbeHint = aFootprintRefs.front()
                                  + ( aAutoFlipSide ? wxString::FromUTF8( " (底层 B.Cu)" )
                                                    : wxString::FromUTF8( " (顶层 F.Cu)" ) );
    else if( !aNetCodes.empty() && GetBoard() )
    {
        if( NETINFO_ITEM* ni = GetBoard()->FindNet( aNetCodes.front() ) )
            m_lixteenCrossProbeHint = ni->GetNetname()
                                      + ( aAutoFlipSide ? wxString::FromUTF8( " (底层 B.Cu)" )
                                                        : wxString::FromUTF8( " (顶层 F.Cu)" ) );
        else
            m_lixteenCrossProbeHint = wxString::FromUTF8( "网络高亮" );
    }
    else
    {
        m_lixteenCrossProbeHint.Clear();
    }

    if( auto* nav = dynamic_cast<Lixteen3DTopNavBar*>( m_lixteenTopNavBar ) )
        nav->SetCrossProbeHint( m_lixteenCrossProbeHint );

    if( m_canvas && !m_suspended )
    {
        if( aAllowCameraFlip && ( !aFootprintRefs.empty() || !aNetCodes.empty() ) )
            m_canvas->EnsureBoardSideVisible( aAutoFlipSide );
        else
            m_canvas->Request_refresh( true );
    }
}


void EDA_3D_VIEWER_FRAME::ClearCrossProbeHighlight()
{
    m_boardAdapter.ClearCrossProbeTargets();
    m_lixteenCrossProbeHint.Clear();

    if( auto* nav = dynamic_cast<Lixteen3DTopNavBar*>( m_lixteenTopNavBar ) )
        nav->SetCrossProbeHint( wxEmptyString );

    if( m_canvas && !m_suspended )
        m_canvas->Request_refresh( true );
}


void EDA_3D_VIEWER_FRAME::handleIconizeEvent( wxIconizeEvent& aEvent )
{
    KIWAY_PLAYER::handleIconizeEvent( aEvent );

    if( aEvent.IsIconized() )
    {
        if( m_spaceMouse )
            m_spaceMouse->SetFocus( false );

        // Never destroy OpenGL / 3D models on minimize: only pause idle timers so restoring
        // the 3D viewer is instant without re-loading complex boards.
        if( m_canvas )
            m_canvas->PauseIdleTimers();
    }
    else if( m_canvas )
    {
        if( m_suspended )
            ResumeFromSuspend();
        else if( NeedsBoardReload() )
        {
            ReloadRequest();
            m_canvas->Request_refresh();
        }
        else
        {
            m_canvas->Request_refresh( true );
        }
    }
}


void EDA_3D_VIEWER_FRAME::ReloadRequest()
{
    if( m_suspended || !IsShownOnScreen() || IsIconized() )
    {
        m_dirtyWhileSuspended = true;
        return;
    }

    m_dirtyWhileSuspended = false;

    // This will schedule a request to load later
    // ReloadRequest also updates the board pointer so always call it first
    if( m_canvas )
        m_canvas->ReloadRequest( GetBoard(), PROJECT_PCB::Get3DCacheManager( &Prj() ) );

    if( m_appearancePanel )
        m_appearancePanel->UpdateLayerCtls();

    CallAfter( [this]() { MaybeTriggerAutoPlayBendOnOpen(); } );
}


void EDA_3D_VIEWER_FRAME::ShowIsometricView()
{
    if( m_canvas )
        m_canvas->ShowIsometricView();
}


void EDA_3D_VIEWER_FRAME::NewDisplay( bool aForceImmediateRedraw )
{
    if( m_canvas )
        m_canvas->ReloadRequest( GetBoard(), PROJECT_PCB::Get3DCacheManager( &Prj() ) );

    // After the ReloadRequest call, the refresh often takes a bit of time,
    // and it is made here only on request.
    if( m_canvas && aForceImmediateRedraw )
        m_canvas->Refresh();

    CallAfter( [this]() { MaybeTriggerAutoPlayBendOnOpen(); } );
}


void EDA_3D_VIEWER_FRAME::Redraw()
{
    if( m_suspended || !m_canvas )
        return;

    // Only update in OpenGL for an interactive interaction
    if( m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
        m_canvas->Request_refresh( true );
}


void EDA_3D_VIEWER_FRAME::refreshRender()
{
    if( m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
        m_canvas->Request_refresh();
    else
        NewDisplay( true );
}


void EDA_3D_VIEWER_FRAME::Exit3DFrame( wxCommandEvent &event )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::Exit3DFrame" ) );

    Close( true );
}


void EDA_3D_VIEWER_FRAME::OnCloseWindow( wxCloseEvent &event )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::OnCloseWindow" ) );

    StopBendAnimation();

    // Do not show the layer manager during closing to avoid flicker on some platforms (Windows)
    // that generate useless redraw of items in the Layer Manager
    if( m_auimgr.GetPane( wxS( "LayersManager" ) ).IsShown() )
        m_auimgr.GetPane( wxS( "LayersManager" ) ).Show( false );

    if( m_canvas )
        m_canvas->Close();

    Destroy();
    event.Skip( true );
}


void EDA_3D_VIEWER_FRAME::Process_Special_Functions( wxCommandEvent &event )
{
    if( m_canvas == nullptr )
        return;

    switch( event.GetId() )
    {
    case ID_MENU3D_RESET_DEFAULTS:
    {
        m_boardAdapter.SetLayerColors( m_boardAdapter.GetDefaultColors() );

        if( EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ) )
            cfg->ResetToDefaults();

        LoadSettings( GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ) );

        // Tell canvas that we (may have) changed the render engine
        RenderEngineChanged();
        NewDisplay( true );
        return;
    }

    default:
        wxFAIL_MSG( wxT( "Invalid event in EDA_3D_VIEWER_FRAME::Process_Special_Functions()" ) );
        return;
    }
}


void EDA_3D_VIEWER_FRAME::onDisableRayTracing( wxCommandEvent& aEvent )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::%s disabling ray tracing." ), __WXFUNCTION__ );

    m_disable_ray_tracing = true;
    m_boardAdapter.m_Cfg->m_Render.engine = RENDER_ENGINE::OPENGL;
}


void EDA_3D_VIEWER_FRAME::OnActivate( wxActivateEvent &aEvent )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::OnActivate" ) );

    if( aEvent.GetActive() && m_suspended )
        ResumeFromSuspend();

    if( aEvent.GetActive() && m_canvas )
    {
        // Only reload if the board actually changed since the last 3D sync
        if( NeedsBoardReload() )
        {
            if( !m_canvas->IsReloadRequestPending() )
                ReloadRequest();
            m_canvas->Request_refresh();
        }

        // Activates again the focus of the canvas so it will catch mouse and key events
        m_canvas->SetFocus();
    }

    if( m_spaceMouse )
        m_spaceMouse->SetFocus( aEvent.GetActive() );

    aEvent.Skip(); // required under wxMAC
}


void EDA_3D_VIEWER_FRAME::OnSetFocus( wxFocusEvent& aEvent )
{
    // Activates again the focus of the canvas so it will catch mouse and key events
    if( m_canvas )
        m_canvas->SetFocus();

    aEvent.Skip();
}


void EDA_3D_VIEWER_FRAME::LoadSettings( APP_SETTINGS_BASE *aCfg )
{
    EDA_BASE_FRAME::LoadSettings( aCfg );

    // Dynamic_cast here will fail on Mac when called from CvPCB.
    EDA_3D_VIEWER_SETTINGS* cfg = static_cast<EDA_3D_VIEWER_SETTINGS*>( aCfg );

    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::LoadSettings" ) );

    if( cfg )
    {
        applySettings( cfg );

        m_boardAdapter.SetBoard( GetBoard() );

        // When opening the 3D viewer, we use the OpenGL mode, never the ray tracing engine
        // because the ray tracing is very time consuming, and can be seen as not working
        // (freeze window) with large boards.
        m_boardAdapter.m_Cfg->m_Render.engine = RENDER_ENGINE::OPENGL;

        if( cfg->m_CurrentPreset == LEGACY_PRESET_FLAG )
        {
            wxString legacyColorsPresetName = _( "legacy colors" );

            cfg->m_UseStackupColors = false;

            if( !cfg->FindPreset( legacyColorsPresetName ) )
            {
                cfg->m_LayerPresets.emplace_back( legacyColorsPresetName,
                                                  GetAdapter().GetDefaultVisibleLayers(),
                                                  GetAdapter().GetDefaultColors() );
            }

            cfg->m_CurrentPreset = FOLLOW_PLOT_SETTINGS;
        }

        m_boardAdapter.InitSettings( nullptr, nullptr );

        if( m_appearancePanel )
            m_appearancePanel->CommonSettingsChanged();
    }

    const wxSize curSz = GetSize();
    if( curSz.x < FromDIP( 900 ) || curSz.y < FromDIP( 580 ) )
    {
        SetSize( FromDIP( wxSize( 1200, 780 ) ) );
        CentreOnScreen();
    }
}


void EDA_3D_VIEWER_FRAME::SaveSettings( APP_SETTINGS_BASE *aCfg )
{
    EDA_BASE_FRAME::SaveSettings( GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ) );

    if( EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ) )
    {
        cfg->m_AuiPanels.right_panel_width    = m_appearancePanel->GetSize().x;

        cfg->m_Camera.animation_enabled       = m_canvas->GetAnimationEnabled();
        cfg->m_Camera.moving_speed_multiplier = m_canvas->GetMovingSpeedMultiplier();
        cfg->m_Camera.projection_mode = m_canvas->GetProjectionMode();
    }
}


void EDA_3D_VIEWER_FRAME::CommonSettingsChanged( int aFlags )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::CommonSettingsChanged" ) );

    // Regen menu bars, etc
    EDA_BASE_FRAME::CommonSettingsChanged( aFlags );

    loadCommonSettings();

    EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" );
    applySettings( cfg );

    if( EDA_3D_CONTROLLER* ctrlTool = GetToolManager()->GetTool<EDA_3D_CONTROLLER>() )
        ctrlTool->SetRotationIncrement( cfg ? cfg->m_Camera.rotation_increment : 10.0 );

    if( m_appearancePanel )
        m_appearancePanel->CommonSettingsChanged();

    LixteenApplyWindowChromeTheme( this );
    LixteenSyncMswControlSubtree( this );
    NewDisplay( true );
}


void EDA_3D_VIEWER_FRAME::ShowChangedLanguage()
{
    EDA_BASE_FRAME::ShowChangedLanguage();

    SetTitle( wxString::FromUTF8( "Lixteen EDA 3D 板卡预览" ) );
    RecreateToolbars();

    if( m_appearancePanel )
    {
        wxAuiPaneInfo& lm_pane_info = m_auimgr.GetPane( m_appearancePanel );
        lm_pane_info.Caption( wxString::FromUTF8( "3D 外观与层管理" ) );
    }

    SetStatusText( wxEmptyString, ACTIVITY );
    SetStatusText( wxEmptyString, HOVERED_ITEM );
}


void EDA_3D_VIEWER_FRAME::ToggleAppearanceManager()
{
    wxAuiPaneInfo& layersManager = m_auimgr.GetPane( "LayersManager" );

    if( EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ) )
    {
        // show auxiliary Vertical layers and visibility manager toolbar
        cfg->m_AuiPanels.show_layer_manager = !cfg->m_AuiPanels.show_layer_manager;

        layersManager.Show( cfg->m_AuiPanels.show_layer_manager );

        if( cfg->m_AuiPanels.show_layer_manager )
        {
            SetAuiPaneSize( m_auimgr, layersManager, cfg->m_AuiPanels.right_panel_width, -1 );
        }
        else
        {
            cfg->m_AuiPanels.right_panel_width = m_appearancePanel->GetSize().x;
            m_auimgr.Update();
        }
    }

    if( m_lixteenTopNavBar )
        m_lixteenTopNavBar->Refresh( false );
}


void EDA_3D_VIEWER_FRAME::OnDarkModeToggle()
{
    if( m_appearancePanel )
        m_appearancePanel->OnDarkModeToggle();

    LixteenApplyWindowChromeTheme( this );
    if( wxStatusBar* sb = GetStatusBar() )
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        sb->SetBackgroundColour( pal.chromeBg );
        sb->SetForegroundColour( pal.textPrimary );
        sb->Refresh();
    }
    m_auimgr.Update();
    LixteenSyncMswControlSubtree( this );
    if( m_lixteenTopNavBar )
        m_lixteenTopNavBar->Refresh( false );
#ifdef __WXMSW__
    if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
        ::DrawMenuBar( hwnd );
#endif
    Refresh();
}


void EDA_3D_VIEWER_FRAME::ArmCleanLoadingFirstPaint()
{
    if( m_canvas )
        m_canvas->DeferNextReloadForCleanFirstPaint();
}


void EDA_3D_VIEWER_FRAME::FlushInitialChromePaint()
{
    m_auimgr.Update();
    Layout();
    Refresh( true );
    Update();
    if( m_lixteenTopNavBar && m_lixteenTopNavBar->IsShown() )
    {
        m_lixteenTopNavBar->Refresh( true );
        m_lixteenTopNavBar->Update();
    }
    if( m_appearancePanel && m_appearancePanel->IsShown() )
    {
        m_appearancePanel->Layout();
        m_appearancePanel->Refresh( true );
        m_appearancePanel->Update();
    }
    if( wxStatusBar* sb = GetStatusBar() )
    {
        sb->SetMinHeight( FromDIP( LixteenScaleUiDip( 26 ) ) );
        sb->Refresh( true );
        sb->Update();
    }
    if( m_canvas && m_canvas->IsShown() )
    {
        m_canvas->Refresh( false );
        m_canvas->Update();
    }
}


void EDA_3D_VIEWER_FRAME::OnDpiChanged( wxDPIChangedEvent& aEvent )
{
    RecreateToolbars();

    if( wxStatusBar* sb = GetStatusBar() )
    {
        sb->SetFont( LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.5 ) );
        sb->SetMinHeight( FromDIP( LixteenScaleUiDip( 26 ) ) );
    }

    const int navBarH = FromDIP( LixteenScaleUiDip( 42 ) );
    wxAuiPaneInfo& navPane = m_auimgr.GetPane( wxS( "Lixteen3DNavBar" ) );
    if( navPane.IsOk() )
    {
        navPane.MinSize( -1, navBarH ).BestSize( -1, navBarH ).MaxSize( -1, navBarH );
    }

    wxAuiPaneInfo& layersManager = m_auimgr.GetPane( "LayersManager" );
    if( layersManager.IsOk() )
    {
        layersManager.MinSize( FromDIP( 218 ), -1 ).BestSize( FromDIP( 232 ), -1 );
    }

    m_auimgr.Update();
    Layout();
    LixteenSyncMswControlSubtree( this );
    Refresh( true );
    aEvent.Skip();
}


void EDA_3D_VIEWER_FRAME::ExportBoardMechanicalCad( const std::string& aKind,
                                                    const std::string& aDefaultFormat )
{
    if( !Parent() || !Parent()->IsType( FRAME_PCB_EDITOR ) || !GetBoard() )
    {
        wxMessageBox( wxString::FromUTF8( "请在打开 PCB 板卡编辑器的情况下导出整板 3D STEP 或 DXF 文件。" ),
                      wxString::FromUTF8( "3D 导出提示" ),
                      wxOK | wxICON_INFORMATION, this );
        return;
    }

    wxFileName brdFn( GetBoard()->GetFileName() );
    const wxString defDir = brdFn.IsOk() ? brdFn.GetPath() : wxString();
    const wxString stem   = ( brdFn.IsOk() && !brdFn.GetName().IsEmpty() )
                                    ? brdFn.GetName()
                                    : wxString::FromUTF8( "board" );

    wxString title;
    wxString defName;
    wxString wildcard;
    if( aKind == "board_dxf" )
    {
        title    = wxString::FromUTF8( "从 3D 视图导出整板 2D 结构 DXF (毫米制)" );
        defName  = stem + wxString::FromUTF8( "_整板结构.dxf" );
        wildcard = wxString::FromUTF8( "整板结构含装配外框 (*.dxf)|*.dxf|仅 Edge.Cuts 板框与定位孔 (*.dxf)|*.dxf" );
    }
    else
    {
        std::string fmt = aDefaultFormat;
        for( char& ch : fmt )
            ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );

        title   = wxString::FromUTF8( "从 3D 视图导出整板实体 / 网格模型" );
        defName = stem + wxString::FromUTF8( ( fmt == "glb" ) ? "_整板3D模型.glb"
                                            : ( fmt == "stl" ) ? "_整板3D模型.stl"
                                                               : "_整板3D模型.step" );
        wildcard = wxString::FromUTF8( "STEP 工业三维实体 (*.step;*.stp)|*.step;*.stp|"
                                      "GLB 轻量 3D 模型 (*.glb)|*.glb|"
                                      "STL 3D 打印网格 (*.stl)|*.stl" );
    }

    wxFileDialog dlg( this, title, defDir, defName, wildcard, wxFD_SAVE | wxFD_OVERWRITE_PROMPT );
    if( aKind != "board_dxf" )
    {
        if( aDefaultFormat == "glb" )
            dlg.SetFilterIndex( 1 );
        else if( aDefaultFormat == "stl" )
            dlg.SetFilterIndex( 2 );
    }

    if( dlg.ShowModal() == wxID_CANCEL )
        return;

    wxFileName outFn( dlg.GetPath() );
    nlohmann::json req = {
        { "kind", aKind },
    };

    if( aKind == "board_dxf" )
    {
        if( outFn.GetExt().IsEmpty() )
            outFn.SetExt( wxS( "dxf" ) );
        req["include_fab_outlines"] = ( dlg.GetFilterIndex() == 0 );
    }
    else
    {
        wxString ext = outFn.GetExt().Lower();
        std::string resolvedFmt = "step";
        if( ext == wxS( "glb" ) || ( ext.IsEmpty() && dlg.GetFilterIndex() == 1 ) )
        {
            resolvedFmt = "glb";
            if( ext.IsEmpty() ) outFn.SetExt( wxS( "glb" ) );
        }
        else if( ext == wxS( "stl" ) || ( ext.IsEmpty() && dlg.GetFilterIndex() == 2 ) )
        {
            resolvedFmt = "stl";
            if( ext.IsEmpty() ) outFn.SetExt( wxS( "stl" ) );
        }
        else if( ext.IsEmpty() )
        {
            outFn.SetExt( wxS( "step" ) );
        }
        req["format"]            = resolvedFmt;
        req["export_components"] = true;
        req["include_dnp"]       = false;
        req["export_copper"]     = false;
    }

    const wxScopedCharBuffer pathUtf8 = outFn.GetFullPath().ToUTF8();
    req["output_file"] = pathUtf8 ? std::string( pathUtf8.data(), pathUtf8.length() ) : std::string();

    wxBusyCursor wait;
    std::string  payload = "LIXTEEN_EXPORT_PCB_DOC:"
                           + req.dump( -1, ' ', false, nlohmann::json::error_handler_t::replace );
    Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, this );

    const nlohmann::json reply = nlohmann::json::parse( payload, nullptr, false );
    if( reply.is_object() && reply.value( "ok", false ) )
    {
        wxMessageBox( wxString::FromUTF8( "导出成功：\n" ) + outFn.GetFullPath(),
                      wxString::FromUTF8( "3D 导出完成" ),
                      wxOK | wxICON_INFORMATION, this );
    }
    else
    {
        const std::string err = reply.is_object()
                                        ? reply.value( "error", std::string( "导出失败，请检查 PCB 板框或写入权限。" ) )
                                        : std::string( "PCB 引擎未响应 3D/DXF 导出请求。" );
        wxMessageBox( wxString::FromUTF8( err ),
                      wxString::FromUTF8( "3D 导出失败" ),
                      wxOK | wxICON_ERROR, this );
    }
}


void EDA_3D_VIEWER_FRAME::TakeScreenshot( EDA_3D_VIEWER_EXPORT_FORMAT aFormat )
{
    wxString fullFileName;

    if( aFormat != EDA_3D_VIEWER_EXPORT_FORMAT::CLIPBOARD )
    {
        if( !getExportFileName( aFormat, fullFileName ) )
            return;
    }

    wxImage screenshotImage = captureCurrentViewScreenshot();

    if( screenshotImage.IsOk() )
    {
        saveOrCopyImage( screenshotImage, aFormat, fullFileName );
    }
}


wxImage EDA_3D_VIEWER_FRAME::captureCurrentViewScreenshot()
{
    if( !m_canvas )
        return wxImage();

    // Also ensure any highlighted item is not highlighted when creating screenshot.
    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS* cfg = m_boardAdapter.m_Cfg ? &m_boardAdapter.m_Cfg->m_Render : nullptr;
    const bool original_highlight = cfg ? cfg->highlight_on_rollover : false;

    auto restoreHighlight = std::unique_ptr<void, std::function<void(void*)>>(
        reinterpret_cast<void*>(1),
        [&](void*) {
            if( cfg )
                cfg->highlight_on_rollover = original_highlight;
        }
    );

    if( cfg )
        cfg->highlight_on_rollover = false;

    wxImage screenshotImage;
    wxWindowUpdateLocker noUpdates( this );
    m_canvas->GetScreenshot( screenshotImage );

    if( screenshotImage.IsOk() && screenshotImage.HasAlpha() )
    {
        screenshotImage.ClearAlpha();
    }

    return screenshotImage;
}


void EDA_3D_VIEWER_FRAME::ExportImage( EDA_3D_VIEWER_EXPORT_FORMAT aFormat, const wxSize& aSize )
{
    wxString fullFileName;

    if( aFormat != EDA_3D_VIEWER_EXPORT_FORMAT::CLIPBOARD )
    {
        if( !getExportFileName( aFormat, fullFileName ) )
            return;
    }

    wxImage screenshotImage = captureScreenshot( aSize );

    if( screenshotImage.IsOk() )
    {
        saveOrCopyImage( screenshotImage, aFormat, fullFileName );
    }
}


bool EDA_3D_VIEWER_FRAME::getExportFileName( EDA_3D_VIEWER_EXPORT_FORMAT& aFormat, wxString& fullFileName )
{
    // Create combined wildcard for both formats
    const wxString wildcard = FILEEXT::JpegFileWildcard() + "|" + FILEEXT::PngFileWildcard();

    if( !m_defaultSaveScreenshotFileName.IsOk() )
        m_defaultSaveScreenshotFileName = Parent()->Prj().GetProjectFullName();

    // Set default extension based on current format
    const wxString defaultExt = ( aFormat == EDA_3D_VIEWER_EXPORT_FORMAT::JPEG ) ?
                                FILEEXT::JpegFileExtension : FILEEXT::PngFileExtension;
    m_defaultSaveScreenshotFileName.SetExt( defaultExt );

    wxFileDialog dlg( this, _( "3D Image File Name" ),
                      m_defaultSaveScreenshotFileName.GetPath(),
                      m_defaultSaveScreenshotFileName.GetFullName(), wildcard,
                      wxFD_SAVE | wxFD_OVERWRITE_PROMPT );

    KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

    // Set initial filter index based on current format
    dlg.SetFilterIndex( ( aFormat == EDA_3D_VIEWER_EXPORT_FORMAT::JPEG ) ? 0 : 1 );

    if( dlg.ShowModal() == wxID_CANCEL )
        return false;

    m_defaultSaveScreenshotFileName = dlg.GetPath();

    // Determine format based on file extension first
    wxString fileExt = m_defaultSaveScreenshotFileName.GetExt().Lower();
    EDA_3D_VIEWER_EXPORT_FORMAT detectedFormat;
    bool formatDetected = false;

    if( fileExt == wxT("jpg") || fileExt == wxT("jpeg") )
    {
        detectedFormat = EDA_3D_VIEWER_EXPORT_FORMAT::JPEG;
        formatDetected = true;
    }
    else if( fileExt == wxT("png") )
    {
        detectedFormat = EDA_3D_VIEWER_EXPORT_FORMAT::PNG;
        formatDetected = true;
    }

    // If format can't be determined from extension, use dropdown selection
    if( !formatDetected )
    {
        int filterIndex = dlg.GetFilterIndex();
        detectedFormat = ( filterIndex == 0 ) ? EDA_3D_VIEWER_EXPORT_FORMAT::JPEG :
                                               EDA_3D_VIEWER_EXPORT_FORMAT::PNG;

        // Append appropriate extension
        const wxString ext = ( detectedFormat == EDA_3D_VIEWER_EXPORT_FORMAT::JPEG ) ?
                            FILEEXT::JpegFileExtension : FILEEXT::PngFileExtension;
        m_defaultSaveScreenshotFileName.SetExt( ext );
    }

    // Update the format parameter
    aFormat = detectedFormat;

    // Check directory permissions using the updated filename
    wxFileName fn = m_defaultSaveScreenshotFileName;

    if( !fn.IsDirWritable() )
    {
        wxString msg;
        msg.Printf( _( "Insufficient permissions to save file '%s'." ),
                   m_defaultSaveScreenshotFileName.GetFullPath() );
        wxMessageBox( msg, _( "Error" ), wxOK | wxICON_ERROR, this );
        return false;
    }

    fullFileName = m_defaultSaveScreenshotFileName.GetFullPath();
    return true;
}


wxImage EDA_3D_VIEWER_FRAME::captureScreenshot( const wxSize& aSize )
{
    TRACK_BALL camera = m_trackBallCamera;
    camera.SetCurWindowSize( aSize );
    return captureScreenshotForCamera( camera, aSize );
}


wxImage EDA_3D_VIEWER_FRAME::captureScreenshotForCamera( const TRACK_BALL& aCamera, const wxSize& aSize )
{
    TRACK_BALL camera = aCamera;
    camera.SetCurWindowSize( aSize );
    camera.SetT0_and_T1_current_T();

    EDA_3D_VIEWER_SETTINGS* cfg       = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" );
    EDA_3D_VIEWER_SETTINGS* backupCfg = m_boardAdapter.m_Cfg;

    auto configRestorer = std::unique_ptr<void, std::function<void( void* )>>(
            reinterpret_cast<void*>( 1 ),
            [&]( void* ) { m_boardAdapter.m_Cfg = backupCfg; } );

    if( cfg )
        m_boardAdapter.m_Cfg = cfg;

    if( cfg && cfg->m_Render.engine == RENDER_ENGINE::RAYTRACING )
        return captureRaytracingScreenshot( m_boardAdapter, camera, aSize );
    else
        return captureOpenGLScreenshot( m_boardAdapter, camera, aSize );
}


namespace
{
class Lixteen3DSnipDialog : public wxDialog
{
public:
    enum class ResultAction
    {
        Cancel = 0,
        Copy,
        Save
    };

    Lixteen3DSnipDialog( wxWindow* aParent, const wxRect& aCanvasScreenRect, const wxImage& aSrcImage ) :
            wxDialog( aParent, wxID_ANY, wxEmptyString, aCanvasScreenRect.GetPosition(),
                      aCanvasScreenRect.GetSize(), wxBORDER_NONE ),
            m_srcImage( aSrcImage )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetCursor( wxCursor( wxCURSOR_CROSS ) );

        const wxSize clientSz = GetClientSize();
        wxImage      dispImg  = m_srcImage;
        if( dispImg.IsOk() && ( dispImg.GetWidth() != clientSz.x || dispImg.GetHeight() != clientSz.y )
            && clientSz.x > 0 && clientSz.y > 0 )
        {
            dispImg = m_srcImage.Scale( clientSz.x, clientSz.y, wxIMAGE_QUALITY_HIGH );
        }

        if( dispImg.IsOk() )
        {
            m_dispBmp = wxBitmap( dispImg );
            wxImage        dimImg = dispImg.Copy();
            unsigned char* rgb    = dimImg.GetData();
            const size_t   nBytes = static_cast<size_t>( dimImg.GetWidth() )
                                    * static_cast<size_t>( dimImg.GetHeight() ) * 3u;
            for( size_t i = 0; i < nBytes; ++i )
                rgb[i] = static_cast<unsigned char>( ( static_cast<unsigned int>( rgb[i] ) * 140u ) / 255u );
            m_dimBmp = wxBitmap( dimImg );
        }

        Bind( wxEVT_PAINT, &Lixteen3DSnipDialog::OnPaint, this );
        Bind( wxEVT_LEFT_DOWN, &Lixteen3DSnipDialog::OnLeftDown, this );
        Bind( wxEVT_LEFT_UP, &Lixteen3DSnipDialog::OnLeftUp, this );
        Bind( wxEVT_LEFT_DCLICK, &Lixteen3DSnipDialog::OnLeftDClick, this );
        Bind( wxEVT_RIGHT_UP, &Lixteen3DSnipDialog::OnRightUp, this );
        Bind( wxEVT_MOTION, &Lixteen3DSnipDialog::OnMotion, this );
        Bind( wxEVT_KEY_DOWN, &Lixteen3DSnipDialog::OnKeyDown, this );
        Bind( wxEVT_CHAR_HOOK, &Lixteen3DSnipDialog::OnKeyDown, this );
    }

    ResultAction   GetResultAction() const { return m_resultAction; }
    const wxImage& GetResultImage() const { return m_resultImage; }

private:
    enum class DrawTool
    {
        None = 0,
        Rect,
        Ellipse,
        Arrow,
        Pen,
        Text
    };

    enum class BarAct
    {
        ToolRect = 0,
        ToolEllipse,
        ToolArrow,
        ToolPen,
        ToolText,
        Undo,
        FullCanvas,
        Save,
        Cancel,
        Copy
    };

    enum class DragMode
    {
        None = 0,
        CreateSel,
        MoveSel,
        ResizeNW,
        ResizeN,
        ResizeNE,
        ResizeE,
        ResizeSE,
        ResizeS,
        ResizeSW,
        ResizeW,
        Annotate
    };

    struct Annotation
    {
        DrawTool             tool = DrawTool::None;
        wxPoint              p0;
        wxPoint              p1;
        std::vector<wxPoint> stroke;
        wxString             text;
        wxColour             color = wxColour( 239, 54, 48 );
    };

    struct BarBtn
    {
        BarAct   act;
        wxRect   rc;
        wxString tip;
        bool     enabled = true;
    };

    wxRect clampRectToCanvas( const wxRect& aRc ) const
    {
        const wxSize sz = GetClientSize();
        int          x1 = std::clamp( aRc.GetLeft(), 0, std::max( 0, sz.x - 1 ) );
        int          y1 = std::clamp( aRc.GetTop(), 0, std::max( 0, sz.y - 1 ) );
        int          x2 = std::clamp( aRc.GetRight() + 1, 0, sz.x );
        int          y2 = std::clamp( aRc.GetBottom() + 1, 0, sz.y );
        if( x2 < x1 )
            std::swap( x1, x2 );
        if( y2 < y1 )
            std::swap( y1, y2 );
        return wxRect( x1, y1, std::max( 1, x2 - x1 ), std::max( 1, y2 - y1 ) );
    }

    wxRect normalizedRect( const wxPoint& aA, const wxPoint& aB ) const
    {
        const int x1 = std::min( aA.x, aB.x );
        const int y1 = std::min( aA.y, aB.y );
        const int x2 = std::max( aA.x, aB.x );
        const int y2 = std::max( aA.y, aB.y );
        return clampRectToCanvas( wxRect( x1, y1, std::max( 1, x2 - x1 ), std::max( 1, y2 - y1 ) ) );
    }

    wxRect computeToolbarRect() const
    {
        if( !m_hasSelection )
            return wxRect();

        const int    btnSz = FromDIP( 30 );
        const int    padX  = FromDIP( 6 );
        const int    padY  = FromDIP( 4 );
        const int    sepW  = FromDIP( 9 );
        const int    totalW = padX * 2 + btnSz * 10 + sepW;
        const int    totalH = padY * 2 + btnSz;
        const wxSize sz     = GetClientSize();

        int tx = m_selRect.GetRight() + 1 - totalW;
        if( tx < FromDIP( 6 ) )
            tx = FromDIP( 6 );
        if( tx + totalW > sz.x - FromDIP( 6 ) )
            tx = std::max( FromDIP( 6 ), sz.x - totalW - FromDIP( 6 ) );

        int ty = m_selRect.GetBottom() + FromDIP( 8 );
        if( ty + totalH > sz.y - FromDIP( 6 ) )
        {
            const int aboveY = m_selRect.GetTop() - totalH - FromDIP( 8 );
            if( aboveY >= FromDIP( 6 ) )
                ty = aboveY;
            else
                ty = std::max( FromDIP( 6 ), sz.y - totalH - FromDIP( 10 ) );
        }

        return wxRect( tx, ty, totalW, totalH );
    }

    std::vector<BarBtn> computeToolbarButtons() const
    {
        std::vector<BarBtn> btns;
        const wxRect        barRc = computeToolbarRect();
        if( barRc.IsEmpty() )
            return btns;

        const int btnSz = FromDIP( 30 );
        const int padX  = FromDIP( 6 );
        const int padY  = FromDIP( 4 );
        const int sepW  = FromDIP( 9 );
        int       x     = barRc.x + padX;
        const int y     = barRc.y + padY;

        auto push = [&]( BarAct aAct, const char* aTipUtf8, bool aEnabled = true )
        {
            btns.push_back( { aAct, wxRect( x, y, btnSz, btnSz ), wxString::FromUTF8( aTipUtf8 ), aEnabled } );
            x += btnSz;
        };

        push( BarAct::ToolRect,    "矩形标注" );
        push( BarAct::ToolEllipse, "圆形标注" );
        push( BarAct::ToolArrow,   "箭头标注" );
        push( BarAct::ToolPen,     "画笔标注" );
        push( BarAct::ToolText,    "文字标注" );
        push( BarAct::Undo,        "撤销标注 (Ctrl+Z)", !m_annotations.empty() );
        x += sepW;
        push( BarAct::FullCanvas,  "框选整幅 3D 画面 (Ctrl+A)" );
        push( BarAct::Save,        "下载 · 另存为图片 (Ctrl+S)" );
        push( BarAct::Cancel,      "取消截图 (Esc)" );
        push( BarAct::Copy,        "完成 · 复制到剪贴板 (Enter)" );

        return btns;
    }

    DragMode hitTestSelectionHandle( const wxPoint& aPt ) const
    {
        if( !m_hasSelection )
            return DragMode::None;

        const int hs = FromDIP( 7 );
        const int l  = m_selRect.GetLeft();
        const int r  = m_selRect.GetRight();
        const int t  = m_selRect.GetTop();
        const int b  = m_selRect.GetBottom();
        const int mx = ( l + r ) / 2;
        const int my = ( t + b ) / 2;

        auto nearPt = [&]( int aX, int aY ) -> bool
        {
            return std::abs( aPt.x - aX ) <= hs && std::abs( aPt.y - aY ) <= hs;
        };

        if( nearPt( l, t ) ) return DragMode::ResizeNW;
        if( nearPt( r, t ) ) return DragMode::ResizeNE;
        if( nearPt( l, b ) ) return DragMode::ResizeSW;
        if( nearPt( r, b ) ) return DragMode::ResizeSE;
        if( nearPt( mx, t ) ) return DragMode::ResizeN;
        if( nearPt( mx, b ) ) return DragMode::ResizeS;
        if( nearPt( l, my ) ) return DragMode::ResizeW;
        if( nearPt( r, my ) ) return DragMode::ResizeE;

        if( std::abs( aPt.y - t ) <= hs && aPt.x >= l && aPt.x <= r ) return DragMode::ResizeN;
        if( std::abs( aPt.y - b ) <= hs && aPt.x >= l && aPt.x <= r ) return DragMode::ResizeS;
        if( std::abs( aPt.x - l ) <= hs && aPt.y >= t && aPt.y <= b ) return DragMode::ResizeW;
        if( std::abs( aPt.x - r ) <= hs && aPt.y >= t && aPt.y <= b ) return DragMode::ResizeE;

        if( m_selRect.Contains( aPt ) )
            return DragMode::MoveSel;

        return DragMode::None;
    }

    void drawAnnotation( wxGraphicsContext* aGc, const Annotation& aAnn,
                         double aOffX, double aOffY, double aScaleX, double aScaleY ) const
    {
        if( !aGc )
            return;

        const double avgScale = 0.5 * ( aScaleX + aScaleY );
        const double penW     = std::max( 2.0, FromDIP( 2 ) * avgScale );
        aGc->SetPen( wxPen( aAnn.color, static_cast<int>( std::lround( penW ) ) ) );
        aGc->SetBrush( *wxTRANSPARENT_BRUSH );

        auto tx = [&]( int aX ) { return ( aX - aOffX ) * aScaleX; };
        auto ty = [&]( int aY ) { return ( aY - aOffY ) * aScaleY; };

        switch( aAnn.tool )
        {
        case DrawTool::Rect:
        {
            const double x1 = std::min( tx( aAnn.p0.x ), tx( aAnn.p1.x ) );
            const double y1 = std::min( ty( aAnn.p0.y ), ty( aAnn.p1.y ) );
            const double w  = std::abs( tx( aAnn.p1.x ) - tx( aAnn.p0.x ) );
            const double h  = std::abs( ty( aAnn.p1.y ) - ty( aAnn.p0.y ) );
            if( w >= 1.0 && h >= 1.0 )
                aGc->DrawRectangle( x1, y1, w, h );
            break;
        }
        case DrawTool::Ellipse:
        {
            const double x1 = std::min( tx( aAnn.p0.x ), tx( aAnn.p1.x ) );
            const double y1 = std::min( ty( aAnn.p0.y ), ty( aAnn.p1.y ) );
            const double w  = std::abs( tx( aAnn.p1.x ) - tx( aAnn.p0.x ) );
            const double h  = std::abs( ty( aAnn.p1.y ) - ty( aAnn.p0.y ) );
            if( w >= 1.0 && h >= 1.0 )
                aGc->DrawEllipse( x1, y1, w, h );
            break;
        }
        case DrawTool::Arrow:
        {
            const double x0 = tx( aAnn.p0.x );
            const double y0 = ty( aAnn.p0.y );
            const double x1 = tx( aAnn.p1.x );
            const double y1 = ty( aAnn.p1.y );
            const double dx = x1 - x0;
            const double dy = y1 - y0;
            const double len = std::hypot( dx, dy );
            if( len >= 2.0 )
            {
                const double ux = dx / len;
                const double uy = dy / len;
                const double headLen = std::clamp( len * 0.24, 10.0 * avgScale, 20.0 * avgScale );
                const double headW   = headLen * 0.55;
                aGc->StrokeLine( x0, y0, x1 - ux * headLen * 0.65, y1 - uy * headLen * 0.65 );
                wxGraphicsPath p = aGc->CreatePath();
                p.MoveToPoint( x1, y1 );
                p.AddLineToPoint( x1 - ux * headLen - uy * headW, y1 - uy * headLen + ux * headW );
                p.AddLineToPoint( x1 - ux * headLen + uy * headW, y1 - uy * headLen - ux * headW );
                p.CloseSubpath();
                aGc->SetBrush( wxBrush( aAnn.color ) );
                aGc->SetPen( *wxTRANSPARENT_PEN );
                aGc->DrawPath( p );
            }
            break;
        }
        case DrawTool::Pen:
        {
            if( aAnn.stroke.size() >= 2 )
            {
                wxGraphicsPath p = aGc->CreatePath();
                p.MoveToPoint( tx( aAnn.stroke[0].x ), ty( aAnn.stroke[0].y ) );
                for( size_t i = 1; i < aAnn.stroke.size(); ++i )
                    p.AddLineToPoint( tx( aAnn.stroke[i].x ), ty( aAnn.stroke[i].y ) );
                aGc->StrokePath( p );
            }
            break;
        }
        case DrawTool::Text:
        {
            if( !aAnn.text.IsEmpty() )
            {
                wxFont f = GetFont();
                f.SetPointSize( std::max( 11, static_cast<int>( std::lround( 13.0 * avgScale ) ) ) );
                f.SetWeight( wxFONTWEIGHT_BOLD );
                aGc->SetFont( f, aAnn.color );
                aGc->DrawText( aAnn.text, tx( aAnn.p0.x ), ty( aAnn.p0.y ) );
            }
            break;
        }
        default:
            break;
        }
    }

    wxImage renderFinalCroppedImage() const
    {
        if( !m_srcImage.IsOk() )
            return wxImage();

        const wxSize sz = GetClientSize();
        const wxRect sel = m_hasSelection ? m_selRect : wxRect( 0, 0, sz.x, sz.y );

        const double scaleX = ( sz.x > 0 ) ? static_cast<double>( m_srcImage.GetWidth() ) / static_cast<double>( sz.x ) : 1.0;
        const double scaleY = ( sz.y > 0 ) ? static_cast<double>( m_srcImage.GetHeight() ) / static_cast<double>( sz.y ) : 1.0;

        const int sx = std::clamp( static_cast<int>( std::lround( sel.x * scaleX ) ), 0, std::max( 0, m_srcImage.GetWidth() - 1 ) );
        const int sy = std::clamp( static_cast<int>( std::lround( sel.y * scaleY ) ), 0, std::max( 0, m_srcImage.GetHeight() - 1 ) );
        const int sw = std::clamp( static_cast<int>( std::lround( sel.width * scaleX ) ), 1, m_srcImage.GetWidth() - sx );
        const int sh = std::clamp( static_cast<int>( std::lround( sel.height * scaleY ) ), 1, m_srcImage.GetHeight() - sy );

        wxImage cropped = m_srcImage.GetSubImage( wxRect( sx, sy, sw, sh ) );
        if( m_annotations.empty() || !cropped.IsOk() )
            return cropped;

        wxBitmap   bmp( cropped );
        wxMemoryDC memDc;
        memDc.SelectObject( bmp );
        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( memDc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            for( const Annotation& ann : m_annotations )
                drawAnnotation( gc.get(), ann, sel.x, sel.y, scaleX, scaleY );
        }
        memDc.SelectObject( wxNullBitmap );
        return bmp.ConvertToImage();
    }

    void finishWithAction( ResultAction aAct )
    {
        if( aAct != ResultAction::Cancel )
            m_resultImage = renderFinalCroppedImage();
        m_resultAction = aAct;
        EndModal( aAct == ResultAction::Cancel ? wxID_CANCEL : wxID_OK );
    }

    void drawToolbarIcon( wxGraphicsContext* aGc, BarAct aAct, const wxRect& aRc,
                          bool aActive, bool aHot, bool aEnabled ) const
    {
        const double cx = aRc.x + aRc.width * 0.5;
        const double cy = aRc.y + aRc.height * 0.5;
        const double s  = FromDIP( 13 ) * 0.5;

        if( aActive )
        {
            aGc->SetBrush( wxBrush( wxColour( 7, 193, 96, 36 ) ) );
            aGc->SetPen( wxPen( wxColour( 7, 193, 96 ), 1.0 ) );
            aGc->DrawRoundedRectangle( aRc.x + 2, aRc.y + 2, aRc.width - 4, aRc.height - 4, FromDIP( 5 ) );
        }
        else if( aHot && aEnabled )
        {
            aGc->SetBrush( wxBrush( wxColour( 0, 0, 0, 14 ) ) );
            aGc->SetPen( *wxTRANSPARENT_PEN );
            aGc->DrawRoundedRectangle( aRc.x + 2, aRc.y + 2, aRc.width - 4, aRc.height - 4, FromDIP( 5 ) );
        }

        wxColour fg = aEnabled ? ( aActive ? wxColour( 7, 168, 82 ) : wxColour( 55, 65, 81 ) )
                               : wxColour( 185, 192, 202 );
        if( aAct == BarAct::Cancel )
            fg = wxColour( 235, 68, 62 );
        else if( aAct == BarAct::Copy )
            fg = wxColour( 7, 193, 96 );

        const double lw = std::max( 1.5, FromDIP( 15 ) * 0.11 );
        wxGraphicsPenInfo pi( fg );
        pi.Width( lw ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND );
        aGc->SetPen( aGc->CreatePen( pi ) );
        aGc->SetBrush( *wxTRANSPARENT_BRUSH );

        switch( aAct )
        {
        case BarAct::ToolRect:
            aGc->DrawRoundedRectangle( cx - s, cy - s * 0.85, s * 2.0, s * 1.7, FromDIP( 1 ) );
            break;
        case BarAct::ToolEllipse:
            aGc->DrawEllipse( cx - s, cy - s * 0.88, s * 2.0, s * 1.76 );
            break;
        case BarAct::ToolArrow:
            aGc->StrokeLine( cx - s * 0.85, cy + s * 0.85, cx + s * 0.85, cy - s * 0.85 );
            aGc->StrokeLine( cx + s * 0.15, cy - s * 0.85, cx + s * 0.85, cy - s * 0.85 );
            aGc->StrokeLine( cx + s * 0.85, cy - s * 0.15, cx + s * 0.85, cy - s * 0.85 );
            break;
        case BarAct::ToolPen:
        {
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint( cx - s * 0.85, cy + s * 0.85 );
            p.AddLineToPoint( cx - s * 0.55, cy + s * 0.15 );
            p.AddLineToPoint( cx + s * 0.55, cy - s * 0.90 );
            p.AddLineToPoint( cx + s * 0.92, cy - s * 0.52 );
            p.AddLineToPoint( cx - s * 0.18, cy + s * 0.52 );
            p.CloseSubpath();
            aGc->StrokePath( p );
            break;
        }
        case BarAct::ToolText:
            aGc->StrokeLine( cx - s * 0.78, cy - s * 0.80, cx + s * 0.78, cy - s * 0.80 );
            aGc->StrokeLine( cx,            cy - s * 0.80, cx,            cy + s * 0.85 );
            break;
        case BarAct::Undo:
        {
            aGc->StrokeLine( cx - s * 0.75, cy - s * 0.15, cx + s * 0.35, cy - s * 0.15 );
            aGc->StrokeLine( cx - s * 0.75, cy - s * 0.15, cx - s * 0.25, cy - s * 0.65 );
            aGc->StrokeLine( cx - s * 0.75, cy - s * 0.15, cx - s * 0.25, cy + s * 0.35 );
            wxGraphicsPath arc = aGc->CreatePath();
            arc.MoveToPoint( cx + s * 0.35, cy - s * 0.15 );
            arc.AddQuadCurveToPoint( cx + s * 0.95, cy - s * 0.15, cx + s * 0.95, cy + s * 0.35 );
            arc.AddQuadCurveToPoint( cx + s * 0.95, cy + s * 0.82, cx + s * 0.20, cy + s * 0.82 );
            aGc->StrokePath( arc );
            break;
        }
        case BarAct::FullCanvas:
        {
            const double d = s * 0.88;
            const double c = s * 0.44;
            aGc->StrokeLine( cx - d, cy - d, cx - d + c, cy - d );
            aGc->StrokeLine( cx - d, cy - d, cx - d, cy - d + c );
            aGc->StrokeLine( cx + d, cy - d, cx + d - c, cy - d );
            aGc->StrokeLine( cx + d, cy - d, cx + d, cy - d + c );
            aGc->StrokeLine( cx - d, cy + d, cx - d + c, cy + d );
            aGc->StrokeLine( cx - d, cy + d, cx - d, cy + d - c );
            aGc->StrokeLine( cx + d, cy + d, cx + d - c, cy + d );
            aGc->StrokeLine( cx + d, cy + d, cx + d, cy + d - c );
            break;
        }
        case BarAct::Save:
        {
            aGc->StrokeLine( cx, cy - s * 0.85, cx, cy + s * 0.35 );
            aGc->StrokeLine( cx - s * 0.48, cy - s * 0.08, cx, cy + s * 0.40 );
            aGc->StrokeLine( cx + s * 0.48, cy - s * 0.08, cx, cy + s * 0.40 );
            wxPoint2DDouble tray[4] = {
                { cx - s * 0.88, cy + s * 0.28 },
                { cx - s * 0.88, cy + s * 0.82 },
                { cx + s * 0.88, cy + s * 0.82 },
                { cx + s * 0.88, cy + s * 0.28 }
            };
            aGc->StrokeLines( 4, tray );
            break;
        }
        case BarAct::Cancel:
            aGc->StrokeLine( cx - s * 0.72, cy - s * 0.72, cx + s * 0.72, cy + s * 0.72 );
            aGc->StrokeLine( cx + s * 0.72, cy - s * 0.72, cx - s * 0.72, cy + s * 0.72 );
            break;
        case BarAct::Copy:
        {
            wxGraphicsPenInfo piOk( fg );
            piOk.Width( lw * 1.25 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND );
            aGc->SetPen( aGc->CreatePen( piOk ) );
            wxPoint2DDouble chk[3] = {
                { cx - s * 0.82, cy + s * 0.04 },
                { cx - s * 0.22, cy + s * 0.66 },
                { cx + s * 0.88, cy - s * 0.62 }
            };
            aGc->StrokeLines( 3, chk );
            break;
        }
        }
    }

    void OnPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz = GetClientSize();

        if( m_dimBmp.IsOk() )
            dc.DrawBitmap( m_dimBmp, 0, 0, false );
        else
        {
            dc.SetBrush( wxBrush( wxColour( 24, 28, 34 ) ) );
            dc.SetPen( *wxTRANSPARENT_PEN );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );
        }

        if( m_hasSelection && m_dispBmp.IsOk() && m_selRect.width > 0 && m_selRect.height > 0 )
        {
            dc.SetClippingRegion( m_selRect );
            dc.DrawBitmap( m_dispBmp, 0, 0, false );
            dc.DestroyClippingRegion();
        }

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        if( !m_hasSelection )
        {
            const wxString hint = wxString::FromUTF8( "按住左键拖拽框选截图区域 · 单击全选画面 · Esc 退出" );
            wxFont         f    = GetFont();
            f.SetPointSize( std::max( 10, f.GetPointSize() ) );
            gc->SetFont( f, *wxWHITE );
            double tw = 0.0, th = 0.0;
            gc->GetTextExtent( hint, &tw, &th );
            const double padX = FromDIP( 14 );
            const double padY = FromDIP( 7 );
            const double bx   = ( sz.x - ( tw + padX * 2 ) ) * 0.5;
            const double by   = FromDIP( 18 );
            gc->SetBrush( wxBrush( wxColour( 18, 22, 28, 205 ) ) );
            gc->SetPen( wxPen( wxColour( 255, 255, 255, 45 ), 1.0 ) );
            gc->DrawRoundedRectangle( bx, by, tw + padX * 2, th + padY * 2, FromDIP( 8 ) );
            gc->DrawText( hint, bx + padX, by + padY );
            return;
        }

        // Draw annotations clipped to selection
        gc->Clip( m_selRect.x, m_selRect.y, m_selRect.width, m_selRect.height );
        for( const Annotation& ann : m_annotations )
            drawAnnotation( gc.get(), ann, 0.0, 0.0, 1.0, 1.0 );
        if( m_dragMode == DragMode::Annotate )
            drawAnnotation( gc.get(), m_pendingAnn, 0.0, 0.0, 1.0, 1.0 );
        gc->ResetClip();

        // WeChat emerald green selection frame + 8 handles
        const wxColour wechatGreen( 7, 193, 96 );
        gc->SetBrush( *wxTRANSPARENT_BRUSH );
        gc->SetPen( wxPen( wechatGreen, std::max( 2, FromDIP( 2 ) ) ) );
        gc->DrawRectangle( m_selRect.x + 0.5, m_selRect.y + 0.5,
                           std::max( 1.0, m_selRect.width - 1.0 ),
                           std::max( 1.0, m_selRect.height - 1.0 ) );

        if( m_activeTool == DrawTool::None )
        {
            const double hs = FromDIP( 6 );
            const double l  = m_selRect.GetLeft();
            const double r  = m_selRect.GetRight();
            const double t  = m_selRect.GetTop();
            const double b  = m_selRect.GetBottom();
            const double mx = ( l + r ) * 0.5;
            const double my = ( t + b ) * 0.5;
            const wxPoint2DDouble handles[8] = {
                { l, t }, { mx, t }, { r, t },
                { l, my },           { r, my },
                { l, b }, { mx, b }, { r, b }
            };
            gc->SetBrush( wxBrush( wechatGreen ) );
            gc->SetPen( wxPen( *wxWHITE, 1.0 ) );
            for( const wxPoint2DDouble& pt : handles )
                gc->DrawRectangle( pt.m_x - hs * 0.5, pt.m_y - hs * 0.5, hs, hs );
        }

        // Live pixel dimensions pill
        {
            const double scaleX = ( sz.x > 0 && m_srcImage.IsOk() )
                                          ? static_cast<double>( m_srcImage.GetWidth() ) / static_cast<double>( sz.x )
                                          : 1.0;
            const double scaleY = ( sz.y > 0 && m_srcImage.IsOk() )
                                          ? static_cast<double>( m_srcImage.GetHeight() ) / static_cast<double>( sz.y )
                                          : 1.0;
            const int      pxW   = std::max( 1, static_cast<int>( std::lround( m_selRect.width * scaleX ) ) );
            const int      pxH   = std::max( 1, static_cast<int>( std::lround( m_selRect.height * scaleY ) ) );
            const wxString badge = wxString::Format( wxS( "%d × %d" ), pxW, pxH );
            wxFont         bf    = GetFont();
            bf.SetPointSize( std::max( 8, bf.GetPointSize() - 1 ) );
            gc->SetFont( bf, *wxWHITE );
            double tw = 0.0, th = 0.0;
            gc->GetTextExtent( badge, &tw, &th );
            const double bw = tw + FromDIP( 12 );
            const double bh = th + FromDIP( 6 );
            const double bx = std::clamp( static_cast<double>( m_selRect.x ),
                                          static_cast<double>( FromDIP( 4 ) ),
                                          std::max( static_cast<double>( FromDIP( 4 ) ), sz.x - bw - FromDIP( 4 ) ) );
            double       by = m_selRect.y - bh - FromDIP( 5 );
            if( by < FromDIP( 4 ) )
                by = m_selRect.y + FromDIP( 6 );

            gc->SetBrush( wxBrush( wxColour( 20, 24, 30, 195 ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRoundedRectangle( bx, by, bw, bh, FromDIP( 4 ) );
            gc->DrawText( badge, bx + FromDIP( 6 ), by + FromDIP( 3 ) );
        }

        // Floating WeChat-style action toolbar
        if( m_dragMode != DragMode::CreateSel )
        {
            const wxRect barRc = computeToolbarRect();
            if( !barRc.IsEmpty() )
            {
                const double rad = FromDIP( 8 );
                gc->SetBrush( wxBrush( wxColour( 0, 0, 0, 32 ) ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->DrawRoundedRectangle( barRc.x, barRc.y + FromDIP( 2 ), barRc.width, barRc.height, rad );

                gc->SetBrush( wxBrush( wxColour( 255, 255, 255 ) ) );
                gc->SetPen( wxPen( wxColour( 218, 223, 232 ), 1.0 ) );
                gc->DrawRoundedRectangle( barRc.x + 0.5, barRc.y + 0.5,
                                          barRc.width - 1.0, barRc.height - 1.0, rad );

                const std::vector<BarBtn> btns = computeToolbarButtons();
                for( size_t i = 0; i < btns.size(); ++i )
                {
                    if( i == 6 )
                    {
                        const double sepX = btns[i].rc.x - FromDIP( 5 ) + 0.5;
                        gc->SetPen( wxPen( wxColour( 224, 228, 236 ), 1.0 ) );
                        gc->StrokeLine( sepX, barRc.y + FromDIP( 8 ), sepX, barRc.GetBottom() - FromDIP( 7 ) );
                    }
                    const bool isActive = ( btns[i].act == BarAct::ToolRect && m_activeTool == DrawTool::Rect )
                                          || ( btns[i].act == BarAct::ToolEllipse && m_activeTool == DrawTool::Ellipse )
                                          || ( btns[i].act == BarAct::ToolArrow && m_activeTool == DrawTool::Arrow )
                                          || ( btns[i].act == BarAct::ToolPen && m_activeTool == DrawTool::Pen )
                                          || ( btns[i].act == BarAct::ToolText && m_activeTool == DrawTool::Text );
                    drawToolbarIcon( gc.get(), btns[i].act, btns[i].rc,
                                     isActive, m_hoverBarIdx == static_cast<int>( i ), btns[i].enabled );
                }
            }
        }
    }

    void OnLeftDown( wxMouseEvent& aEvt )
    {
        const wxPoint pt = aEvt.GetPosition();

        // Check toolbar hit first
        if( m_hasSelection && computeToolbarRect().Contains( pt ) )
        {
            const std::vector<BarBtn> btns = computeToolbarButtons();
            for( const BarBtn& b : btns )
            {
                if( b.rc.Contains( pt ) && b.enabled )
                {
                    switch( b.act )
                    {
                    case BarAct::ToolRect:
                        m_activeTool = ( m_activeTool == DrawTool::Rect ) ? DrawTool::None : DrawTool::Rect;
                        break;
                    case BarAct::ToolEllipse:
                        m_activeTool = ( m_activeTool == DrawTool::Ellipse ) ? DrawTool::None : DrawTool::Ellipse;
                        break;
                    case BarAct::ToolArrow:
                        m_activeTool = ( m_activeTool == DrawTool::Arrow ) ? DrawTool::None : DrawTool::Arrow;
                        break;
                    case BarAct::ToolPen:
                        m_activeTool = ( m_activeTool == DrawTool::Pen ) ? DrawTool::None : DrawTool::Pen;
                        break;
                    case BarAct::ToolText:
                        m_activeTool = ( m_activeTool == DrawTool::Text ) ? DrawTool::None : DrawTool::Text;
                        break;
                    case BarAct::Undo:
                        if( !m_annotations.empty() )
                            m_annotations.pop_back();
                        break;
                    case BarAct::FullCanvas:
                        m_selRect = wxRect( wxPoint( 0, 0 ), GetClientSize() );
                        break;
                    case BarAct::Save:
                        finishWithAction( ResultAction::Save );
                        return;
                    case BarAct::Cancel:
                        finishWithAction( ResultAction::Cancel );
                        return;
                    case BarAct::Copy:
                        finishWithAction( ResultAction::Copy );
                        return;
                    }
                    Refresh( false );
                    return;
                }
            }
            return;
        }

        if( !m_hasSelection )
        {
            m_dragMode     = DragMode::CreateSel;
            m_dragStartPt  = pt;
            m_selRect      = wxRect( pt.x, pt.y, 1, 1 );
            m_hasSelection = true;
            CaptureMouse();
            Refresh( false );
            return;
        }

        if( m_activeTool != DrawTool::None && m_selRect.Contains( pt ) )
        {
            if( m_activeTool == DrawTool::Text )
            {
                wxTextEntryDialog dlg( this, wxString::FromUTF8( "请输入标注文字：" ),
                                       wxString::FromUTF8( "3D 截图文字标注" ) );
                if( dlg.ShowModal() == wxID_OK && !dlg.GetValue().IsEmpty() )
                {
                    Annotation ann;
                    ann.tool = DrawTool::Text;
                    ann.p0   = pt;
                    ann.text = dlg.GetValue();
                    m_annotations.push_back( std::move( ann ) );
                    Refresh( false );
                }
                return;
            }

            m_dragMode     = DragMode::Annotate;
            m_pendingAnn   = Annotation();
            m_pendingAnn.tool = m_activeTool;
            m_pendingAnn.p0   = pt;
            m_pendingAnn.p1   = pt;
            if( m_activeTool == DrawTool::Pen )
                m_pendingAnn.stroke.push_back( pt );
            CaptureMouse();
            Refresh( false );
            return;
        }

        const DragMode dm = hitTestSelectionHandle( pt );
        if( dm != DragMode::None )
        {
            m_dragMode    = dm;
            m_dragStartPt = pt;
            m_dragOrigSel = m_selRect;
            CaptureMouse();
            Refresh( false );
            return;
        }

        // Clicked outside selection: start fresh selection
        m_annotations.clear();
        m_activeTool   = DrawTool::None;
        m_dragMode     = DragMode::CreateSel;
        m_dragStartPt  = pt;
        m_selRect      = wxRect( pt.x, pt.y, 1, 1 );
        m_hasSelection = true;
        CaptureMouse();
        Refresh( false );
    }

    void OnMotion( wxMouseEvent& aEvt )
    {
        const wxPoint pt = aEvt.GetPosition();
        const wxSize  sz = GetClientSize();

        if( m_dragMode != DragMode::None )
        {
            if( m_dragMode == DragMode::CreateSel )
            {
                m_selRect = normalizedRect( m_dragStartPt, pt );
            }
            else if( m_dragMode == DragMode::MoveSel )
            {
                const int dx = pt.x - m_dragStartPt.x;
                const int dy = pt.y - m_dragStartPt.y;
                int       nx = std::clamp( m_dragOrigSel.x + dx, 0, std::max( 0, sz.x - m_dragOrigSel.width ) );
                int       ny = std::clamp( m_dragOrigSel.y + dy, 0, std::max( 0, sz.y - m_dragOrigSel.height ) );
                m_selRect    = wxRect( nx, ny, m_dragOrigSel.width, m_dragOrigSel.height );
            }
            else if( m_dragMode == DragMode::Annotate )
            {
                m_pendingAnn.p1 = pt;
                if( m_pendingAnn.tool == DrawTool::Pen )
                    m_pendingAnn.stroke.push_back( pt );
            }
            else
            {
                int l = m_dragOrigSel.GetLeft();
                int t = m_dragOrigSel.GetTop();
                int r = m_dragOrigSel.GetRight() + 1;
                int b = m_dragOrigSel.GetBottom() + 1;
                const int minSz = FromDIP( 20 );

                switch( m_dragMode )
                {
                case DragMode::ResizeNW: l = std::min( pt.x, r - minSz ); t = std::min( pt.y, b - minSz ); break;
                case DragMode::ResizeN:  t = std::min( pt.y, b - minSz ); break;
                case DragMode::ResizeNE: r = std::max( pt.x, l + minSz ); t = std::min( pt.y, b - minSz ); break;
                case DragMode::ResizeE:  r = std::max( pt.x, l + minSz ); break;
                case DragMode::ResizeSE: r = std::max( pt.x, l + minSz ); b = std::max( pt.y, t + minSz ); break;
                case DragMode::ResizeS:  b = std::max( pt.y, t + minSz ); break;
                case DragMode::ResizeSW: l = std::min( pt.x, r - minSz ); b = std::max( pt.y, t + minSz ); break;
                case DragMode::ResizeW:  l = std::min( pt.x, r - minSz ); break;
                default: break;
                }
                m_selRect = clampRectToCanvas( wxRect( l, t, std::max( minSz, r - l ), std::max( minSz, b - t ) ) );
            }
            Refresh( false );
            return;
        }

        // Hover toolbar buttons
        int newHoverBar = -1;
        if( m_hasSelection && computeToolbarRect().Contains( pt ) )
        {
            const std::vector<BarBtn> btns = computeToolbarButtons();
            for( size_t i = 0; i < btns.size(); ++i )
            {
                if( btns[i].rc.Contains( pt ) )
                {
                    newHoverBar = static_cast<int>( i );
                    SetCursor( btns[i].enabled ? wxCursor( wxCURSOR_HAND ) : wxNullCursor );
                    SetToolTip( btns[i].tip );
                    break;
                }
            }
            if( newHoverBar < 0 )
            {
                SetCursor( wxNullCursor );
                UnsetToolTip();
            }
        }
        else
        {
            UnsetToolTip();
            if( !m_hasSelection || m_activeTool != DrawTool::None )
            {
                SetCursor( wxCursor( wxCURSOR_CROSS ) );
            }
            else
            {
                switch( hitTestSelectionHandle( pt ) )
                {
                case DragMode::ResizeNW:
                case DragMode::ResizeSE: SetCursor( wxCursor( wxCURSOR_SIZENWSE ) ); break;
                case DragMode::ResizeNE:
                case DragMode::ResizeSW: SetCursor( wxCursor( wxCURSOR_SIZENESW ) ); break;
                case DragMode::ResizeN:
                case DragMode::ResizeS:  SetCursor( wxCursor( wxCURSOR_SIZENS ) );   break;
                case DragMode::ResizeW:
                case DragMode::ResizeE:  SetCursor( wxCursor( wxCURSOR_SIZEWE ) );   break;
                case DragMode::MoveSel:  SetCursor( wxCursor( wxCURSOR_SIZING ) );   break;
                default:                 SetCursor( wxCursor( wxCURSOR_CROSS ) );    break;
                }
            }
        }

        if( newHoverBar != m_hoverBarIdx )
        {
            m_hoverBarIdx = newHoverBar;
            Refresh( false );
        }
    }

    void OnLeftUp( wxMouseEvent& aEvt )
    {
        if( HasCapture() )
            ReleaseMouse();

        if( m_dragMode == DragMode::CreateSel )
        {
            if( m_selRect.width < FromDIP( 8 ) && m_selRect.height < FromDIP( 8 ) )
            {
                // Single click without drag -> select full 3D canvas cleanly
                m_selRect = wxRect( wxPoint( 0, 0 ), GetClientSize() );
            }
        }
        else if( m_dragMode == DragMode::Annotate )
        {
            const bool valid = ( m_pendingAnn.tool == DrawTool::Pen && m_pendingAnn.stroke.size() >= 2 )
                               || ( m_pendingAnn.tool != DrawTool::Pen
                                    && ( std::abs( m_pendingAnn.p1.x - m_pendingAnn.p0.x ) >= 3
                                         || std::abs( m_pendingAnn.p1.y - m_pendingAnn.p0.y ) >= 3 ) );
            if( valid )
                m_annotations.push_back( std::move( m_pendingAnn ) );
        }

        m_dragMode = DragMode::None;
        Refresh( false );
    }

    void OnLeftDClick( wxMouseEvent& aEvt )
    {
        if( m_hasSelection && m_activeTool == DrawTool::None && m_selRect.Contains( aEvt.GetPosition() )
            && !computeToolbarRect().Contains( aEvt.GetPosition() ) )
        {
            finishWithAction( ResultAction::Copy );
        }
    }

    void OnRightUp( wxMouseEvent& )
    {
        if( m_hasSelection && m_annotations.empty() )
        {
            m_hasSelection = false;
            m_activeTool   = DrawTool::None;
            Refresh( false );
        }
        else
        {
            finishWithAction( ResultAction::Cancel );
        }
    }

    void OnKeyDown( wxKeyEvent& aEvt )
    {
        const int key = aEvt.GetKeyCode();
        if( key == WXK_ESCAPE )
        {
            finishWithAction( ResultAction::Cancel );
            return;
        }
        if( key == WXK_RETURN || key == WXK_NUMPAD_ENTER )
        {
            if( m_hasSelection )
                finishWithAction( ResultAction::Copy );
            return;
        }
        if( aEvt.ControlDown() )
        {
            if( key == 'C' && m_hasSelection )
            {
                finishWithAction( ResultAction::Copy );
                return;
            }
            if( key == 'S' && m_hasSelection )
            {
                finishWithAction( ResultAction::Save );
                return;
            }
            if( key == 'Z' && !m_annotations.empty() )
            {
                m_annotations.pop_back();
                Refresh( false );
                return;
            }
            if( key == 'A' )
            {
                m_hasSelection = true;
                m_selRect      = wxRect( wxPoint( 0, 0 ), GetClientSize() );
                Refresh( false );
                return;
            }
        }
        aEvt.Skip();
    }

    wxImage                 m_srcImage;
    wxBitmap                m_dispBmp;
    wxBitmap                m_dimBmp;
    bool                    m_hasSelection = false;
    wxRect                  m_selRect;
    DragMode                m_dragMode = DragMode::None;
    wxPoint                 m_dragStartPt;
    wxRect                  m_dragOrigSel;
    DrawTool                m_activeTool = DrawTool::None;
    int                     m_hoverBarIdx = -1;
    std::vector<Annotation> m_annotations;
    Annotation              m_pendingAnn;
    ResultAction            m_resultAction = ResultAction::Cancel;
    wxImage                 m_resultImage;
};
} // namespace


void EDA_3D_VIEWER_FRAME::LaunchInteractiveScreenshot()
{
    if( !m_canvas )
        return;

    wxImage fullImg = captureCurrentViewScreenshot();
    if( !fullImg.IsOk() )
    {
        wxMessageBox( wxString::FromUTF8( "未能捕获当前 3D 画布画面，请稍后重试。" ),
                      wxString::FromUTF8( "3D 截图提示" ), wxOK | wxICON_WARNING, this );
        return;
    }

    const wxPoint scrPos = m_canvas->GetScreenPosition();
    const wxSize  scrSz  = m_canvas->GetSize();
    const wxRect  canvasRect( scrPos, scrSz );

    Lixteen3DSnipDialog snipDlg( this, canvasRect, fullImg );
    const int           rc = snipDlg.ShowModal();
    if( rc != wxID_OK || !snipDlg.GetResultImage().IsOk() )
        return;

    const wxImage& finalImg = snipDlg.GetResultImage();
    if( snipDlg.GetResultAction() == Lixteen3DSnipDialog::ResultAction::Copy )
    {
        copyImageToClipboard( finalImg );
        if( WX_INFOBAR* bar = GetInfoBar() )
        {
            bar->RemoveAllButtons();
            bar->AddCloseButton();
            bar->ShowMessageFor(
                    wxString::Format( wxString::FromUTF8( "已复制 3D 截图到剪贴板（%d × %d 像素）" ),
                                      finalImg.GetWidth(), finalImg.GetHeight() ),
                    4500, wxICON_INFORMATION );
        }
    }
    else if( snipDlg.GetResultAction() == Lixteen3DSnipDialog::ResultAction::Save )
    {
        EDA_3D_VIEWER_EXPORT_FORMAT fmt = EDA_3D_VIEWER_EXPORT_FORMAT::PNG;
        wxString                    fullFileName;
        if( getExportFileName( fmt, fullFileName ) )
        {
            saveImageToFile( finalImg, fmt, fullFileName );
            if( WX_INFOBAR* bar = GetInfoBar() )
            {
                bar->RemoveAllButtons();
                bar->AddCloseButton();
                bar->ShowMessageFor(
                        wxString::Format( wxString::FromUTF8( "已保存 3D 截图：%s（%d × %d 像素）" ),
                                          fullFileName, finalImg.GetWidth(), finalImg.GetHeight() ),
                        5000, wxICON_INFORMATION );
            }
        }
    }
}


void EDA_3D_VIEWER_FRAME::LaunchMultiViewExportDialog()
{
    if( !m_canvas || !GetBoard() )
        return;

    wxFileName brdFn( GetBoard()->GetFileName() );
    wxString   defaultDir  = brdFn.IsOk() ? brdFn.GetPath() : wxGetCwd();
    wxString   defaultStem = ( brdFn.IsOk() && !brdFn.GetName().IsEmpty() )
                                     ? brdFn.GetName()
                                     : wxString::FromUTF8( "board_3d" );

    if( !defaultDir.IsEmpty() )
    {
        wxFileName sub( defaultDir, wxEmptyString );
        sub.AppendDir( wxS( "3d_views" ) );
        defaultDir = sub.GetPath();
    }

    const wxSize curViewportSz = m_canvas->GetNativePixelSize().x > 0
                                         ? m_canvas->GetNativePixelSize()
                                         : m_canvas->GetClientSize();

    wxDialog dlg( this, wxID_ANY, wxString::FromUTF8( "快速导出统一尺寸多视角 3D 视图" ),
                  wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE );
    wxBoxSizer* root = new wxBoxSizer( wxVERTICAL );

    auto addHeader = [&]( const char* aTitle )
    {
        wxStaticText* st = new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( aTitle ) );
        wxFont        f  = st->GetFont();
        f.SetWeight( wxFONTWEIGHT_BOLD );
        st->SetFont( f );
        root->Add( st, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );
    };

    addHeader( "1. 选择要导出的视角（所有图片尺寸与比例严格一致）" );

    wxFlexGridSizer* viewGrid = new wxFlexGridSizer( 4, FromDIP( 8 ), FromDIP( 12 ) );
    wxCheckBox*      cbFront  = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "前视图 (Front)" ) );
    wxCheckBox*      cbBack   = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "后视图 (Back)" ) );
    wxCheckBox*      cbLeft   = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "左视图 (Left)" ) );
    wxCheckBox*      cbRight  = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "右视图 (Right)" ) );
    wxCheckBox*      cbTop    = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "顶视图 (Top)" ) );
    wxCheckBox*      cbBottom = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "底视图 (Bottom)" ) );
    wxCheckBox*      cbIso    = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "等轴视图 (Iso)" ) );

    cbFront->SetValue( true );
    cbBack->SetValue( true );
    cbLeft->SetValue( true );
    cbRight->SetValue( true );
    cbTop->SetValue( true );
    cbBottom->SetValue( true );
    cbIso->SetValue( true );

    viewGrid->Add( cbFront );
    viewGrid->Add( cbBack );
    viewGrid->Add( cbLeft );
    viewGrid->Add( cbRight );
    viewGrid->Add( cbTop );
    viewGrid->Add( cbBottom );
    viewGrid->Add( cbIso );
    root->Add( viewGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    wxBoxSizer* quickSelRow = new wxBoxSizer( wxHORIZONTAL );
    wxButton*   btnFourSide = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "仅前后左右" ) );
    wxButton*   btnSixOrtho = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "六面正视图" ) );
    wxButton*   btnAllViews = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "全选 7 视图" ) );
    quickSelRow->Add( btnFourSide, 0, wxRIGHT, FromDIP( 6 ) );
    quickSelRow->Add( btnSixOrtho, 0, wxRIGHT, FromDIP( 6 ) );
    quickSelRow->Add( btnAllViews, 0 );
    root->Add( quickSelRow, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    btnFourSide->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        cbFront->SetValue( true );  cbBack->SetValue( true );
        cbLeft->SetValue( true );   cbRight->SetValue( true );
        cbTop->SetValue( false );   cbBottom->SetValue( false );
        cbIso->SetValue( false );
    } );
    btnSixOrtho->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        cbFront->SetValue( true );  cbBack->SetValue( true );
        cbLeft->SetValue( true );   cbRight->SetValue( true );
        cbTop->SetValue( true );    cbBottom->SetValue( true );
        cbIso->SetValue( false );
    } );
    btnAllViews->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        cbFront->SetValue( true );  cbBack->SetValue( true );
        cbLeft->SetValue( true );   cbRight->SetValue( true );
        cbTop->SetValue( true );    cbBottom->SetValue( true );
        cbIso->SetValue( true );
    } );

    addHeader( "2. 统一图片分辨率与构图" );

    wxFlexGridSizer* sizeGrid = new wxFlexGridSizer( 2, FromDIP( 8 ), FromDIP( 10 ) );
    sizeGrid->AddGrowableCol( 1, 1 );

    wxArrayString resPresets;
    resPresets.Add( wxString::FromUTF8( "1920 × 1080（全高清 16:9 推荐）" ) );
    resPresets.Add( wxString::FromUTF8( "2560 × 1440（2K 超清 16:9）" ) );
    resPresets.Add( wxString::FromUTF8( "2000 × 2000（正方形 1:1 规格书）" ) );
    resPresets.Add( wxString::FromUTF8( "2400 × 1600（3:2 横幅）" ) );
    resPresets.Add( wxString::FromUTF8( "1280 × 720（HD 轻量）" ) );
    resPresets.Add( wxString::Format( wxString::FromUTF8( "当前视口尺寸（%d × %d）" ),
                                      curViewportSz.x, curViewportSz.y ) );
    resPresets.Add( wxString::FromUTF8( "自定义尺寸" ) );

    wxChoice* chPreset = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, resPresets );
    chPreset->SetSelection( 0 );

    wxBoxSizer* whRow = new wxBoxSizer( wxHORIZONTAL );
    wxSpinCtrl* spW   = new wxSpinCtrl( &dlg, wxID_ANY, wxS( "1920" ), wxDefaultPosition,
                                        wxSize( FromDIP( 92 ), -1 ), wxSP_ARROW_KEYS, 256, 8192, 1920 );
    wxSpinCtrl* spH   = new wxSpinCtrl( &dlg, wxID_ANY, wxS( "1080" ), wxDefaultPosition,
                                        wxSize( FromDIP( 92 ), -1 ), wxSP_ARROW_KEYS, 256, 8192, 1080 );
    whRow->Add( spW, 0, wxALIGN_CENTER_VERTICAL );
    whRow->Add( new wxStaticText( &dlg, wxID_ANY, wxS( " × " ) ), 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP( 4 ) );
    whRow->Add( spH, 0, wxALIGN_CENTER_VERTICAL );
    whRow->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( " 像素" ) ), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

    chPreset->Bind( wxEVT_CHOICE, [&]( wxCommandEvent& )
    {
        switch( chPreset->GetSelection() )
        {
        case 0: spW->SetValue( 1920 ); spH->SetValue( 1080 ); break;
        case 1: spW->SetValue( 2560 ); spH->SetValue( 1440 ); break;
        case 2: spW->SetValue( 2000 ); spH->SetValue( 2000 ); break;
        case 3: spW->SetValue( 2400 ); spH->SetValue( 1600 ); break;
        case 4: spW->SetValue( 1280 ); spH->SetValue( 720 );  break;
        case 5:
            spW->SetValue( std::clamp( curViewportSz.x, 256, 8192 ) );
            spH->SetValue( std::clamp( curViewportSz.y, 256, 8192 ) );
            break;
        default: break;
        }
    } );

    sizeGrid->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "尺寸预设：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    sizeGrid->Add( chPreset, 1, wxEXPAND );
    sizeGrid->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "统一宽高：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    sizeGrid->Add( whRow, 1, wxEXPAND );
    root->Add( sizeGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    wxCheckBox* cbOrtho    = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "使用正交投影（严格等比对齐，无透视畸变）" ) );
    wxCheckBox* cbWhiteBg  = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "使用纯白背景导出（适合规格书与评审文档）" ) );
    wxCheckBox* cbOverview = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "额外合成多视角总览拼图 (_MultiView)" ) );
    cbOrtho->SetValue( true );
    cbWhiteBg->SetValue( false );
    cbOverview->SetValue( true );
    root->Add( cbOrtho, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );
    root->Add( cbWhiteBg, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );
    root->Add( cbOverview, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );

    addHeader( "3. 输出目录与文件名" );

    wxFlexGridSizer* outGrid = new wxFlexGridSizer( 2, FromDIP( 8 ), FromDIP( 10 ) );
    outGrid->AddGrowableCol( 1, 1 );

    wxBoxSizer* dirRow = new wxBoxSizer( wxHORIZONTAL );
    wxTextCtrl* txtDir = new wxTextCtrl( &dlg, wxID_ANY, defaultDir, wxDefaultPosition, wxSize( FromDIP( 280 ), -1 ) );
    wxButton*   btnDir = new wxButton( &dlg, wxID_ANY, wxString::FromUTF8( "浏览..." ) );
    dirRow->Add( txtDir, 1, wxEXPAND | wxRIGHT, FromDIP( 6 ) );
    dirRow->Add( btnDir, 0 );

    btnDir->Bind( wxEVT_BUTTON, [&]( wxCommandEvent& )
    {
        wxDirDialog dd( &dlg, wxString::FromUTF8( "选择多视角图片保存目录" ), txtDir->GetValue() );
        if( dd.ShowModal() == wxID_OK )
            txtDir->SetValue( dd.GetPath() );
    } );

    wxTextCtrl*   txtPrefix = new wxTextCtrl( &dlg, wxID_ANY, defaultStem );
    wxArrayString fmtChoices;
    fmtChoices.Add( wxString::FromUTF8( "PNG（无损推荐）" ) );
    fmtChoices.Add( wxString::FromUTF8( "JPG（体积更小）" ) );
    wxChoice* chFmt = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, fmtChoices );
    chFmt->SetSelection( 0 );

    outGrid->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "保存目录：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    outGrid->Add( dirRow, 1, wxEXPAND );
    outGrid->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "文件前缀：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    outGrid->Add( txtPrefix, 1, wxEXPAND );
    outGrid->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( "图片格式：" ) ), 0, wxALIGN_CENTER_VERTICAL );
    outGrid->Add( chFmt, 1, wxEXPAND );
    root->Add( outGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    wxCheckBox* cbOpenDir = new wxCheckBox( &dlg, wxID_ANY, wxString::FromUTF8( "导出完成后打开所在文件夹" ) );
    cbOpenDir->SetValue( true );
    root->Add( cbOpenDir, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    wxBoxSizer* btnRow = new wxBoxSizer( wxHORIZONTAL );
    wxButton*   btnOk  = new wxButton( &dlg, wxID_OK, wxString::FromUTF8( "一键导出" ) );
    wxButton*   btnCan = new wxButton( &dlg, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
    btnOk->SetDefault();
    btnRow->AddStretchSpacer( 1 );
    btnRow->Add( btnCan, 0, wxRIGHT, FromDIP( 8 ) );
    btnRow->Add( btnOk, 0 );
    root->Add( btnRow, 0, wxEXPAND | wxALL, FromDIP( 12 ) );

    dlg.SetSizerAndFit( root );
    LixteenApplyRecursiveDialogTheme( &dlg, true );
    LixteenSyncMswControlSubtree( &dlg );
    dlg.CentreOnParent();

    if( dlg.ShowModal() != wxID_OK )
        return;

    struct ViewSpec
    {
        const char* suffix;
        const char* labelUtf8;
        VIEW3D_TYPE viewType;
        bool        isIso;
    };

    std::vector<ViewSpec> selected;
    if( cbFront->GetValue() )  selected.push_back( { "Front",  "前视图 (Front)",  VIEW3D_TYPE::VIEW3D_FRONT,  false } );
    if( cbBack->GetValue() )   selected.push_back( { "Back",   "后视图 (Back)",   VIEW3D_TYPE::VIEW3D_BACK,   false } );
    if( cbLeft->GetValue() )   selected.push_back( { "Left",   "左视图 (Left)",   VIEW3D_TYPE::VIEW3D_LEFT,   false } );
    if( cbRight->GetValue() )  selected.push_back( { "Right",  "右视图 (Right)",  VIEW3D_TYPE::VIEW3D_RIGHT,  false } );
    if( cbTop->GetValue() )    selected.push_back( { "Top",    "顶视图 (Top)",    VIEW3D_TYPE::VIEW3D_TOP,    false } );
    if( cbBottom->GetValue() ) selected.push_back( { "Bottom", "底视图 (Bottom)", VIEW3D_TYPE::VIEW3D_BOTTOM, false } );
    if( cbIso->GetValue() )    selected.push_back( { "Iso",    "等轴视图 (Iso)",  VIEW3D_TYPE::VIEW3D_TOP,    true  } );

    if( selected.empty() )
    {
        wxMessageBox( wxString::FromUTF8( "请至少勾选一个需要导出的视角。" ),
                      wxString::FromUTF8( "多视角导出" ), wxOK | wxICON_INFORMATION, this );
        return;
    }

    const wxString outDirStr = txtDir->GetValue().Trim( true ).Trim( false );
    const wxString prefixStr = txtPrefix->GetValue().Trim( true ).Trim( false ).IsEmpty()
                                       ? wxString::FromUTF8( "board_3d" )
                                       : txtPrefix->GetValue().Trim( true ).Trim( false );
    const wxSize   outSize( spW->GetValue(), spH->GetValue() );
    const bool     useOrtho   = cbOrtho->GetValue();
    const bool     useWhiteBg = cbWhiteBg->GetValue();
    const bool     makeSheet  = cbOverview->GetValue();
    const bool     isJpg      = ( chFmt->GetSelection() == 1 );
    const wxString ext        = isJpg ? wxS( "jpg" ) : wxS( "png" );

    std::error_code dirEc;
    std::filesystem::create_directories( std::filesystem::path( outDirStr.wc_str() ), dirEc );
    if( dirEc )
    {
        wxMessageBox( wxString::FromUTF8( "无法创建输出目录：\n" ) + outDirStr,
                      wxString::FromUTF8( "多视角导出失败" ), wxOK | wxICON_ERROR, this );
        return;
    }

    wxBusyCursor  wait;
    const SFVEC4F savedBgTop = m_boardAdapter.m_BgColorTop;
    const SFVEC4F savedBgBot = m_boardAdapter.m_BgColorBot;
    auto          restoreBg  = std::unique_ptr<void, std::function<void( void* )>>(
            reinterpret_cast<void*>( 1 ),
            [&]( void* )
            {
                m_boardAdapter.m_BgColorTop = savedBgTop;
                m_boardAdapter.m_BgColorBot = savedBgBot;
                if( m_canvas )
                    m_canvas->Request_refresh( false );
            } );

    if( useWhiteBg )
    {
        m_boardAdapter.m_BgColorTop = SFVEC4F( 1.0f, 1.0f, 1.0f, 1.0f );
        m_boardAdapter.m_BgColorBot = SFVEC4F( 1.0f, 1.0f, 1.0f, 1.0f );
    }

    std::vector<std::pair<wxString, wxImage>> capturedViews;
    int                                       savedCount = 0;

    for( const ViewSpec& spec : selected )
    {
        TRACK_BALL cam = m_trackBallCamera;
        cam.SetCurWindowSize( outSize );
        cam.SetProjection( useOrtho ? PROJECTION_TYPE::ORTHO : m_trackBallCamera.GetProjection() );
        cam.Reset();

        if( spec.isIso )
        {
            cam.RotateX( -0.66f );
            cam.RotateZ( 0.40f );
        }
        else
        {
            cam.SetT0_and_T1_current_T();
            cam.ViewCommand_T1( spec.viewType );
            cam.Interpolate( 1.0f );
        }

        cam.Zoom( 1.15f );
        cam.Update();
        cam.SetT0_and_T1_current_T();

        wxImage img = captureScreenshotForCamera( cam, outSize );
        if( !img.IsOk() )
            continue;

        wxFileName outFn( outDirStr, prefixStr + wxS( "_" ) + wxString::FromAscii( spec.suffix ), ext );
        if( img.SaveFile( outFn.GetFullPath(), isJpg ? wxBITMAP_TYPE_JPEG : wxBITMAP_TYPE_PNG ) )
        {
            ++savedCount;
            if( makeSheet )
                capturedViews.emplace_back( wxString::FromUTF8( spec.labelUtf8 ), img );
        }
    }

    if( makeSheet && capturedViews.size() >= 2 )
    {
        const int cols   = ( capturedViews.size() <= 4 ) ? 2 : 3;
        const int rows   = static_cast<int>( ( capturedViews.size() + cols - 1 ) / cols );
        const int cellW  = std::min( 960, outSize.x );
        const int cellH  = std::max( 180, static_cast<int>( std::lround( static_cast<double>( cellW ) * outSize.y / std::max( 1, outSize.x ) ) ) );
        const int pad    = 20;
        const int titleH = 34;
        const int sheetW = pad + cols * ( cellW + pad );
        const int sheetH = pad + rows * ( cellH + titleH + pad );

        wxBitmap   sheetBmp( sheetW, sheetH, 24 );
        wxMemoryDC mdc;
        mdc.SelectObject( sheetBmp );
        mdc.SetBrush( wxBrush( wxColour( 248, 250, 252 ) ) );
        mdc.SetPen( *wxTRANSPARENT_PEN );
        mdc.DrawRectangle( 0, 0, sheetW, sheetH );

        wxFont lblFont( 11, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD );
        mdc.SetFont( lblFont );
        mdc.SetTextForeground( wxColour( 30, 41, 59 ) );

        for( size_t i = 0; i < capturedViews.size(); ++i )
        {
            const int c  = static_cast<int>( i ) % cols;
            const int r  = static_cast<int>( i ) / cols;
            const int cx = pad + c * ( cellW + pad );
            const int cy = pad + r * ( cellH + titleH + pad );

            mdc.SetBrush( *wxWHITE_BRUSH );
            mdc.SetPen( wxPen( wxColour( 214, 220, 230 ), 1 ) );
            mdc.DrawRectangle( cx, cy, cellW, cellH + titleH );

            wxImage scaled = capturedViews[i].second;
            if( scaled.GetWidth() != cellW || scaled.GetHeight() != cellH )
                scaled = scaled.Scale( cellW, cellH, wxIMAGE_QUALITY_HIGH );
            mdc.DrawBitmap( wxBitmap( scaled ), cx, cy, false );

            const wxString& label = capturedViews[i].first;
            wxSize          ts    = mdc.GetTextExtent( label );
            mdc.DrawText( label, cx + ( cellW - ts.x ) / 2, cy + cellH + ( titleH - ts.y ) / 2 );
        }

        mdc.SelectObject( wxNullBitmap );
        wxFileName sheetFn( outDirStr, prefixStr + wxS( "_MultiView" ), ext );
        sheetBmp.ConvertToImage().SaveFile( sheetFn.GetFullPath(),
                                            isJpg ? wxBITMAP_TYPE_JPEG : wxBITMAP_TYPE_PNG );
    }

    if( savedCount > 0 )
    {
        if( WX_INFOBAR* bar = GetInfoBar() )
        {
            bar->RemoveAllButtons();
            bar->AddCloseButton();
            bar->ShowMessageFor(
                    wxString::Format( wxString::FromUTF8( "已成功导出 %d 张统一尺寸（%d × %d）多视角 3D 视图：%s" ),
                                      savedCount, outSize.x, outSize.y, outDirStr ),
                    7000, wxICON_INFORMATION );
        }
        if( cbOpenDir->GetValue() )
            wxLaunchDefaultApplication( outDirStr );
    }
    else
    {
        wxMessageBox( wxString::FromUTF8( "未能导出任何视角图片，请检查目录写入权限。" ),
                      wxString::FromUTF8( "多视角导出失败" ), wxOK | wxICON_ERROR, this );
    }
}


void EDA_3D_VIEWER_FRAME::setupRenderingConfig( BOARD_ADAPTER& aAdapter )
{
    EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" );

    if( cfg )
        aAdapter.m_Cfg = cfg;
}


static void flatten3dScreenshotAlpha( wxImage& aImage, const BOARD_ADAPTER& aAdapter,
                                      bool aCompositeSemiTransparent )
{
    if( !aImage.IsOk() || !aImage.HasAlpha() )
        return;

    const int            rw   = aImage.GetWidth();
    const int            rh   = aImage.GetHeight();
    unsigned char*       rgb  = aImage.GetData();
    const unsigned char* alp  = aImage.GetAlpha();

    if( !rgb || !alp || rw <= 0 || rh <= 0 )
        return;

    const SFVEC4F& bgTop = aAdapter.m_BgColorTop;
    const SFVEC4F& bgBot = aAdapter.m_BgColorBot;
    const bool     useFallbackBg = ( bgTop.a <= 0.001f && bgBot.a <= 0.001f
                                     && bgTop.r <= 0.001f && bgTop.g <= 0.001f && bgTop.b <= 0.001f
                                     && bgBot.r <= 0.001f && bgBot.g <= 0.001f && bgBot.b <= 0.001f );

    for( int y = 0; y < rh; ++y )
    {
        const double t   = rh > 1 ? static_cast<double>( y ) / static_cast<double>( rh - 1 ) : 0.0;
        const double bgR = useFallbackBg
                             ? ( 0.93 + ( 0.78 - 0.93 ) * t ) * 255.0
                             : ( static_cast<double>( bgTop.r )
                                 + ( static_cast<double>( bgBot.r ) - static_cast<double>( bgTop.r ) ) * t ) * 255.0;
        const double bgG = useFallbackBg
                             ? ( 0.95 + ( 0.82 - 0.95 ) * t ) * 255.0
                             : ( static_cast<double>( bgTop.g )
                                 + ( static_cast<double>( bgBot.g ) - static_cast<double>( bgTop.g ) ) * t ) * 255.0;
        const double bgB = useFallbackBg
                             ? ( 0.97 + ( 0.88 - 0.97 ) * t ) * 255.0
                             : ( static_cast<double>( bgTop.b )
                                 + ( static_cast<double>( bgBot.b ) - static_cast<double>( bgTop.b ) ) * t ) * 255.0;

        for( int x = 0; x < rw; ++x )
        {
            const size_t  idx   = static_cast<size_t>( y ) * static_cast<size_t>( rw ) + static_cast<size_t>( x );
            const uint8_t aByte = alp[idx];

            if( aByte == 255 )
                continue;

            if( aByte == 0 )
            {
                rgb[idx * 3 + 0] = static_cast<unsigned char>( std::clamp( bgR, 0.0, 255.0 ) );
                rgb[idx * 3 + 1] = static_cast<unsigned char>( std::clamp( bgG, 0.0, 255.0 ) );
                rgb[idx * 3 + 2] = static_cast<unsigned char>( std::clamp( bgB, 0.0, 255.0 ) );
            }
            else if( aCompositeSemiTransparent || useFallbackBg )
            {
                const double a = static_cast<double>( aByte ) / 255.0;
                rgb[idx * 3 + 0] = static_cast<unsigned char>(
                        std::clamp( rgb[idx * 3 + 0] * a + bgR * ( 1.0 - a ), 0.0, 255.0 ) );
                rgb[idx * 3 + 1] = static_cast<unsigned char>(
                        std::clamp( rgb[idx * 3 + 1] * a + bgG * ( 1.0 - a ), 0.0, 255.0 ) );
                rgb[idx * 3 + 2] = static_cast<unsigned char>(
                        std::clamp( rgb[idx * 3 + 2] * a + bgB * ( 1.0 - a ), 0.0, 255.0 ) );
            }
        }
    }

    aImage.ClearAlpha();
}


wxImage EDA_3D_VIEWER_FRAME::captureRaytracingScreenshot( BOARD_ADAPTER& aAdapter, TRACK_BALL& aCamera, const wxSize& aSize )
{
    BOARD_ADAPTER tempadapter;
    tempadapter.SetBoard( GetBoard() );
    tempadapter.m_Cfg = aAdapter.m_Cfg;
    tempadapter.InitSettings( nullptr, nullptr );
    tempadapter.m_BgColorTop = aAdapter.m_BgColorTop;
    tempadapter.m_BgColorBot = aAdapter.m_BgColorBot;
    tempadapter.Set3dCacheManager( aAdapter.Get3dCacheManager() );

    RENDER_3D_RAYTRACE_RAM raytrace( tempadapter, aCamera );
    raytrace.SetCurWindowSize( aSize );

    while( raytrace.Redraw( false, nullptr, nullptr ) );

    uint8_t* rgbaBuffer = raytrace.GetBuffer();
    wxSize   realSize   = raytrace.GetRealBufferSize();

    if( !rgbaBuffer )
        return wxImage();

    wxImage result = convertRGBAToImage( rgbaBuffer, realSize );
    flatten3dScreenshotAlpha( result, tempadapter, true );
    return result;
}


wxImage EDA_3D_VIEWER_FRAME::convertRGBAToImage( uint8_t* aRGBABuffer, const wxSize& aRealSize )
{
    const unsigned int wxh = aRealSize.x * aRealSize.y;

    unsigned char* rgbBuffer   = (unsigned char*) malloc( wxh * 3 );
    unsigned char* alphaBuffer = (unsigned char*) malloc( wxh );

    unsigned char* rgbaPtr  = aRGBABuffer;
    unsigned char* rgbPtr   = rgbBuffer;
    unsigned char* alphaPtr = alphaBuffer;

    for( int y = 0; y < aRealSize.y; y++ )
    {
        for( int x = 0; x < aRealSize.x; x++ )
        {
            rgbPtr[0]   = rgbaPtr[0];
            rgbPtr[1]   = rgbaPtr[1];
            rgbPtr[2]   = rgbaPtr[2];
            alphaPtr[0] = rgbaPtr[3];

            rgbaPtr  += 4;
            rgbPtr   += 3;
            alphaPtr += 1;
        }
    }

    wxImage screenshotImage;
    screenshotImage.Create( aRealSize );
    screenshotImage.SetData( rgbBuffer );
    screenshotImage.SetAlpha( alphaBuffer );
    return screenshotImage.Mirror( false );
}


wxImage EDA_3D_VIEWER_FRAME::captureOpenGLScreenshot( BOARD_ADAPTER& aAdapter, TRACK_BALL& aCamera, const wxSize& aSize )
{
    if( aSize.x <= 0 || aSize.y <= 0 )
        return wxImage();

    EDA_3D_VIEWER_SETTINGS*                  cfg = aAdapter.m_Cfg;
    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS* renderCfg = cfg ? &cfg->m_Render : nullptr;

    if( m_canvas && !m_suspended && m_canvas->IsShownOnScreen() && m_boardAdapter.GetBoard() == GetBoard() )
    {
        TRACK_BALL              savedCamera     = m_trackBallCamera;
        EDA_3D_VIEWER_SETTINGS* savedCanvasCfg  = m_boardAdapter.m_Cfg;
        const bool              savedHighlight  = renderCfg ? renderCfg->highlight_on_rollover : false;
        const bool              savedNavigator  = renderCfg ? renderCfg->show_navigator : true;
        const RENDER_ENGINE     savedEngine     = renderCfg ? renderCfg->engine : RENDER_ENGINE::OPENGL;

        auto restoreLiveState = std::unique_ptr<void, std::function<void(void*)>>(
            reinterpret_cast<void*>(1),
            [&](void*) {
                m_trackBallCamera = savedCamera;
                if( renderCfg )
                {
                    renderCfg->highlight_on_rollover = savedHighlight;
                    renderCfg->show_navigator        = savedNavigator;
                    renderCfg->engine                = savedEngine;
                }
                m_boardAdapter.m_Cfg = savedCanvasCfg;
            }
        );

        m_boardAdapter.m_Cfg = cfg ? cfg : savedCanvasCfg;
        m_trackBallCamera    = aCamera;

        if( renderCfg )
        {
            renderCfg->show_navigator        = false;
            renderCfg->highlight_on_rollover = false;
            renderCfg->engine                = RENDER_ENGINE::OPENGL;
        }

        wxWindowUpdateLocker       noUpdates( this );
        std::vector<unsigned char> buffer( static_cast<size_t>( aSize.x ) * static_cast<size_t>( aSize.y ) * 4u, 0 );
        m_canvas->RenderToFrameBuffer( buffer.data(), aSize.x, aSize.y );
        wxImage result = convertRGBAToImage( buffer.data(), aSize );
        flatten3dScreenshotAlpha( result, m_boardAdapter, false );
        return result;
    }

    ANTIALIASING_MODE aaMode = cfg ? static_cast<ANTIALIASING_MODE>( cfg->m_Render.opengl_AA_mode )
                                   : ANTIALIASING_MODE::AA_NONE;

    wxFrame temp( this, wxID_ANY, wxEmptyString, wxDefaultPosition, aSize, wxFRAME_NO_TASKBAR );
    temp.Hide();
    BOARD_ADAPTER tempadapter;
    tempadapter.SetBoard( GetBoard() );
    tempadapter.m_Cfg = cfg;
    tempadapter.InitSettings( nullptr, nullptr );
    tempadapter.Set3dCacheManager( aAdapter.Get3dCacheManager() );

    auto canvas = std::make_unique<EDA_3D_CANVAS>( &temp,
                                               OGL_ATT_LIST::GetAttributesList( aaMode, true ),
                                               tempadapter, aCamera,
                                               aAdapter.Get3dCacheManager() );

    canvas->SetSize( aSize );
    configureCanvas( canvas, cfg );
    wxWindowUpdateLocker noUpdates( this );

    const bool          savedHighlight = renderCfg ? renderCfg->highlight_on_rollover : false;
    const bool          savedNavigator = renderCfg ? renderCfg->show_navigator : true;
    const RENDER_ENGINE savedEngine    = renderCfg ? renderCfg->engine : RENDER_ENGINE::OPENGL;

    auto restoreTempCfg = std::unique_ptr<void, std::function<void(void*)>>(
        reinterpret_cast<void*>(1),
        [&](void*) {
            if( renderCfg )
            {
                renderCfg->highlight_on_rollover = savedHighlight;
                renderCfg->show_navigator        = savedNavigator;
                renderCfg->engine                = savedEngine;
            }
        }
    );

    if( renderCfg )
    {
        renderCfg->show_navigator        = false;
        renderCfg->highlight_on_rollover = false;
        renderCfg->engine                = RENDER_ENGINE::OPENGL;
    }

    std::vector<unsigned char> buffer( static_cast<size_t>( aSize.x ) * static_cast<size_t>( aSize.y ) * 4u, 0 );
    canvas->RenderToFrameBuffer( buffer.data(), aSize.x, aSize.y );
    wxImage result = convertRGBAToImage( buffer.data(), aSize );
    flatten3dScreenshotAlpha( result, tempadapter, false );
    return result;
}


void EDA_3D_VIEWER_FRAME::configureCanvas( std::unique_ptr<EDA_3D_CANVAS>& aCanvas, EDA_3D_VIEWER_SETTINGS* aCfg )
{
    if( aCfg )
    {
        aCanvas->SetAnimationEnabled( aCfg->m_Camera.animation_enabled );
        aCanvas->SetMovingSpeedMultiplier( aCfg->m_Camera.moving_speed_multiplier );
        aCanvas->SetProjectionMode( aCfg->m_Camera.projection_mode );
    }

    aCanvas->SetVcSettings( EDA_DRAW_PANEL_GAL::GetVcSettings() );
}


void EDA_3D_VIEWER_FRAME::saveOrCopyImage( const wxImage& aScreenshotImage, EDA_3D_VIEWER_EXPORT_FORMAT aFormat, const wxString& aFullFileName )
{
    if( aFormat == EDA_3D_VIEWER_EXPORT_FORMAT::CLIPBOARD )
    {
        copyImageToClipboard( aScreenshotImage );
    }
    else
    {
        saveImageToFile( aScreenshotImage, aFormat, aFullFileName );
    }
}


void EDA_3D_VIEWER_FRAME::copyImageToClipboard( const wxImage& aScreenshotImage )
{
    wxBitmap bitmap( aScreenshotImage );
    wxLogNull doNotLog;

    if( wxTheClipboard->Open() )
    {
        wxBitmapDataObject* dobjBmp = new wxBitmapDataObject( bitmap );

        if( !wxTheClipboard->SetData( dobjBmp ) )
            wxMessageBox( _( "Failed to copy image to clipboard" ) );

        wxTheClipboard->Flush();
        wxTheClipboard->Close();
    }
}


void EDA_3D_VIEWER_FRAME::saveImageToFile( const wxImage& aScreenshotImage, EDA_3D_VIEWER_EXPORT_FORMAT aFormat, const wxString& aFullFileName )
{
    bool fmt_is_jpeg = ( aFormat == EDA_3D_VIEWER_EXPORT_FORMAT::JPEG );

    if( !aScreenshotImage.SaveFile( aFullFileName, fmt_is_jpeg ? wxBITMAP_TYPE_JPEG : wxBITMAP_TYPE_PNG ) )
    {
        wxMessageBox( _( "Can't save file" ) );
    }
}


void EDA_3D_VIEWER_FRAME::RenderEngineChanged()
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::RenderEngineChanged()" ) );

    if( m_canvas )
        m_canvas->RenderEngineChanged();
}


void EDA_3D_VIEWER_FRAME::loadCommonSettings()
{
    wxCHECK_RET( m_canvas, wxT( "Cannot load settings to null canvas" ) );

    COMMON_SETTINGS* settings = Pgm().GetCommonSettings();

    // TODO(JE) use all control options
    m_boardAdapter.m_MousewheelPanning = settings->m_Input.scroll_modifier_zoom != 0;
}


void EDA_3D_VIEWER_FRAME::applySettings( EDA_3D_VIEWER_SETTINGS* cfg )
{
    m_boardAdapter.m_Cfg = cfg;

    m_canvas->SetAnimationEnabled( cfg->m_Camera.animation_enabled );
    m_canvas->SetMovingSpeedMultiplier( cfg->m_Camera.moving_speed_multiplier );
    m_canvas->SetProjectionMode( cfg->m_Camera.projection_mode );

    m_canvas->SetVcSettings( EDA_DRAW_PANEL_GAL::GetVcSettings() );
}


bool EDA_3D_VIEWER_FRAME::LixteenRenderAndCapturePng( const wxString& aBoardRenderPng,
                                                      const wxString& aWindowCapturePng,
                                                      const wxSize&   aRenderSize,
                                                      int*            aOutModelRefCount )
{
    if( aOutModelRefCount )
    {
        int modelRefs = 0;
        if( BOARD* brd = GetBoard() )
        {
            for( const FOOTPRINT* fp : brd->Footprints() )
            {
                if( fp && !fp->Models().empty() )
                {
                    ++modelRefs;
                }
            }
        }
        *aOutModelRefCount = modelRefs;
    }

    EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" );
    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS backupRender;
    bool                                    hasBackupCfg = false;
    if( cfg )
    {
        backupRender = cfg->m_Render;
        hasBackupCfg = true;
        cfg->m_Render.engine                   = RENDER_ENGINE::OPENGL;
        cfg->m_Render.material_mode            = MATERIAL_MODE::NORMAL;
        cfg->m_Render.grid_type                = GRID3D_TYPE::NONE;
        cfg->m_Render.show_navigator           = false;
        cfg->m_Render.highlight_on_rollover    = false;
        cfg->m_Render.opengl_copper_thickness  = true;
        const LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE gfxProfile = LixteenGetEffectiveGraphicsProfile();
        cfg->m_Render.opengl_AA_mode = static_cast<ANTIALIASING_MODE>(
                std::clamp( gfxProfile.aa3dMode, static_cast<int>( ANTIALIASING_MODE::AA_NONE ),
                            static_cast<int>( ANTIALIASING_MODE::AA_8X ) ) );
        if( gfxProfile.disable3dAaOnMove )
            cfg->m_Render.opengl_AA_disableOnMove = true;
    }

    SetClientSize( wxSize( FromDIP( 1380 ), FromDIP( 880 ) ) );
    CentreOnScreen();
    if( m_canvas )
        m_canvas->CancelDeferredReloadForImmediateRender();
    Show( true );
    Layout();
    ReloadRequest();
    wxYield();
    LixteenApplyWindowChromeTheme( this );
    if( m_appearancePanel )
    {
        m_appearancePanel->OnDarkModeToggle();
    }
    LixteenSyncMswControlSubtree( this );
    wxYield();

    m_trackBallCamera.Reset();
    m_trackBallCamera.RotateX( -0.66f );
    m_trackBallCamera.RotateZ( 0.40f );
    m_trackBallCamera.Zoom( 1.24f );
    m_trackBallCamera.Update();
    NewDisplay( true );
    wxYield();

    wxImage oglCanvasImg = captureCurrentViewScreenshot();
    wxImage oglWindowImg = oglCanvasImg;

    // Render live interactive OpenGL viewport WITH the Apple macOS Sequoia 3D orientation gizmo
    // enabled so full-window captures (m6_1_3d_viewer_light.png) accurately reflect the live UI
    // while keeping standalone board renders (aBoardRenderPng) clean and gizmo-free.
    if( cfg && m_canvas && !aWindowCapturePng.IsEmpty() )
    {
        cfg->m_Render.show_navigator = true;
        const wxSize cSz = m_canvas->GetSize();
        if( cSz.x > 16 && cSz.y > 16 )
        {
            std::vector<unsigned char> buf( static_cast<size_t>( cSz.x ) * static_cast<size_t>( cSz.y ) * 4u, 0 );
            m_canvas->RenderToFrameBuffer( buf.data(), cSz.x, cSz.y );
            wxImage liveImg = convertRGBAToImage( buf.data(), cSz );
            flatten3dScreenshotAlpha( liveImg, m_boardAdapter, false );
            if( liveImg.IsOk() )
            {
                oglWindowImg = liveImg;
            }
        }
        wxYield();
    }

    bool winSaved = aWindowCapturePng.IsEmpty();
    if( !aWindowCapturePng.IsEmpty() )
    {
        wxImage winImg;
#ifdef __WXMSW__
        HWND hwnd = static_cast<HWND>( GetHWND() );
        if( hwnd )
        {
            RECT wr{};
            if( ::GetWindowRect( hwnd, &wr ) )
            {
                const int w = wr.right - wr.left;
                const int h = wr.bottom - wr.top;
                if( w > 10 && h > 10 )
                {
                    HDC     scrDc  = ::GetDC( nullptr );
                    HDC     memDc  = ::CreateCompatibleDC( scrDc );
                    HBITMAP hBmp   = ::CreateCompatibleBitmap( scrDc, w, h );
                    HGDIOBJ oldObj = ::SelectObject( memDc, hBmp );
                    BOOL    okPw   = ::PrintWindow( hwnd, memDc, PW_RENDERFULLCONTENT );
                    if( !okPw )
                    {
                        okPw = ::PrintWindow( hwnd, memDc, 0 );
                    }
                    if( okPw )
                    {
                        BITMAPINFO bmi{};
                        bmi.bmiHeader.biSize        = sizeof( BITMAPINFOHEADER );
                        bmi.bmiHeader.biWidth       = w;
                        bmi.bmiHeader.biHeight      = -h;
                        bmi.bmiHeader.biPlanes      = 1;
                        bmi.bmiHeader.biBitCount    = 32;
                        bmi.bmiHeader.biCompression = BI_RGB;
                        std::vector<unsigned char> rgba( static_cast<size_t>( w ) * static_cast<size_t>( h ) * 4u, 0 );
                        if( ::GetDIBits( scrDc, hBmp, 0, static_cast<UINT>( h ), rgba.data(), &bmi, DIB_RGB_COLORS ) > 0 )
                        {
                            winImg.Create( w, h, false );
                            unsigned char* dst = winImg.GetData();
                            for( int i = 0; i < w * h; ++i )
                            {
                                dst[i * 3 + 0] = rgba[i * 4 + 2];
                                dst[i * 3 + 1] = rgba[i * 4 + 1];
                                dst[i * 3 + 2] = rgba[i * 4 + 0];
                            }
                            if( m_canvas && oglWindowImg.IsOk() )
                            {
                                const wxPoint cPos = m_canvas->GetScreenPosition();
                                const wxSize  cSz  = m_canvas->GetSize();
                                const int     dx   = cPos.x - wr.left;
                                const int     dy   = cPos.y - wr.top;
                                if( cSz.x > 10 && cSz.y > 10 )
                                {
                                    wxImage scaled = oglWindowImg;
                                    if( scaled.GetWidth() != cSz.x || scaled.GetHeight() != cSz.y )
                                    {
                                        scaled = oglWindowImg.Scale( cSz.x, cSz.y, wxIMAGE_QUALITY_HIGH );
                                    }
                                    if( scaled.HasAlpha() )
                                    {
                                        scaled.ClearAlpha();
                                    }
                                    winImg.Paste( scaled, dx, dy );
                                }
                            }
                        }
                    }
                    ::SelectObject( memDc, oldObj );
                    ::DeleteObject( hBmp );
                    ::DeleteDC( memDc );
                    ::ReleaseDC( nullptr, scrDc );
                }
            }
        }
#endif
        if( !winImg.IsOk() && oglCanvasImg.IsOk() )
        {
            winImg = oglCanvasImg;
        }
        if( winImg.IsOk() )
        {
            if( winImg.HasAlpha() )
            {
                winImg.ClearAlpha();
            }
            winSaved = winImg.SaveFile( aWindowCapturePng, wxBITMAP_TYPE_PNG );
        }
    }

    bool renderSaved = aBoardRenderPng.IsEmpty();
    if( !aBoardRenderPng.IsEmpty() )
    {
        if( cfg )
        {
            cfg->m_Render.engine                               = RENDER_ENGINE::RAYTRACING;
            cfg->m_Render.raytrace_anti_aliasing               = true;
            cfg->m_Render.raytrace_shadows                     = true;
            cfg->m_Render.raytrace_reflections                 = true;
            cfg->m_Render.raytrace_refractions                 = false;
            cfg->m_Render.raytrace_post_processing             = true;
            cfg->m_Render.raytrace_procedural_textures         = false;
            cfg->m_Render.raytrace_backfloor                   = false;
            cfg->m_Render.raytrace_nrsamples_shadows           = 2;
            cfg->m_Render.raytrace_nrsamples_reflections       = 2;
            cfg->m_Render.raytrace_recursivelevel_reflections  = 1;
        }

        TRACK_BALL rayCam = m_trackBallCamera;
        rayCam.SetCurWindowSize( aRenderSize );
        wxImage renderImg = captureRaytracingScreenshot( m_boardAdapter, rayCam, aRenderSize );
        if( !renderImg.IsOk() )
        {
            renderImg = captureOpenGLScreenshot( m_boardAdapter, rayCam, aRenderSize );
        }
        if( renderImg.IsOk() )
        {
            if( renderImg.HasAlpha() )
            {
                const int            rw   = renderImg.GetWidth();
                const int            rh   = renderImg.GetHeight();
                unsigned char*       rgb  = renderImg.GetData();
                const unsigned char* alp  = renderImg.GetAlpha();
                for( int y = 0; y < rh; ++y )
                {
                    const double t      = rh > 1 ? static_cast<double>( y ) / static_cast<double>( rh - 1 ) : 0.0;
                    const double bgR    = ( 0.93 + ( 0.78 - 0.93 ) * t ) * 255.0;
                    const double bgG    = ( 0.95 + ( 0.82 - 0.95 ) * t ) * 255.0;
                    const double bgB    = ( 0.97 + ( 0.88 - 0.97 ) * t ) * 255.0;
                    for( int x = 0; x < rw; ++x )
                    {
                        const size_t idx = static_cast<size_t>( y ) * static_cast<size_t>( rw ) + static_cast<size_t>( x );
                        const double a   = static_cast<double>( alp[idx] ) / 255.0;
                        if( a < 0.999 )
                        {
                            rgb[idx * 3 + 0] = static_cast<unsigned char>( std::clamp( rgb[idx * 3 + 0] * a + bgR * ( 1.0 - a ), 0.0, 255.0 ) );
                            rgb[idx * 3 + 1] = static_cast<unsigned char>( std::clamp( rgb[idx * 3 + 1] * a + bgG * ( 1.0 - a ), 0.0, 255.0 ) );
                            rgb[idx * 3 + 2] = static_cast<unsigned char>( std::clamp( rgb[idx * 3 + 2] * a + bgB * ( 1.0 - a ), 0.0, 255.0 ) );
                        }
                    }
                }
                renderImg.ClearAlpha();
            }
            renderSaved = renderImg.SaveFile( aBoardRenderPng, wxBITMAP_TYPE_PNG );
        }
    }

    if( cfg && hasBackupCfg )
    {
        cfg->m_Render = backupRender;
    }

    return winSaved && renderSaved;
}


namespace
{
inline double easeInOutCubic( double t )
{
    t = std::clamp( t, 0.0, 1.0 );
    return ( t < 0.5 ) ? ( 4.0 * t * t * t ) : ( 1.0 - std::pow( -2.0 * t + 2.0, 3.0 ) * 0.5 );
}
} // namespace


void EDA_3D_VIEWER_FRAME::SetBendFoldRatio( double aRatio, bool aStopAnim )
{
    if( aStopAnim )
        StopBendAnimation();

    const double clamped = std::clamp( aRatio, 0.0, 1.0 );
    m_flexAnimPhase      = clamped;
    m_boardAdapter.SetRigidFlexFoldRatio( clamped );

    if( m_appearancePanel )
        m_appearancePanel->SyncRigidFlexFoldUi( clamped, m_flexAnimRunning );

    Redraw();
}


void EDA_3D_VIEWER_FRAME::SetBendAnimOptions( bool aPingPong, double aSpeed )
{
    m_flexAnimPingPong = aPingPong;
    m_flexAnimSpeed    = std::clamp( aSpeed, 0.25, 4.0 );
}


void EDA_3D_VIEWER_FRAME::StartBendAnimation( bool aPingPong, double aSpeed, bool aFromZero )
{
    if( !m_boardAdapter.IsRigidFlexActive() )
        return;

    m_flexAnimPingPong = aPingPong;
    m_flexAnimOnceMode = !aPingPong;
    m_flexAnimSpeed    = std::clamp( aSpeed, 0.25, 4.0 );
    m_flexAnimRunning  = true;

    if( aFromZero || ( m_flexAnimOnceMode && m_flexAnimPhase >= 0.99 ) )
    {
        m_flexAnimPhase = 0.0;
        m_flexAnimDir   = 1.0;
        m_boardAdapter.SetRigidFlexFoldRatio( 0.0 );
    }

    if( !m_flexAnimTimer.IsRunning() )
        m_flexAnimTimer.Start( 16 ); // ~60fps smooth bending

    if( m_appearancePanel )
        m_appearancePanel->SyncRigidFlexFoldUi( m_boardAdapter.GetRigidFlexFoldRatio(), true );
}


void EDA_3D_VIEWER_FRAME::StopBendAnimation()
{
    if( m_flexAnimTimer.IsRunning() )
        m_flexAnimTimer.Stop();
    const bool wasRunning = m_flexAnimRunning;
    m_flexAnimRunning     = false;

    if( wasRunning && m_appearancePanel )
        m_appearancePanel->SyncRigidFlexFoldUi( m_boardAdapter.GetRigidFlexFoldRatio(), false );
}


void EDA_3D_VIEWER_FRAME::MaybeTriggerAutoPlayBendOnOpen()
{
    if( m_suspended || !IsShownOnScreen() || IsIconized() )
        return;

    if( m_appearancePanel )
        m_appearancePanel->UpdateLayerCtls();

    if( !m_flexAutoPlayedOnOpen && m_boardAdapter.IsRigidFlexActive() &&
        m_boardAdapter.GetRigidFlexConfig().auto_play_on_3d_open )
    {
        m_flexAutoPlayedOnOpen = true;
        StartBendAnimation( false, 1.0, true );
    }
}


void EDA_3D_VIEWER_FRAME::onFlexAnimTimer( wxTimerEvent& )
{
    if( !m_flexAnimRunning || m_suspended || !IsShownOnScreen() || IsIconized() ||
        !m_boardAdapter.IsRigidFlexActive() )
    {
        StopBendAnimation();
        return;
    }

    constexpr double dtSec = 0.016;
    m_flexAnimPhase += m_flexAnimDir * dtSec * 0.45 * m_flexAnimSpeed;

    if( m_flexAnimOnceMode )
    {
        if( m_flexAnimPhase >= 1.0 )
        {
            m_flexAnimPhase = 1.0;
            m_boardAdapter.SetRigidFlexFoldRatio( 1.0 );
            StopBendAnimation();
            Redraw();
            return;
        }
    }
    else
    {
        if( m_flexAnimPhase >= 1.0 )
        {
            m_flexAnimPhase = 1.0;
            m_flexAnimDir   = -1.0;
        }
        else if( m_flexAnimPhase <= 0.0 )
        {
            m_flexAnimPhase = 0.0;
            m_flexAnimDir   = 1.0;
        }
    }

    const double eased = easeInOutCubic( m_flexAnimPhase );
    m_boardAdapter.SetRigidFlexFoldRatio( eased );

    if( m_appearancePanel )
        m_appearancePanel->SyncRigidFlexFoldUi( eased, true );

    Redraw();
}


void EDA_3D_VIEWER_FRAME::LaunchExportBendVideoDialog()
{
    if( !m_canvas || !GetBoard() )
        return;

    StopBendAnimation();

    if( !m_boardAdapter.IsRigidFlexActive() )
    {
        wxMessageBox( wxString::FromUTF8( "当前板卡尚未启用软板或软硬结合弯折模式。\n请先在右侧「软板与弯折仿真」或 PCB 属性栏中启用 FPC / 软硬结合板。" ),
                      wxString::FromUTF8( "导出弯折动画视频" ), wxOK | wxICON_INFORMATION, this );
        return;
    }

    wxFileName brdFn( GetBoard()->GetFileName() );
    wxString   defDir  = brdFn.IsOk() ? brdFn.GetPath() : wxGetCwd();
    wxString   defName = ( brdFn.IsOk() && !brdFn.GetName().IsEmpty() )
                                 ? ( brdFn.GetName() + wxS( "_bend_3d.mp4" ) )
                                 : wxString::FromUTF8( "board_bend_3d.mp4" );

    wxDialog dlg( this, wxID_ANY, wxString::FromUTF8( "导出软板 3D 弯折动画视频" ),
                  wxDefaultPosition, FromDIP( wxSize( 440, 340 ) ),
                  wxDEFAULT_DIALOG_STYLE );

    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* form = new wxFlexGridSizer( 2, FromDIP( 8 ), FromDIP( 10 ) );
    form->AddGrowableCol( 1, 1 );

    auto addRow = [&]( const char* aLbl, wxWindow* aCtrl )
    {
        form->Add( new wxStaticText( &dlg, wxID_ANY, wxString::FromUTF8( aLbl ) ),
                   0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
        form->Add( aCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL );
    };

    wxArrayString fmtChoices;
    fmtChoices.Add( wxString::FromUTF8( "MP4 高清视频 (H.264 推荐)" ) );
    fmtChoices.Add( wxString::FromUTF8( "AVI 无损视频 (全平台兼容)" ) );
    auto* chFmt = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, fmtChoices );
    chFmt->SetSelection( 0 );
    addRow( "导出格式", chFmt );

    wxArrayString resChoices;
    resChoices.Add( wxString::FromUTF8( "1280 × 720 (720p 高清)" ) );
    resChoices.Add( wxString::FromUTF8( "1920 × 1080 (1080p 全高清)" ) );
    resChoices.Add( wxString::FromUTF8( "960 × 540 (快速预览)" ) );
    auto* chRes = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, resChoices );
    chRes->SetSelection( 0 );
    addRow( "视频分辨率", chRes );

    wxArrayString fpsChoices;
    fpsChoices.Add( wxS( "30 fps" ) );
    fpsChoices.Add( wxS( "60 fps" ) );
    auto* chFps = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, fpsChoices );
    chFps->SetSelection( 0 );
    addRow( "视频帧率", chFps );

    wxArrayString durChoices;
    durChoices.Add( wxString::FromUTF8( "2.5 秒" ) );
    durChoices.Add( wxString::FromUTF8( "4.0 秒（推荐）" ) );
    durChoices.Add( wxString::FromUTF8( "6.0 秒" ) );
    auto* chDur = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, durChoices );
    chDur->SetSelection( 1 );
    addRow( "动画时长", chDur );

    wxArrayString motionChoices;
    motionChoices.Add( wxString::FromUTF8( "展平 → 弯折 → 展平（往返循环）" ) );
    motionChoices.Add( wxString::FromUTF8( "展平 0% → 完全弯折 100%（单程）" ) );
    motionChoices.Add( wxString::FromUTF8( "往返弯折 + 360° 环绕旋转展示" ) );
    auto* chMotion = new wxChoice( &dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, motionChoices );
    chMotion->SetSelection( 0 );
    addRow( "动画脚本", chMotion );

    root->Add( form, 0, wxEXPAND | wxALL, FromDIP( 14 ) );
    root->AddStretchSpacer( 1 );

    auto* btns = new wxBoxSizer( wxHORIZONTAL );
    auto* bnCancel = new wxButton( &dlg, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
    auto* bnOk     = new wxButton( &dlg, wxID_OK, wxString::FromUTF8( "选择路径并开始导出" ) );
    bnOk->SetDefault();
    btns->AddStretchSpacer( 1 );
    btns->Add( bnCancel, 0, wxRIGHT, FromDIP( 8 ) );
    btns->Add( bnOk, 0 );
    root->Add( btns, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 14 ) );

    dlg.SetSizer( root );
    dlg.Layout();
    dlg.CentreOnParent();
    LixteenApplyRecursiveDialogTheme( &dlg, true );

    if( dlg.ShowModal() != wxID_OK )
        return;

    const bool isAvi = ( chFmt->GetSelection() == 1 );
    const wxString ext = isAvi ? wxS( "avi" ) : wxS( "mp4" );
    if( isAvi && defName.EndsWith( wxS( ".mp4" ) ) )
        defName = defName.Left( defName.Length() - 4 ) + wxS( ".avi" );

    wxFileDialog saveDlg( this, wxString::FromUTF8( "保存 3D 弯折动画视频" ),
                          defDir, defName,
                          isAvi ? wxString::FromUTF8( "AVI 视频 (*.avi)|*.avi" )
                                : wxString::FromUTF8( "MP4 视频 (*.mp4)|*.mp4" ),
                          wxFD_SAVE | wxFD_OVERWRITE_PROMPT );
    if( saveDlg.ShowModal() != wxID_OK )
        return;

    static constexpr int kWidths[3]  = { 1280, 1920, 960 };
    static constexpr int kHeights[3] = { 720, 1080, 540 };
    const int rIdx   = std::clamp( chRes->GetSelection(), 0, 2 );
    const wxSize outSz( kWidths[rIdx], kHeights[rIdx] );
    const int fps    = ( chFps->GetSelection() == 1 ) ? 60 : 30;
    static constexpr double kDurs[3] = { 2.5, 4.0, 6.0 };
    const double durSec = kDurs[std::clamp( chDur->GetSelection(), 0, 2 )];
    const int totalFrames = std::max( 15, static_cast<int>( std::lround( durSec * fps ) ) );
    const int motionMode  = chMotion->GetSelection();

    const std::filesystem::path outPath( saveDlg.GetPath().wc_str() );

    lixteen::pcb::BendVideoWriter writer;
    std::string                   errMsg;
    const auto fmt = isAvi ? lixteen::pcb::BendVideoFormat::AviRaw
                           : lixteen::pcb::BendVideoFormat::Mp4H264;
    if( !writer.Open( outPath, outSz.x, outSz.y, fps, fmt, &errMsg ) )
    {
        wxMessageBox( wxString::FromUTF8( "创建视频文件失败：\n" ) + wxString::FromUTF8( errMsg ),
                      wxString::FromUTF8( "导出弯折动画视频" ), wxOK | wxICON_ERROR, this );
        return;
    }

    const double savedFold = m_boardAdapter.GetRigidFlexFoldRatio();
    auto restoreState = std::unique_ptr<void, std::function<void( void* )>>(
            reinterpret_cast<void*>( 1 ),
            [&]( void* )
            {
                m_boardAdapter.SetRigidFlexFoldRatio( savedFold );
                if( m_appearancePanel )
                    m_appearancePanel->SyncRigidFlexFoldUi( savedFold, false );
                Redraw();
            } );

    wxProgressDialog prog( wxString::FromUTF8( "正在渲染 3D 弯折动画视频" ),
                           wxString::FromUTF8( "准备 OpenGL 帧渲染..." ),
                           totalFrames, this,
                           wxPD_APP_MODAL | wxPD_AUTO_HIDE | wxPD_CAN_ABORT | wxPD_REMAINING_TIME );

    bool cancelled = false;
    bool writeOk   = true;
    const TRACK_BALL baseCam = m_trackBallCamera;

    for( int f = 0; f < totalFrames; ++f )
    {
        const double u = ( totalFrames > 1 )
                                 ? static_cast<double>( f ) / static_cast<double>( totalFrames - 1 )
                                 : 1.0;

        double fold = 0.0;
        if( motionMode == 1 )
        {
            fold = easeInOutCubic( u );
        }
        else
        {
            // Ping-pong 0 -> 1 -> 0 with gentle hold at peak
            const double tri = ( u <= 0.5 ) ? ( u * 2.0 ) : ( ( 1.0 - u ) * 2.0 );
            fold = easeInOutCubic( tri );
        }

        m_boardAdapter.SetRigidFlexFoldRatio( fold );

        TRACK_BALL cam = baseCam;
        cam.SetCurWindowSize( outSz );
        if( motionMode == 2 )
        {
            cam.RotateZ( static_cast<float>( u * 2.0 * 3.14159265358979323846 ) );
            cam.Update();
        }

        wxImage img = captureScreenshotForCamera( cam, outSz );
        if( !img.IsOk() )
        {
            writeOk = false;
            errMsg  = "捕获 OpenGL 3D 渲染帧失败。";
            break;
        }
        if( img.HasAlpha() )
            img.ClearAlpha();

        if( !writer.WriteFrameRgb24( img.GetData(), img.GetWidth(), img.GetHeight(), &errMsg ) )
        {
            writeOk = false;
            break;
        }

        if( !prog.Update( f + 1, wxString::Format( wxString::FromUTF8( "正在编码第 %d / %d 帧（折叠度 %d%%）..." ),
                                                   f + 1, totalFrames, static_cast<int>( std::lround( fold * 100.0 ) ) ) ) )
        {
            cancelled = true;
            break;
        }
    }

    const bool finOk = writer.Finalize( &errMsg );

    if( cancelled )
    {
        std::error_code ec;
        std::filesystem::remove( outPath, ec );
        return;
    }

    if( !writeOk || !finOk )
    {
        wxMessageBox( wxString::FromUTF8( "导出弯折视频失败：\n" ) + wxString::FromUTF8( errMsg ),
                      wxString::FromUTF8( "导出弯折动画视频" ), wxOK | wxICON_ERROR, this );
        return;
    }

    wxMessageBox( wxString::Format( wxString::FromUTF8( "已成功导出 3D 弯折动画视频（共 %d 帧，%dx%d @ %dfps）：\n%s" ),
                                    writer.FrameCount(), writer.Width(), writer.Height(), fps,
                                    saveDlg.GetPath() ),
                  wxString::FromUTF8( "导出成功" ), wxOK | wxICON_INFORMATION, this );
}
