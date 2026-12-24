/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2015-2016 Mario Luzeiro <mrluzeiro@ua.pt>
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

#include <kicad_gl/kiglu.h> // Must be included first
#include <kicad_gl/gl_utils.h>
#include <kicad_gl/gl_context_mgr.h>

#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/tokenzr.h>
#include <lixteen_theme_bridge.h>

#include <algorithm>
#include <cmath>
#include <fmt/format.h>

#include "../common_ogl/ogl_utils.h"
#include "eda_3d_canvas.h"
#include <eda_3d_viewer_frame.h>
#include <3d_rendering/raytracing/render_3d_raytrace_gl.h>
#include <3d_rendering/raytracing/render_3d_raytrace_ram.h>
#include <lixteen_graphics_profile.h>
#include <wx/sysopt.h>
#include <3d_rendering/opengl/render_3d_opengl.h>
#include <3d_viewer_id.h>
#include <advanced_config.h>
#include <build_version.h>
#include <settings/color_settings.h>
#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_field.h>
#include <pcb_track.h>
#include <reporter.h>
#include <widgets/wx_infobar.h>
#include <core/profile.h>        // To use GetRunningMicroSecs or another profiling utility
#include <bitmaps.h>
#include <kiway_holder.h>
#include <kiway.h>
#include <macros.h>
#include <pgm_base.h>
#include <settings/settings_manager.h>
#include <tool/tool_dispatcher.h>
#include <string_utils.h>
#include <mail_type.h>
#include <kiway_mail.h>
#include <lixteen/contracts/cross_probe_contract.h>
#include <widgets/wx_busy_indicator.h>
#include <zone.h>
#include <algorithm>
#include <vector>


/**
 * Flag to enable 3D canvas debug tracing.
 *
 * Use "KI_TRACE_EDA_3D_CANVAS" to enable.
 *
 * @ingroup trace_env_vars
 */
const wxChar* EDA_3D_CANVAS::m_logTrace = wxT( "KI_TRACE_EDA_3D_CANVAS" );


// A custom event, used to call DoRePaint during an idle time
wxDEFINE_EVENT( wxEVT_REFRESH_CUSTOM_COMMAND, wxEvent );


BEGIN_EVENT_TABLE( EDA_3D_CANVAS, HIDPI_GL_3D_CANVAS )
    EVT_PAINT( EDA_3D_CANVAS::OnPaint )

    // mouse events
    EVT_LEFT_DOWN( EDA_3D_CANVAS::OnLeftDown )
    EVT_LEFT_UP( EDA_3D_CANVAS::OnLeftUp )
    EVT_MIDDLE_UP( EDA_3D_CANVAS::OnMiddleUp )
    EVT_MIDDLE_DOWN( EDA_3D_CANVAS::OnMiddleDown)
    EVT_RIGHT_DOWN( EDA_3D_CANVAS::OnRightDown )
    EVT_RIGHT_UP( EDA_3D_CANVAS::OnRightUp )
    EVT_MOUSEWHEEL( EDA_3D_CANVAS::OnMouseWheel )
    EVT_MOTION( EDA_3D_CANVAS::OnMouseMove )
    EVT_MOUSE_CAPTURE_LOST( EDA_3D_CANVAS::OnMouseCaptureLost )
    EVT_MAGNIFY( EDA_3D_CANVAS::OnMagnify )

    // touch gesture events
    EVT_GESTURE_ZOOM( wxID_ANY, EDA_3D_CANVAS::OnZoomGesture )
    EVT_GESTURE_PAN( wxID_ANY, EDA_3D_CANVAS::OnPanGesture )
    EVT_GESTURE_ROTATE( wxID_ANY, EDA_3D_CANVAS::OnRotateGesture )

    // other events
    EVT_ERASE_BACKGROUND( EDA_3D_CANVAS::OnEraseBackground )
    EVT_CUSTOM(wxEVT_REFRESH_CUSTOM_COMMAND, ID_CUSTOM_EVENT_1, EDA_3D_CANVAS::OnRefreshRequest )

    EVT_CLOSE( EDA_3D_CANVAS::OnCloseWindow )
    EVT_SIZE(  EDA_3D_CANVAS::OnResize )
END_EVENT_TABLE()


EDA_3D_CANVAS::EDA_3D_CANVAS( wxWindow* aParent, const wxGLAttributes& aGLAttribs,
                              BOARD_ADAPTER& aBoardAdapter, CAMERA& aCamera,
                              S3D_CACHE* a3DCachePointer ) :
    HIDPI_GL_3D_CANVAS( EDA_DRAW_PANEL_GAL::GetVcSettings(), aCamera, aParent, aGLAttribs,
                EDA_3D_CANVAS_ID, wxDefaultPosition,
                wxDefaultSize, wxFULL_REPAINT_ON_RESIZE ),
    m_editing_timeout_timer( this, wxID_HIGHEST + 1 ),
    m_redraw_trigger_timer( this, wxID_HIGHEST + 2 ),
    m_deferred_reload_timer( this, wxID_HIGHEST + 3 ),
    m_boardAdapter( aBoardAdapter )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::EDA_3D_CANVAS" ) );

    m_editing_timeout_timer.SetOwner( this );
    Connect( m_editing_timeout_timer.GetId(), wxEVT_TIMER,
             wxTimerEventHandler( EDA_3D_CANVAS::OnTimerTimeout_Editing ), nullptr, this );

    m_redraw_trigger_timer.SetOwner( this );
    Connect( m_redraw_trigger_timer.GetId(), wxEVT_TIMER,
             wxTimerEventHandler( EDA_3D_CANVAS::OnTimerTimeout_Redraw ), nullptr, this );

    m_deferred_reload_timer.SetOwner( this );
    Connect( m_deferred_reload_timer.GetId(), wxEVT_TIMER,
             wxTimerEventHandler( EDA_3D_CANVAS::OnTimerTimeout_DeferredReload ), nullptr, this );

    m_is_currently_painting.clear();

    m_3d_render_raytracing = new RENDER_3D_RAYTRACE_GL( this, m_boardAdapter, m_camera );
    m_3d_render_opengl = new RENDER_3D_OPENGL( this, m_boardAdapter, m_camera );

    wxASSERT( m_3d_render_raytracing != nullptr );
    wxASSERT( m_3d_render_opengl != nullptr );

    auto busy_indicator_factory =
            []()
            {
                return std::make_unique<WX_BUSY_INDICATOR>();
            };

    m_3d_render_raytracing->SetBusyIndicatorFactory( busy_indicator_factory );
    m_3d_render_opengl->SetBusyIndicatorFactory( busy_indicator_factory );

    // We always start with the opengl engine (raytracing is avoided due to very
    // long calculation time)
    m_3d_render = m_3d_render_opengl;

    m_boardAdapter.ReloadColorSettings();

    wxASSERT( a3DCachePointer != nullptr );
    m_boardAdapter.Set3dCacheManager( a3DCachePointer );

#if defined( __WXMSW__ )
    EnableTouchEvents( wxTOUCH_ZOOM_GESTURE | wxTOUCH_ROTATE_GESTURE | wxTOUCH_PAN_GESTURES );
#elif defined( __WXGTK__ )
    EnableTouchEvents( wxTOUCH_ZOOM_GESTURE | wxTOUCH_ROTATE_GESTURE );
#endif

    const wxEventType events[] =
    {
        // Binding both EVT_CHAR and EVT_CHAR_HOOK ensures that all key events,
        // especially special key like arrow keys, are handled by the GAL event dispatcher,
        // and not sent to GUI without filtering, because they have a default action (scroll)
        // that must not be called.
        wxEVT_LEFT_UP, wxEVT_LEFT_DOWN, wxEVT_LEFT_DCLICK,
        wxEVT_RIGHT_UP, wxEVT_RIGHT_DOWN, wxEVT_RIGHT_DCLICK,
        wxEVT_MIDDLE_UP, wxEVT_MIDDLE_DOWN, wxEVT_MIDDLE_DCLICK,
        wxEVT_MOTION, wxEVT_MOUSEWHEEL, wxEVT_CHAR, wxEVT_CHAR_HOOK,
        wxEVT_MAGNIFY,
        wxEVT_MENU_OPEN, wxEVT_MENU_CLOSE, wxEVT_MENU_HIGHLIGHT
    };

    for( wxEventType eventType : events )
        Connect( eventType, wxEventHandler( EDA_3D_CANVAS::OnEvent ), nullptr, m_eventDispatcher );
}


EDA_3D_CANVAS::~EDA_3D_CANVAS()
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::~EDA_3D_CANVAS" ) );

    delete m_accelerator3DShapes;
    m_accelerator3DShapes = nullptr;

    releaseOpenGL();
}


void EDA_3D_CANVAS::releaseOpenGL()
{
    if( m_cpuPreview )
    {
        m_3d_render = nullptr;
        m_cpuPreview.reset();
        m_cpuFrame = wxImage();
    }

    if( m_glRC )
    {
        GL_CONTEXT_MANAGER* gl_mgr = Pgm().GetGLContextManager();
        wxASSERT( gl_mgr );

        if( gl_mgr )
        {
            gl_mgr->LockCtx( m_glRC, this );

            delete m_3d_render_raytracing;
            m_3d_render_raytracing = nullptr;

            delete m_3d_render_opengl;
            m_3d_render_opengl = nullptr;

            // This is just a copy of a pointer, can safely be set to NULL.
            m_3d_render = nullptr;

            gl_mgr->UnlockCtx( m_glRC );
            gl_mgr->DestroyCtx( m_glRC );
        }

        m_glRC = nullptr;
    }
    else if( m_3d_render_opengl || m_3d_render_raytracing )
    {
        // Context creation itself failed. No GL objects were initialized.
        delete m_3d_render_raytracing;
        delete m_3d_render_opengl;
        m_3d_render_raytracing = nullptr;
        m_3d_render_opengl = nullptr;
        m_3d_render = nullptr;
    }
}


void EDA_3D_CANVAS::OnCloseWindow( wxCloseEvent& event )
{
    releaseOpenGL();

    event.Skip();
}


void EDA_3D_CANVAS::PauseIdleTimers()
{
    m_editing_timeout_timer.Stop();
    m_redraw_trigger_timer.Stop();
    m_deferred_reload_timer.Stop();
    m_mouse_is_moving = false;
    m_camera_is_moving = false;
}


void EDA_3D_CANVAS::DeferNextReloadForCleanFirstPaint()
{
    m_defer_initial_reload = true;
    m_deferred_reload_timer.Stop();
}


void EDA_3D_CANVAS::CancelDeferredReloadForImmediateRender()
{
    m_defer_initial_reload = false;
    m_deferred_reload_timer.Stop();
}


void EDA_3D_CANVAS::OnTimerTimeout_DeferredReload( wxTimerEvent& )
{
    if( !m_defer_initial_reload )
        return;

    m_defer_initial_reload = false;
    if( IsShownOnScreen() && !IsBeingDeleted() )
    {
        Refresh( false );
    }
}


void EDA_3D_CANVAS::paintDeferredLoadingBackdrop( wxDC& aDc )
{
    const wxSize sz = GetClientSize();
    if( sz.x <= 4 || sz.y <= 4 )
        return;

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    const wxColour            bg  = pal.dark ? wxColour( 26, 30, 38 ) : pal.surfaceBg;
    aDc.SetBrush( wxBrush( bg ) );
    aDc.SetPen( *wxTRANSPARENT_PEN );
    aDc.DrawRectangle( 0, 0, sz.x, sz.y );

    const wxString title = wxString::FromUTF8( "正在构建 3D 板卡几何与铜皮模型…" );
    const wxString sub   = wxString::FromUTF8( "大型多层板首次建模需要数秒，请稍候" );
    const wxFont   tf    = LixteenMakeUiFont( wxFONTWEIGHT_BOLD, 0.5 );
    const wxFont   sf    = LixteenMakeUiFont( wxFONTWEIGHT_NORMAL, -0.5 );

    aDc.SetFont( tf );
    int tw = 0, th = 0;
    aDc.GetTextExtent( title, &tw, &th );
    aDc.SetFont( sf );
    int sw = 0, sh = 0;
    aDc.GetTextExtent( sub, &sw, &sh );

    const int padX  = FromDIP( 22 );
    const int padY  = FromDIP( 14 );
    const int gapY  = FromDIP( 6 );
    const int cardW = std::min( sz.x - FromDIP( 24 ), std::max( tw, sw ) + padX * 2 );
    const int cardH = th + gapY + sh + padY * 2;
    const int cardX = ( sz.x - cardW ) / 2;
    const int cardY = ( sz.y - cardH ) / 2;

    if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::CreateFromUnknownDC( aDc ) ); gc )
    {
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( cardX, cardY, cardW, cardH, FromDIP( 10 ) );
    }

    aDc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
    aDc.SetFont( tf );
    aDc.SetTextForeground( pal.textPrimary );
    aDc.DrawText( title, cardX + ( cardW - tw ) / 2, cardY + padY );

    aDc.SetFont( sf );
    aDc.SetTextForeground( pal.textSecondary );
    aDc.DrawText( sub, cardX + ( cardW - sw ) / 2, cardY + padY + th + gapY );
}


void EDA_3D_CANVAS::ensureRaytracePickReady()
{
    if( !m_raytracePickDirty || !m_3d_render_raytracing || !m_boardAdapter.GetBoard() )
        return;

    m_3d_render_raytracing->Reload( nullptr, nullptr, true );
    m_raytracePickDirty = false;
}


void EDA_3D_CANVAS::SuspendRenderResources()
{
    m_editing_timeout_timer.Stop();
    m_redraw_trigger_timer.Stop();

    delete m_accelerator3DShapes;
    m_accelerator3DShapes = nullptr;
    m_currentRollOverItem = nullptr;

    releaseOpenGL();

    m_is_opengl_initialized           = false;
    m_render_raytracing_was_requested = false;
}


void EDA_3D_CANVAS::ResumeRenderResources( BOARD* aBoard, S3D_CACHE* aCachePointer )
{
    auto busy_indicator_factory =
            []()
            {
                return std::make_unique<WX_BUSY_INDICATOR>();
            };

    if( !m_3d_render_raytracing )
    {
        m_3d_render_raytracing = new RENDER_3D_RAYTRACE_GL( this, m_boardAdapter, m_camera );
        m_3d_render_raytracing->SetBusyIndicatorFactory( busy_indicator_factory );
    }

    if( !m_3d_render_opengl )
    {
        m_3d_render_opengl = new RENDER_3D_OPENGL( this, m_boardAdapter, m_camera );
        m_3d_render_opengl->SetBusyIndicatorFactory( busy_indicator_factory );
    }

    m_3d_render                       = m_3d_render_opengl;
    m_render_raytracing_was_requested = false;
    m_is_opengl_initialized           = false;
    if( m_boardAdapter.m_Cfg )
        m_boardAdapter.m_Cfg->m_Render.engine = RENDER_ENGINE::OPENGL;

    ReloadRequest( aBoard, aCachePointer );
}


void EDA_3D_CANVAS::OnResize( wxSizeEvent& event )
{
    Request_refresh();
}


bool  EDA_3D_CANVAS::initializeOpenGL()
{
    // A previous draw failure does not describe a newly bound GL context.
    m_is_opengl_version_supported = true;
    m_opengl_supports_raytracing = true;
    wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::initializeOpenGL" ) );

    SetOpenGLBackendInfo( GL_UTILS::DetectGLBackend( this ) );

    const int glVersion = gladLoaderLoadGL();

    if( glVersion == 0 )
    {
        wxLogMessage( wxT( "Failed to load OpenGL via loader" ) );

        return false;
    }
    else
    {
        wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::initializeOpenGL Using OpenGL version %s" ),
                    From_UTF8( (char*) glGetString( GL_VERSION ) ) );
    }

    const auto* vendor = reinterpret_cast<const char*>( glGetString( GL_VENDOR ) );
    const auto* renderer = reinterpret_cast<const char*>( glGetString( GL_RENDERER ) );
    const auto* versionText = reinterpret_cast<const char*>( glGetString( GL_VERSION ) );
    if( !vendor || !renderer || !versionText )
        return false;
    SetOpenGLInfo( vendor, renderer, versionText );
    LixteenReportOpenGLRenderer( vendor, renderer );

    wxString version = From_UTF8( (char *) glGetString( GL_VERSION ) );

    wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::%s OpenGL version string %s." ),
                __WXFUNCTION__, version );

    // Extract OpenGL version from string.  This method is used because prior to OpenGL 2,
    // getting the OpenGL major and minor version as integers didn't exist.
    wxString tmp;

    wxStringTokenizer tokenizer( version, " \t\r\n" );

    if( tokenizer.HasMoreTokens() )
    {
        long major = 0;
        long minor = 0;

        tmp = tokenizer.GetNextToken();

        tokenizer.SetString( tmp, wxString( wxT( "." ) ) );

        if( tokenizer.HasMoreTokens() )
            tokenizer.GetNextToken().ToLong( &major );

        if( tokenizer.HasMoreTokens() )
            tokenizer.GetNextToken().ToLong( &minor );

        if( major < 2 || ( ( major == 2 ) && ( minor < 1 ) ) )
        {
            wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::%s OpenGL ray tracing not supported." ),
                        __WXFUNCTION__ );

            if( GetParent() )
            {
                wxCommandEvent evt( wxEVT_MENU, ID_DISABLE_RAY_TRACING );
                GetParent()->ProcessWindowEvent( evt );
            }

            m_opengl_supports_raytracing = false;
        }

        if( ( major == 1 ) && ( minor < 5 ) )
        {
            wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::%s OpenGL not supported." ),
                        __WXFUNCTION__ );

            m_is_opengl_version_supported = false;
        }
    }

#if wxCHECK_VERSION( 3, 3, 3 )
    wxGLCanvas::SetSwapInterval( -1 );
#else
    GL_UTILS::SetSwapInterval( this, -1 );
#endif

    m_is_opengl_initialized = true;

    return true;
}


void EDA_3D_CANVAS::GetScreenshot( wxImage& aDstImage )
{
    if( m_cpuPreview )
    {
        aDstImage = m_cpuFrame.IsOk() ? m_cpuFrame.Copy() : wxImage();
        return;
    }

    wxSize sz = GetNativePixelSize();

    if( sz.x <= 0 || sz.y <= 0 )
        sz = GetClientSize();

    if( sz.x <= 0 || sz.y <= 0 )
        return;

    std::vector<unsigned char> rgbaBuffer( static_cast<size_t>( sz.x ) * static_cast<size_t>( sz.y ) * 4u, 0 );
    RenderToFrameBuffer( rgbaBuffer.data(), sz.x, sz.y );

    const SFVEC4F& bgTop = m_boardAdapter.m_BgColorTop;
    const SFVEC4F& bgBot = m_boardAdapter.m_BgColorBot;
    const bool     useFallbackBg = ( bgTop.a <= 0.001f && bgBot.a <= 0.001f
                                     && bgTop.r <= 0.001f && bgTop.g <= 0.001f && bgTop.b <= 0.001f
                                     && bgBot.r <= 0.001f && bgBot.g <= 0.001f && bgBot.b <= 0.001f );

    const size_t   pixelCount = static_cast<size_t>( sz.x ) * static_cast<size_t>( sz.y );
    unsigned char* rgbBuffer  = static_cast<unsigned char*>( malloc( pixelCount * 3 ) );

    if( !rgbBuffer )
        return;

    // glReadPixels returns bottom-to-top rows (y=0 bottom, y=sz.y-1 top) before Mirror(false).
    for( int y = 0; y < sz.y; ++y )
    {
        const double tTop = ( sz.y > 1 )
                              ? 1.0 - static_cast<double>( y ) / static_cast<double>( sz.y - 1 )
                              : 0.0;
        const double bgR  = useFallbackBg
                              ? ( 0.93 + ( 0.78 - 0.93 ) * tTop ) * 255.0
                              : ( static_cast<double>( bgTop.r )
                                  + ( static_cast<double>( bgBot.r ) - static_cast<double>( bgTop.r ) ) * tTop ) * 255.0;
        const double bgG  = useFallbackBg
                              ? ( 0.95 + ( 0.82 - 0.95 ) * tTop ) * 255.0
                              : ( static_cast<double>( bgTop.g )
                                  + ( static_cast<double>( bgBot.g ) - static_cast<double>( bgTop.g ) ) * tTop ) * 255.0;
        const double bgB  = useFallbackBg
                              ? ( 0.97 + ( 0.88 - 0.97 ) * tTop ) * 255.0
                              : ( static_cast<double>( bgTop.b )
                                  + ( static_cast<double>( bgBot.b ) - static_cast<double>( bgTop.b ) ) * tTop ) * 255.0;

        for( int x = 0; x < sz.x; ++x )
        {
            const size_t  idx = static_cast<size_t>( y ) * static_cast<size_t>( sz.x ) + static_cast<size_t>( x );
            const uint8_t aByte = rgbaBuffer[idx * 4 + 3];

            if( aByte == 255 || ( !useFallbackBg && aByte > 0 ) )
            {
                rgbBuffer[idx * 3 + 0] = rgbaBuffer[idx * 4 + 0];
                rgbBuffer[idx * 3 + 1] = rgbaBuffer[idx * 4 + 1];
                rgbBuffer[idx * 3 + 2] = rgbaBuffer[idx * 4 + 2];
            }
            else if( aByte == 0 )
            {
                rgbBuffer[idx * 3 + 0] = static_cast<unsigned char>( std::clamp( bgR, 0.0, 255.0 ) );
                rgbBuffer[idx * 3 + 1] = static_cast<unsigned char>( std::clamp( bgG, 0.0, 255.0 ) );
                rgbBuffer[idx * 3 + 2] = static_cast<unsigned char>( std::clamp( bgB, 0.0, 255.0 ) );
            }
            else
            {
                const double a = static_cast<double>( aByte ) / 255.0;
                rgbBuffer[idx * 3 + 0] = static_cast<unsigned char>(
                        std::clamp( rgbaBuffer[idx * 4 + 0] + bgR * ( 1.0 - a ), 0.0, 255.0 ) );
                rgbBuffer[idx * 3 + 1] = static_cast<unsigned char>(
                        std::clamp( rgbaBuffer[idx * 4 + 1] + bgG * ( 1.0 - a ), 0.0, 255.0 ) );
                rgbBuffer[idx * 3 + 2] = static_cast<unsigned char>(
                        std::clamp( rgbaBuffer[idx * 4 + 2] + bgB * ( 1.0 - a ), 0.0, 255.0 ) );
            }
        }
    }

    aDstImage.Create( sz.x, sz.y, false );
    aDstImage.SetData( rgbBuffer, sz.x, sz.y, false );
    aDstImage = aDstImage.Mirror( false );
}


void EDA_3D_CANVAS::ReloadRequest( BOARD* aBoard , S3D_CACHE* aCachePointer )
{
    if( aCachePointer != nullptr )
        m_boardAdapter.Set3dCacheManager( aCachePointer );

    if( aBoard != nullptr )
        m_boardAdapter.SetBoard( aBoard );

    m_boardAdapter.ReloadColorSettings();

    if( m_3d_render )
        m_3d_render->ReloadRequest();
}


void EDA_3D_CANVAS::RenderRaytracingRequest()
{
    if( m_cpuPreview )
    {
        Request_refresh();
        return;
    }
    m_3d_render = m_3d_render_raytracing;

    if( m_3d_render )
        m_3d_render->ReloadRequest();

    m_render_raytracing_was_requested = true;

    Request_refresh();
}


void EDA_3D_CANVAS::DisplayStatus()
{
    if( m_parentStatusBar )
    {
        wxString msg;

        msg.Printf( wxT( "dx %3.2f" ), m_camera.GetCameraPos().x );
        m_parentStatusBar->SetStatusText( msg, static_cast<int>( EDA_3D_VIEWER_STATUSBAR::X_POS ) );

        msg.Printf( wxT( "dy %3.2f" ), m_camera.GetCameraPos().y );
        m_parentStatusBar->SetStatusText( msg, static_cast<int>( EDA_3D_VIEWER_STATUSBAR::Y_POS ) );

        msg.Printf( wxT( "zoom %3.2f" ), 1 / m_camera.GetZoom() );
        m_parentStatusBar->SetStatusText( msg,
                                          static_cast<int>( EDA_3D_VIEWER_STATUSBAR::ZOOM_LEVEL ) );
    }
}


void EDA_3D_CANVAS::enableCpuPreview( const wxString& aReason )
{
    if( m_cpuPreview )
        return;

    m_cpuPreview = std::make_unique<RENDER_3D_RAYTRACE_RAM>( m_boardAdapter, m_camera );
    m_cpuPreview->ReloadRequest();
    m_3d_render = m_cpuPreview.get();
    m_render_raytracing_was_requested = false;
    m_defer_initial_reload = false;
    m_deferred_reload_timer.Stop();
    INFOBAR_REPORTER info( m_parentInfoBar );
    info.Report( aReason + wxString::FromUTF8( "，已切换到 CPU 三维预览。" ), RPT_SEVERITY_WARNING );
    info.Finalize();
    Refresh( false );
}


void EDA_3D_CANVAS::paintCpuPreview( wxDC& aDC )
{
    const wxSize size = GetNativePixelSize();
    if( !m_cpuPreview || !m_boardAdapter.GetBoard() || IsBeingDeleted()
        || size.x < 64 || size.y < 64 || m_is_currently_painting.test_and_set() )
        return;

    struct Guard
    {
        std::atomic_flag& flag;
        ~Guard() { flag.clear(); }
    } guard{ m_is_currently_painting };

    const bool resized = m_camera.SetCurWindowSize( size );
    if( m_camera_is_moving )
    {
        // Finish the requested pose once, instead of raytracing every tween.
        m_camera.Interpolate( 1.0f );
        m_camera_is_moving = false;
        m_render_pivot = false;
    }

    INFOBAR_REPORTER warnings( m_parentInfoBar );
    try
    {
        const bool pending = m_cpuPreview->IsReloadRequestPending();
        m_cpuPreview->SetCurWindowSize( size );
        const bool moving = m_mouse_is_moving || m_mouse_was_moved;
        const bool more = m_cpuPreview->Redraw( moving || resized || pending, nullptr, &warnings );
        if( pending )
        {
            if( auto* viewer = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
                viewer->MarkBoardSynced( m_boardAdapter.GetBoard() );
        }

        const wxSize pixels = m_cpuPreview->GetRealBufferSize();
        const auto* src = m_cpuPreview->GetBuffer();
        // Redraw() shades the final image in tiles. Keep presenting the last
        // complete interactive preview until every tile uses the new pose.
        if( src && pixels.x > 0 && pixels.y > 0 &&
            ( pending || moving || resized || !more || !m_cpuFrame.IsOk() ) )
        {
            m_cpuFrame.Create( pixels.x, pixels.y, false );
            for( int y = pixels.y - 1; y >= 0; --y )
            {
                auto* dst = m_cpuFrame.GetData() + static_cast<size_t>( y ) * pixels.x * 3;
                for( int x = 0; x < pixels.x; ++x, src += 4, dst += 3 )
                    std::copy_n( src, 3, dst );
            }

            if( pixels != GetClientSize() )
                m_cpuFrame.Rescale( GetClientSize().x, GetClientSize().y, wxIMAGE_QUALITY_NEAREST );
        }
        if( m_cpuFrame.IsOk() )
            aDC.DrawBitmap( wxBitmap( m_cpuFrame ), 0, 0, false );
        if( ( more || pending || resized ) && !moving )
            Request_refresh( false );
    }
    catch( const std::exception& error )
    {
        warnings.Report( wxString::FromUTF8( error.what() ), RPT_SEVERITY_ERROR );
    }
    warnings.Finalize();
}


void EDA_3D_CANVAS::OnPaint( wxPaintEvent& aEvent )
{
    if( m_cpuPreview )
    {
        wxPaintDC dc( this );
        paintCpuPreview( dc );
        return;
    }

    if( m_defer_initial_reload && m_3d_render && m_3d_render->IsReloadRequestPending() )
    {
        wxPaintDC dc( this );
        paintDeferredLoadingBackdrop( dc );
        if( m_parentStatusBar )
        {
            m_parentStatusBar->SetStatusText(
                    wxString::FromUTF8( "正在准备 3D 渲染场景..." ),
                    static_cast<int>( EDA_3D_VIEWER_STATUSBAR::ACTIVITY ) );
        }
        if( !m_deferred_reload_timer.IsRunning() )
        {
            m_deferred_reload_timer.StartOnce( 45 );
        }
        return;
    }

    // Please have a look at: https://lists.launchpad.net/kicad-developers/msg25149.html
    DoRePaint();
}


void EDA_3D_CANVAS::DoRePaint()
{
    if( m_cpuPreview )
    {
        Refresh( false );
        return;
    }
    if( m_is_currently_painting.test_and_set() )
        return;

    struct PaintFlagGuard
    {
        std::atomic_flag& flag;
        explicit PaintFlagGuard( std::atomic_flag& f ) noexcept : flag( f ) {}
        ~PaintFlagGuard() { flag.clear(); }
    } paintGuard{ m_is_currently_painting };

    // SwapBuffer requires the window to be shown before calling
    if( !IsShownOnScreen() || !m_3d_render || !m_3d_render_opengl )
    {
        wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::DoRePaint !IsShown or suspended" ) );
        return;
    }

    // Because the board to draw is referenced through the parent PCB frame,
    // check lifetime directly (not IsShownOnScreen on PCB_EDIT_FRAME, which is
    // hidden when the user switches to the Schematic tab in the workbench).
    EDA_3D_VIEWER_FRAME* viewerFrame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( wxGetTopLevelParent( this ) );

    if( !viewerFrame || viewerFrame->IsBeingDeleted() || !viewerFrame->Parent()
        || viewerFrame->Parent()->IsBeingDeleted() || !m_boardAdapter.GetBoard() )
    {
        return;
    }

    wxString            err_messages;
    INFOBAR_REPORTER    warningReporter( m_parentInfoBar );
    STATUSBAR_REPORTER  activityReporter( m_parentStatusBar, EDA_3D_VIEWER_STATUSBAR::ACTIVITY );
    int64_t             start_time = GetRunningMicroSecs();
    GL_CONTEXT_MANAGER* gl_mgr = Pgm().GetGLContextManager();

    if( !gl_mgr || wxSystemOptions::GetOptionInt( "lixteen.test.3d.noGL" ) )
    {
        enableCpuPreview( wxString::FromUTF8( "OpenGL 上下文不可用" ) );
        return;
    }

    // "Makes the OpenGL state that is represented by the OpenGL rendering
    //  context context current, i.e. it will be used by all subsequent OpenGL calls.
    //  This function may only be called when the window is shown on screen"

    // Explicitly create a new rendering context instance for this canvas.
    if( m_glRC == nullptr )
        m_glRC = gl_mgr->CreateCtx( this );

    // CreateCtx could and does fail per sentry crash events, lets be graceful
    if( m_glRC == nullptr )
    {
        enableCpuPreview( wxString::FromUTF8( "无法创建 OpenGL 上下文" ) );
        return;
    }

    gl_mgr->LockCtx( m_glRC, this );

    // Set the OpenGL viewport according to the client size of this canvas.
    // This is done here rather than in a wxSizeEvent handler because our
    // OpenGL rendering context (and thus viewport setting) is used with
    // multiple canvases: If we updated the viewport in the wxSizeEvent
    // handler, changing the size of one canvas causes a viewport setting that
    // is wrong when next another canvas is repainted.
    wxSize clientSize = GetNativePixelSize();

    const bool windows_size_changed = m_camera.SetCurWindowSize( clientSize );

    // Initialize openGL if need
    if( !m_is_opengl_initialized )
    {
        if( !initializeOpenGL() || !m_is_opengl_version_supported || !glBindBuffer )
        {
            gl_mgr->UnlockCtx( m_glRC );
            enableCpuPreview( wxString::FromUTF8( "当前 OpenGL 驱动缺少所需绘图功能" ) );
            return;
        }
    }

    // Don't attempt to ray trace if OpenGL doesn't support it.
    if( !m_opengl_supports_raytracing )
    {
        m_3d_render = m_3d_render_opengl;
        m_render_raytracing_was_requested = false;
        m_boardAdapter.m_Cfg->m_Render.engine = RENDER_ENGINE::OPENGL;
    }

    // Check if a raytracing was requested and need to switch to raytracing mode
    if( m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
    {
        const bool was_camera_changed = m_camera.ParametersChanged();

        // It reverts back to OpenGL mode if it was requested a raytracing
        // render of the current scene. AND the mouse / camera is moving
        if( ( m_mouse_is_moving || m_camera_is_moving || was_camera_changed
            || windows_size_changed )
          && m_render_raytracing_was_requested )
        {
            m_render_raytracing_was_requested = false;
            m_3d_render = m_3d_render_opengl;
        }
    }

    float curtime_delta_s = 0.0f;

    if( m_camera_is_moving )
    {
    const int64_t curtime_delta = GetRunningMicroSecs() - m_strtime_camera_movement;
    // Convert microseconds to seconds as float and apply speed multiplier
    curtime_delta_s = static_cast<float>( static_cast<double>( curtime_delta ) / 1e6 )
              * m_camera_moving_speed;
        m_camera.Interpolate( curtime_delta_s );

        if( curtime_delta_s > 1.0f )
        {
            m_render_pivot = false;
            m_camera_is_moving = false;
            m_mouse_was_moved = true;

            restart_editingTimeOut_Timer();
            DisplayStatus();
        }
        else
        {
            Request_refresh();
        }
    }

    // It will return true if the render request a new redraw
    bool requested_redraw = false;

    if( m_3d_render )
    {
        try
        {
            m_3d_render->SetCurWindowSize( clientSize );

            bool wasOpenGLReloadPending = false;

            if( m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL
                    && m_3d_render_opengl->IsReloadRequestPending() )
            {
                wasOpenGLReloadPending = true;
            }

            requested_redraw = m_3d_render->Redraw( m_mouse_was_moved || m_camera_is_moving,
                                                    &activityReporter, &warningReporter );

            if( wasOpenGLReloadPending )
            {
                m_raytracePickDirty = true;
                if( EDA_3D_VIEWER_FRAME* f3d = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
                    f3d->MarkBoardSynced( m_boardAdapter.GetBoard() );
            }
        }
        catch( const std::runtime_error& error )
        {
            gl_mgr->UnlockCtx( m_glRC );
            wxLogDebug( "3D draw failed: %s", wxString::FromUTF8( error.what() ) );
            enableCpuPreview( wxString::FromUTF8( "OpenGL 绘制失败" ) );
            return;
        }
    }

    if( m_render_pivot )
    {
        const float scale = glm::min( m_camera.GetZoom(), 1.0f );
        render_pivot( curtime_delta_s, scale );
    }

    // This will only be enabled by the 3d mouse plugin, so we can leave
    // it as a simple if statement
    if( m_render3dmousePivot )
    {
        const float scale = glm::min( m_camera.GetZoom(), 1.0f );
        render3dmousePivot( scale );
    }

    // "Swaps the double-buffer of this window, making the back-buffer the
    //  front-buffer and vice versa, so that the output of the previous OpenGL
    //  commands is displayed on the window."
    SwapBuffers();

    gl_mgr->UnlockCtx( m_glRC );

    // For small/medium boards, warm the raytrace pick BVH immediately AFTER SwapBuffers() so
    // the 3D scene is already visible on screen; for dense complex boards (> 150 footprints),
    // keep it lazy-on-click so opening/orbiting never freezes for seconds rebuilding CPU BVH.
    if( m_raytracePickDirty && m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
    {
        if( const BOARD* brd = m_boardAdapter.GetBoard(); brd && brd->Footprints().size() <= 150 )
            ensureRaytracePickReady();
    }

    if( m_mouse_was_moved || m_camera_is_moving )
    {
        // Calculation time in milliseconds
        const double calculation_time = (double)( GetRunningMicroSecs() - start_time ) / 1e3;

        activityReporter.Report( wxString::Format( _( "Last render time %.0f ms" ),
                                 calculation_time ) );
    }

    // This will reset the flag of camera parameters changed
    m_camera.ParametersChanged();

    warningReporter.Finalize();

    if( !err_messages.IsEmpty() )
        wxLogMessage( err_messages );

    if( ( !m_camera_is_moving ) && requested_redraw )
    {
        m_mouse_was_moved = false;
        Request_refresh( false );
    }

    static constexpr std::array<VIEW3D_TYPE, static_cast<int>( SPHERES_GIZMO::GizmoSphereSelection::Count )>
            viewTable = { VIEW3D_TYPE::VIEW3D_RIGHT, VIEW3D_TYPE::VIEW3D_LEFT, VIEW3D_TYPE::VIEW3D_BACK,
                          VIEW3D_TYPE::VIEW3D_FRONT, VIEW3D_TYPE::VIEW3D_TOP,  VIEW3D_TYPE::VIEW3D_BOTTOM };

    SPHERES_GIZMO::GizmoSphereSelection selectedGizmoSphere = m_3d_render_opengl->getSelectedGizmoSphere();
    int                                 index = static_cast<int>( selectedGizmoSphere );
    if( index >= 0 && index < static_cast<int>( viewTable.size() ) )
    {
        SetView3D( viewTable[index] );
    }

    m_3d_render_opengl->resetSelectedGizmoSphere();

    m_is_currently_painting.clear();
}


void EDA_3D_CANVAS::RenderToFrameBuffer( unsigned char* buffer, int width, int height )
{
    if( m_is_currently_painting.test_and_set() )
        return;

    struct PaintFlagGuard
    {
        std::atomic_flag& flag;
        explicit PaintFlagGuard( std::atomic_flag& f ) noexcept : flag( f ) {}
        ~PaintFlagGuard() { flag.clear(); }
    } paintGuard{ m_is_currently_painting };

    // Validate input parameters
    if( !buffer || width <= 0 || height <= 0 )
        return;

    if( m_cpuPreview )
    {
        // The RAM renderer has no OpenGL framebuffer. Render the requested
        // camera, never return a stale screenshot for multi-view export.
        std::fill_n( buffer, size_t( width ) * height * 4, 0 );
        if( width < 64 || height < 64 || !m_boardAdapter.GetBoard() || IsBeingDeleted() )
            return;
        m_camera.SetCurWindowSize( wxSize( width, height ) );
        m_cpuPreview->SetCurWindowSize( wxSize( width, height ) );
        m_cpuPreview->Redraw( true, nullptr, nullptr );
        while( m_cpuPreview->Redraw( false, nullptr, nullptr ) )
        {}
        const auto* src = m_cpuPreview->GetBuffer();
        const wxSize actual = m_cpuPreview->GetRealBufferSize();
        if( src && actual.x > 0 && actual.y > 0 )
        {
            for( int y = 0; y < height; ++y )
            {
                for( int x = 0; x < width; ++x )
                {
                    const size_t index = size_t( y * actual.y / height ) * actual.x
                                         + x * actual.x / width;
                    std::copy_n( src + index * 4, 4, buffer + ( size_t( y ) * width + x ) * 4 );
                }
            }
        }
        Refresh( false );
        return;
    }

    if( IsBeingDeleted() || !m_boardAdapter.GetBoard() )
        return;

    wxWindow* topWin = wxGetTopLevelParent( this );

    if( topWin && topWin->IsBeingDeleted() )
        return;

    if( EDA_3D_VIEWER_FRAME* viewerFrame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( topWin ) )
    {
        if( viewerFrame->Parent() && viewerFrame->Parent()->IsBeingDeleted() )
            return;
    }

    wxString            err_messages;
    int64_t             start_time = GetRunningMicroSecs();
    GL_CONTEXT_MANAGER* gl_mgr = Pgm().GetGLContextManager();

    if( !gl_mgr )
        return;

    // Create OpenGL context if needed
    if( m_glRC == nullptr )
        m_glRC = gl_mgr->CreateCtx( this );

    if( m_glRC == nullptr )
    {
        wxLogError( _( "OpenGL context creation error" ) );
        return;
    }

    gl_mgr->LockCtx( m_glRC, this );

    auto ctxUnlock = std::unique_ptr<void, std::function<void(void*)>>(
        reinterpret_cast<void*>(1),
        [&](void*) {
            gl_mgr->UnlockCtx( m_glRC );
        }
    );

    // Initialize GLAD / OpenGL before calling any GL 3.x / FBO functions on fresh canvases.
    if( !m_is_opengl_initialized )
    {
        if( !initializeOpenGL() )
        {
            wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::RenderToFrameBuffer OpenGL initialization failed." ) );
            return;
        }

        if( !m_is_opengl_version_supported )
        {
            wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::RenderToFrameBuffer OpenGL version not supported." ) );
        }
    }

    if( !m_is_opengl_version_supported )
    {
        std::fill_n( buffer, static_cast<size_t>( width ) * static_cast<size_t>( height ) * 4u, 0 );
        return;
    }

    // Set up framebuffer objects for off-screen rendering
    GLuint framebuffer = 0;
    GLuint colorTexture = 0;
    GLuint depthStencilBuffer = 0;
    GLint  oldFramebuffer = 0;
    GLint  oldReadBuffer = GL_BACK;
    GLint  oldPackAlignment = 4;
    GLint  oldViewport[4] = { 0, 0, 0, 0 };
    const wxSize prevCameraSize = GetNativePixelSize();

    // Save current state
    glGetIntegerv( GL_FRAMEBUFFER_BINDING, &oldFramebuffer );
    glGetIntegerv( GL_READ_BUFFER, &oldReadBuffer );
    glGetIntegerv( GL_PACK_ALIGNMENT, &oldPackAlignment );
    glGetIntegerv( GL_VIEWPORT, oldViewport );

    // Create and bind framebuffer
    glGenFramebuffers( 1, &framebuffer );
    glBindFramebuffer( GL_FRAMEBUFFER, framebuffer );

    // Create color texture attachment
    glGenTextures( 1, &colorTexture );
    glBindTexture( GL_TEXTURE_2D, colorTexture );
    glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
    glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
    glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture, 0 );

    // Create combined depth+stencil renderbuffer attachment.  The stencil buffer is required
    // because the OpenGL renderer uses stencil operations to cut holes in copper layers and
    // the board body (see OPENGL_RENDER_LIST::DrawCulled).
    glGenRenderbuffers( 1, &depthStencilBuffer );
    glBindRenderbuffer( GL_RENDERBUFFER, depthStencilBuffer );
    glRenderbufferStorage( GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height );
    glFramebufferRenderbuffer( GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                               depthStencilBuffer );

    auto resetState = std::unique_ptr<void, std::function<void(void*)>>(
        reinterpret_cast<void*>(1),
        [&](void*) {
            if( prevCameraSize.x > 0 && prevCameraSize.y > 0 )
            {
                m_camera.SetCurWindowSize( prevCameraSize );
                if( m_3d_render )
                    m_3d_render->SetCurWindowSize( prevCameraSize );
            }
            glPixelStorei( GL_PACK_ALIGNMENT, oldPackAlignment );
            glBindFramebuffer( GL_FRAMEBUFFER, oldFramebuffer );
            glReadBuffer( oldReadBuffer );
            glViewport( oldViewport[0], oldViewport[1], oldViewport[2], oldViewport[3] );
            glDeleteFramebuffers( 1, &framebuffer );
            glDeleteTextures( 1, &colorTexture );
            glDeleteRenderbuffers( 1, &depthStencilBuffer );
        }
    );

    // Check framebuffer completeness
    GLenum framebufferStatus = glCheckFramebufferStatus( GL_FRAMEBUFFER );

    if( framebufferStatus != GL_FRAMEBUFFER_COMPLETE )
    {
        wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::RenderToFrameBuffer Framebuffer incomplete: 0x%04X" ),
                    framebufferStatus );

        return;
    }

    // Set viewport for off-screen rendering
    glViewport( 0, 0, width, height );
    glDrawBuffer( GL_COLOR_ATTACHMENT0 );
    glReadBuffer( GL_COLOR_ATTACHMENT0 );

    // Set window size for camera and rendering
    wxSize     clientSize( width, height );
    const bool windows_size_changed = m_camera.SetCurWindowSize( clientSize );

    // Handle raytracing/OpenGL renderer selection
    if( !m_3d_render )
        m_3d_render = m_3d_render_opengl;

    if( !m_opengl_supports_raytracing )
    {
        m_3d_render = m_3d_render_opengl;
        m_render_raytracing_was_requested = false;
        if( m_boardAdapter.m_Cfg )
            m_boardAdapter.m_Cfg->m_Render.engine = RENDER_ENGINE::OPENGL;
    }

    if( m_boardAdapter.m_Cfg && m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
    {
        const bool was_camera_changed = m_camera.ParametersChanged();

        if( ( m_mouse_is_moving || m_camera_is_moving || was_camera_changed || windows_size_changed )
            && m_render_raytracing_was_requested )
        {
            m_render_raytracing_was_requested = false;
            m_3d_render = m_3d_render_opengl;
        }
    }

    // Handle camera animation (simplified for off-screen rendering)
    float curtime_delta_s = 0.0f;
    if( m_camera_is_moving )
    {
        const int64_t curtime_delta = GetRunningMicroSecs() - m_strtime_camera_movement;
        curtime_delta_s = static_cast<float>( static_cast<double>( curtime_delta ) / 1e6 )
                          * m_camera_moving_speed;
        m_camera.Interpolate( curtime_delta_s );

        if( curtime_delta_s > 1.0f )
        {
            m_render_pivot = false;
            m_camera_is_moving = false;
            m_mouse_was_moved = true;
        }
    }

    // Perform the actual rendering
    bool requested_redraw = false;
    if( m_3d_render )
    {
        try
        {
            m_3d_render->SetCurWindowSize( clientSize );

            bool reloadRaytracingForCalculations = false;
            if( m_boardAdapter.m_Cfg
                && m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL
                && m_3d_render_opengl->IsReloadRequestPending() )
            {
                reloadRaytracingForCalculations = true;
            }

            // Redraw (ensure reload-triggered FBO changes stay bound to our offscreen target).
            glBindFramebuffer( GL_FRAMEBUFFER, framebuffer );
            glDrawBuffer( GL_COLOR_ATTACHMENT0 );
            glViewport( 0, 0, width, height );
            requested_redraw = m_3d_render->Redraw( false, nullptr, nullptr );

            if( m_3d_render == m_3d_render_raytracing )
            {
                for( int pass = 0; requested_redraw && pass < 32; ++pass )
                {
                    glBindFramebuffer( GL_FRAMEBUFFER, framebuffer );
                    glDrawBuffer( GL_COLOR_ATTACHMENT0 );
                    glViewport( 0, 0, width, height );
                    requested_redraw = m_3d_render->Redraw( false, nullptr, nullptr );
                }
            }
            else if( requested_redraw )
            {
                glBindFramebuffer( GL_FRAMEBUFFER, framebuffer );
                glDrawBuffer( GL_COLOR_ATTACHMENT0 );
                glViewport( 0, 0, width, height );
                m_3d_render->Redraw( false, nullptr, nullptr );
            }

            if( reloadRaytracingForCalculations && m_3d_render_raytracing )
                m_3d_render_raytracing->Reload( nullptr, nullptr, true );
        }
        catch( const std::runtime_error& error )
        {
            wxLogDebug( "Offscreen rendering failed: %s", wxString::FromUTF8( error.what() ) );
            m_is_opengl_initialized = false;
            return;
        }
    }

    // Read pixels from our offscreen color attachment cleanly.
    glBindFramebuffer( GL_FRAMEBUFFER, framebuffer );
    glReadBuffer( GL_COLOR_ATTACHMENT0 );
    glPixelStorei( GL_PACK_ALIGNMENT, 1 );
    glFlush();
    glFinish();
    glReadPixels( 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, buffer );

    // Check for OpenGL errors
    GLenum error = glGetError();
    if( error != GL_NO_ERROR )
    {
        wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::RenderToFrameBuffer OpenGL error: 0x%04X" ), error );
        err_messages += wxString::Format( _( "OpenGL error during off-screen rendering: 0x%04X\n" ), error );
    }

    // Reset camera parameters changed flag
    m_camera.ParametersChanged();

    if( !err_messages.IsEmpty() )
        wxLogMessage( err_messages );
}


void EDA_3D_CANVAS::SetEventDispatcher( TOOL_DISPATCHER* aEventDispatcher )
{
    m_eventDispatcher = aEventDispatcher;
}


void EDA_3D_CANVAS::OnEvent( wxEvent& aEvent )
{
    if( !m_eventDispatcher )
        aEvent.Skip();
    else
        m_eventDispatcher->DispatchWxEvent( aEvent );

    Refresh();
}


void EDA_3D_CANVAS::OnEraseBackground( wxEraseEvent& event )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::OnEraseBackground" ) );
    // Do nothing, to avoid flashing.
}


void EDA_3D_CANVAS::OnMouseWheel( wxMouseEvent& event )
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_CANVAS::OnMouseWheel" ) );

    OnMouseWheelCamera( event, m_boardAdapter.m_MousewheelPanning );

    if( m_mouse_was_moved )
    {
        DisplayStatus();
        Request_refresh();
        restart_editingTimeOut_Timer();
    }
}


void EDA_3D_CANVAS::OnMagnify( wxMouseEvent& event )
{
    SetFocus();

    if( m_camera_is_moving )
        return;

    const float rawMag = static_cast<float>( event.GetMagnification() );

    if( !std::isfinite( rawMag ) )
        return;

    //m_is_moving_mouse = true;
    restart_editingTimeOut_Timer();

    const float magnification = std::clamp( rawMag + 1.0f, 0.5f, 2.0f );

    m_camera.Zoom( magnification );

    DisplayStatus();
    Request_refresh();
}


void EDA_3D_CANVAS::OnZoomGesture( wxZoomGestureEvent& aEvent )
{
    SetFocus();

    const double rawZoom = aEvent.GetZoomFactor();

    if( !std::isfinite( rawZoom ) || rawZoom <= 0.01 )
        return;

    if( aEvent.IsGestureStart() || !std::isfinite( m_gestureLastZoomFactor )
        || m_gestureLastZoomFactor <= 0.01 )
    {
        m_gestureLastZoomFactor = rawZoom;
        m_camera.SetCurMousePosition( aEvent.GetPosition() );
    }

    if( m_camera_is_moving )
        return;

    restart_editingTimeOut_Timer();

    m_camera.Pan( aEvent.GetPosition() );
    m_camera.SetCurMousePosition( aEvent.GetPosition() );

    const float step = std::clamp( static_cast<float>( rawZoom / m_gestureLastZoomFactor ), 0.7f, 1.45f );
    m_camera.Zoom( step );

    m_gestureLastZoomFactor = rawZoom;

    DisplayStatus();
    Request_refresh();
}


void EDA_3D_CANVAS::OnPanGesture( wxPanGestureEvent& aEvent )
{
    SetFocus();

    if( aEvent.IsGestureStart() )
        m_camera.SetCurMousePosition( aEvent.GetPosition() );

    if( m_camera_is_moving )
        return;

    m_camera.Pan( aEvent.GetPosition() );
    m_camera.SetCurMousePosition( aEvent.GetPosition() );

    DisplayStatus();
    Request_refresh();
}


void EDA_3D_CANVAS::OnRotateGesture( wxRotateGestureEvent& aEvent )
{
    SetFocus();

    if( aEvent.IsGestureStart() )
    {
        m_gestureLastAngle = 0;
        m_camera.SetCurMousePosition( aEvent.GetPosition() );

        // We don't want to process the first angle
        return;
    }

    if( m_camera_is_moving )
        return;

    m_camera.RotateScreen( static_cast<float>( m_gestureLastAngle - aEvent.GetRotationAngle() ) );
    m_gestureLastAngle = aEvent.GetRotationAngle();

    DisplayStatus();
    Request_refresh();
}


void EDA_3D_CANVAS::OnMouseMove( wxMouseEvent& event )
{
    if( m_3d_render && m_3d_render->IsReloadRequestPending() )
        return; // Prevents using invalid m_3d_render_raytracing data

    if( m_camera_is_moving )
        return;

    if( m_boardAdapter.IsMeasureModeActive() && m_boardAdapter.HasMeasureStart()
        && !m_boardAdapter.IsMeasureLocked()
        && !event.LeftIsDown() && !event.MiddleIsDown() && !event.RightIsDown() )
    {
        SFVEC3F pt3d;
        double  xmm = 0.0, ymm = 0.0, zmm = 0.0;
        if( pick3DMeasurePoint( pt3d, xmm, ymm, zmm ) )
        {
            m_boardAdapter.UpdateMeasureEnd( pt3d, xmm, ymm, zmm, false );
            if( EDA_3D_VIEWER_FRAME* frame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
                frame->Update3DNavBar();
            Request_refresh( false );
        }
    }

    if( m_leftPressed && event.LeftIsDown() )
    {
        if( !m_leftDragActive )
        {
            const wxPoint delta = event.GetPosition() - m_leftDownPos;
            if( std::abs( delta.x ) > 3 || std::abs( delta.y ) > 3 )
            {
                m_leftDragActive = true;
                SetCursor( wxCursor( event.ShiftDown() ? wxCURSOR_SIZING : wxCURSOR_HAND ) );
            }
            else
            {
                // Still within click deadzone: keep camera anchor synced without jittering view
                m_camera.SetCurMousePosition( GetNativePosition( event.GetPosition() ) );
                return;
            }
        }
    }

    OnMouseMoveCamera( event );

    if( m_mouse_was_moved )
    {
        DisplayStatus();
        Request_refresh();
        // *Do not* reactivate the timer here during the mouse move command:
        // OnMiddleUp() will do it at the end of mouse drag/move command
    }

    if( !event.Dragging() && m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL
        && !m_raytracePickDirty )
    {
        STATUSBAR_REPORTER reporter( m_parentStatusBar, EDA_3D_VIEWER_STATUSBAR::HOVERED_ITEM );
        RAY                mouseRay = getRayAtCurrentMousePosition();
        BOARD_ITEM*        rollOverItem = m_3d_render_raytracing->IntersectBoardItem( mouseRay );

        auto printNetInfo =
                []( BOARD_CONNECTED_ITEM* aItem )
                {
                    return wxString::Format( _( "Net %s\tNet class %s" ), aItem->GetNet()->GetNetname(),
                                             aItem->GetNet()->GetNetClass()->GetHumanReadableName() );
                };

        if( rollOverItem )
        {
            wxString msg;

            if( rollOverItem != m_currentRollOverItem )
            {
                m_3d_render_opengl->SetCurrentRollOverItem( rollOverItem );
                m_currentRollOverItem = rollOverItem;

                Request_refresh();
            }

            switch( rollOverItem->Type() )
            {
            case PCB_PAD_T:
            {
                PAD* pad = static_cast<PAD*>( rollOverItem );

                if( !pad->GetNumber().IsEmpty() )
                    msg += wxString::Format( _( "Pad %s\t" ), pad->GetNumber() );

                if( pad->IsOnCopperLayer() )
                    msg += printNetInfo( pad );

                break;
            }

            case PCB_FOOTPRINT_T:
            {
                FOOTPRINT* footprint = static_cast<FOOTPRINT*>( rollOverItem );
                msg += footprint->GetReference() + wxT( "  " ) + footprint->GetValue();
                break;
            }

            case PCB_TRACE_T:
            case PCB_VIA_T:
            case PCB_ARC_T:
            {
                PCB_TRACK* track = static_cast<PCB_TRACK*>( rollOverItem );
                msg += printNetInfo( track );
                break;
            }

            case PCB_ZONE_T:
            {
                ZONE* zone = static_cast<ZONE*>( rollOverItem );

                if( !zone->GetZoneName().IsEmpty() )
                {
                    if( zone->GetIsRuleArea() )
                        msg += wxString::Format( _( "Rule area %s\t" ), zone->GetZoneName() );
                    else
                        msg += wxString::Format( _( "Zone %s\t" ), zone->GetZoneName() );
                }

                if( zone->IsOnCopperLayer() )
                    msg += printNetInfo( zone );

                break;
            }

            default:
                break;
            }

            reporter.Report( msg );
        }
        else
        {
            if( m_currentRollOverItem
                    && m_boardAdapter.m_Cfg->m_Render.engine == RENDER_ENGINE::OPENGL )
            {
                m_3d_render_opengl->SetCurrentRollOverItem( nullptr );
                Request_refresh();

                reporter.Report( wxEmptyString );
            }

            m_currentRollOverItem = nullptr;
        }
    }
}


void EDA_3D_CANVAS::OnLeftDown( wxMouseEvent& event )
{
    SetFocus();
    stop_editingTimeOut_Timer();

    // Immediately yield camera control to user's left-drag free-orbit even if a preset
    // transition animation was still settling.
    m_camera_is_moving = false;
    m_leftPressed      = true;
    m_leftDragActive   = false;
    m_leftDownPos      = event.GetPosition();

    if( !HasCapture() )
        CaptureMouse();

    // Ensure m_camera.m_lastPosition (current mouse position) is up to date for
    // future free-orbit drag events.
    m_camera.SetCurWindowSize( GetNativePixelSize() );
    m_camera.SetCurMousePosition( GetNativePosition( event.GetPosition() ) );

    // Selection/deselection is handled on button release in OnLeftUp, so a click-drag
    // used to freely rotate the 3D view does not change the current selection.
}


void EDA_3D_CANVAS::OnLeftUp( wxMouseEvent& event )
{
    const bool wasRotating = m_leftDragActive || m_mouse_is_moving;
    m_leftPressed    = false;
    m_leftDragActive = false;

    if( HasCapture() )
        ReleaseMouse();

    SetCursor( wxNullCursor );

    if( m_camera_is_moving )
        return;

    if( m_mouse_is_moving )
    {
        m_mouse_is_moving = false;
        restart_editingTimeOut_Timer();
    }

    bool gizmoClicked = false;

    if( !wasRotating )
    {
        wxSize logicalSize = GetClientSize();
        int    logicalW = logicalSize.GetWidth();
        int    logicalH = logicalSize.GetHeight();

        int gizmo_x = 0, gizmo_y = 0, gizmo_width = 0, gizmo_height = 0;
        std::tie( gizmo_x, gizmo_y, gizmo_width, gizmo_height ) = m_3d_render_opengl->getGizmoViewport();

        float scaleX = static_cast<float>( static_cast<double>( gizmo_width ) / static_cast<double>( logicalW ) );
        float scaleY = static_cast<float>( static_cast<double>( gizmo_height ) / static_cast<double>( logicalH ) );

        int scaledMouseX = static_cast<int>( static_cast<float>( event.GetX() ) * scaleX );
        int scaledMouseY = static_cast<int>( static_cast<float>( logicalH - event.GetY() ) * scaleY );

        m_3d_render_opengl->handleGizmoMouseInput( scaledMouseX, scaledMouseY );
        m_3d_render_opengl->updateGizmoSelection( m_camera.GetRotationMatrix() );

        gizmoClicked = m_3d_render_opengl->getSelectedGizmoSphere() != SPHERES_GIZMO::GizmoSphereSelection::None;
    }

    if( !wasRotating && !gizmoClicked && m_boardAdapter.IsMeasureModeActive() )
    {
        SFVEC3F pt3d;
        double  xmm = 0.0, ymm = 0.0, zmm = 0.0;
        if( pick3DMeasurePoint( pt3d, xmm, ymm, zmm ) )
        {
            if( !m_boardAdapter.HasMeasureStart() || m_boardAdapter.IsMeasureLocked() )
                m_boardAdapter.SetMeasureStart( pt3d, xmm, ymm, zmm );
            else
                m_boardAdapter.UpdateMeasureEnd( pt3d, xmm, ymm, zmm, true );

            if( EDA_3D_VIEWER_FRAME* frame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
                frame->Update3DNavBar();
        }

        Refresh();
        return;
    }

    // A plain click that missed the orientation gizmo: cross-probe the clicked footprint,
    // pad, or copper trace/via/zone to BOTH Schematic & 2D PCB, or clear highlight on empty space.
    if( !wasRotating && !gizmoClicked && m_3d_render_raytracing != nullptr )
    {
        ensureRaytracePickReady();
        RAY                   mouseRay = getRayAtCurrentMousePosition();
        BOARD_ITEM*           intersectedBoardItem = m_3d_render_raytracing->IntersectBoardItem( mouseRay );
        FOOTPRINT*            footprint = nullptr;
        PAD*                  hitPad    = nullptr;
        BOARD_CONNECTED_ITEM* hitNetObj = nullptr;

        if( intersectedBoardItem )
        {
            switch( intersectedBoardItem->Type() )
            {
            case PCB_FOOTPRINT_T:
                footprint = static_cast<FOOTPRINT*>( intersectedBoardItem );
                break;

            case PCB_PAD_T:
                hitPad    = static_cast<PAD*>( intersectedBoardItem );
                footprint = hitPad->GetParentFootprint();
                break;

            case PCB_FIELD_T:
                footprint = static_cast<PCB_FIELD*>( intersectedBoardItem )->GetParentFootprint();
                break;

            case PCB_TRACE_T:
            case PCB_ARC_T:
            case PCB_VIA_T:
            case PCB_ZONE_T:
                hitNetObj = dynamic_cast<BOARD_CONNECTED_ITEM*>( intersectedBoardItem );
                break;

            default:
                break;
            }
        }

        // Send cross-probe selection/net mail to both 2D PCB and Schematic, and mirror highlight in 3D
        if( EDA_3D_VIEWER_FRAME* frame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
        {
            if( footprint )
            {
                const wxString fpRef = footprint->GetReference();
                std::vector<wxString> refs;
                std::vector<int>      netCodes;
                if( !fpRef.IsEmpty() )
                    refs.push_back( fpRef );
                if( hitPad && hitPad->GetNetCode() > 0 )
                    netCodes.push_back( hitPad->GetNetCode() );

                frame->SyncCrossProbeHighlight( refs, netCodes, footprint->IsFlipped(),
                                                wxEmptyString, false );

                lixteen::contracts::CrossProbeSelectToken tok;
                tok.ref = std::string( TO_UTF8( fpRef ) );
                if( hitPad )
                {
                    tok.kind       = lixteen::contracts::CrossProbeTargetKind::Pad;
                    tok.pin_or_pad = std::string( TO_UTF8( hitPad->GetNumber() ) );
                }
                else
                {
                    tok.kind = lixteen::contracts::CrossProbeTargetKind::Footprint;
                }

                lixteen::contracts::CrossProbeSelectMessage pcbMsg;
                pcbMsg.force_focus = false;
                pcbMsg.tokens.push_back( tok );
                lixteen::contracts::CrossProbeSelectMessage schMsg;
                schMsg.force_focus = true;
                schMsg.tokens.push_back( std::move( tok ) );

                std::string pcbCmd = lixteen::contracts::EncodeSelectMail( pcbMsg );
                std::string schCmd = lixteen::contracts::EncodeSelectMail( schMsg );
                frame->Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_SELECTION, pcbCmd, frame );
                frame->Kiway().ExpressMail( FRAME_SCH, MAIL_SELECTION, schCmd, frame );
            }
            else if( hitNetObj && hitNetObj->GetNetCode() > 0 )
            {
                const int      nc      = hitNetObj->GetNetCode();
                const wxString netName = hitNetObj->GetNetname();
                const bool     isBot   = ( hitNetObj->GetLayer() == B_Cu );
                frame->SyncCrossProbeHighlight( {}, { nc }, isBot, wxEmptyString, false );

                if( !netName.IsEmpty() )
                {
                    std::string netCmdPcb = lixteen::contracts::EncodeNetMail( TO_UTF8( netName ) );
                    std::string netCmdSch = netCmdPcb;
                    frame->Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_CROSS_PROBE, netCmdPcb, frame );
                    frame->Kiway().ExpressMail( FRAME_SCH, MAIL_CROSS_PROBE, netCmdSch, frame );
                }
            }
            else
            {
                frame->ClearCrossProbeHighlight();
                lixteen::contracts::CrossProbeSelectMessage clearMsg;
                clearMsg.force_focus = false;
                std::string clearPcb = lixteen::contracts::EncodeSelectMail( clearMsg );
                std::string clearSch = clearPcb;
                frame->Kiway().ExpressMail( FRAME_PCB_EDITOR, MAIL_SELECTION, clearPcb, frame );
                frame->Kiway().ExpressMail( FRAME_SCH, MAIL_SELECTION, clearSch, frame );
            }
        }
    }

    Refresh();
}


void EDA_3D_CANVAS::OnRightDown( wxMouseEvent& event )
{
    SetFocus();
    stop_editingTimeOut_Timer();
    m_camera_is_moving = false;

    if( !HasCapture() )
        CaptureMouse();

    // Ensure m_camera.m_lastPosition is up to date for future drag events.
    OnMouseMoveCamera( event );
}


void EDA_3D_CANVAS::OnRightUp( wxMouseEvent& event )
{
    if( HasCapture() )
        ReleaseMouse();

    if( m_camera_is_moving )
        return;

    if( m_mouse_is_moving )
    {
        m_mouse_is_moving = false;
        restart_editingTimeOut_Timer();
    }
    else if( m_boardAdapter.IsMeasureModeActive() && m_boardAdapter.HasMeasureStart() )
    {
        ClearMeasure3D();
    }
}


void EDA_3D_CANVAS::OnMiddleDown( wxMouseEvent& event )
{
    SetFocus();
    stop_editingTimeOut_Timer();
    m_camera_is_moving = false;

    if( !HasCapture() )
        CaptureMouse();

    m_camera.SetCurWindowSize( GetNativePixelSize() );
    m_camera.SetCurMousePosition( GetNativePosition( event.GetPosition() ) );
}


void EDA_3D_CANVAS::OnMiddleUp( wxMouseEvent& event )
{
    if( HasCapture() )
        ReleaseMouse();

    if( m_camera_is_moving )
        return;

    if( m_mouse_is_moving )
    {
        m_mouse_is_moving = false;
        restart_editingTimeOut_Timer();
    }
    else
    {
        move_pivot_based_on_cur_mouse_position();
    }
}


void EDA_3D_CANVAS::OnMouseCaptureLost( wxMouseCaptureLostEvent& )
{
    m_leftPressed     = false;
    m_leftDragActive  = false;
    m_mouse_is_moving = false;
    SetCursor( wxNullCursor );
}


void EDA_3D_CANVAS::OnTimerTimeout_Editing( wxTimerEvent& aEvent )
{
    if( aEvent.GetId() != m_editing_timeout_timer.GetId() )
    {
        aEvent.Skip();
        return;
    }

    m_mouse_is_moving = false;
    m_mouse_was_moved = false;

    Request_refresh();
}


void EDA_3D_CANVAS::stop_editingTimeOut_Timer()
{
    m_editing_timeout_timer.Stop();
}


void EDA_3D_CANVAS::restart_editingTimeOut_Timer()
{
    if( m_3d_render )
        m_editing_timeout_timer.Start( m_3d_render->GetWaitForEditingTimeOut(), wxTIMER_ONE_SHOT );
}


void EDA_3D_CANVAS::OnTimerTimeout_Redraw( wxTimerEvent& aEvent )
{
    if( aEvent.GetId() != m_redraw_trigger_timer.GetId() )
    {
        aEvent.Skip();
        return;
    }

    Request_refresh( true );
}


void EDA_3D_CANVAS::OnRefreshRequest( wxEvent& aEvent )
{
    Refresh();
}


void EDA_3D_CANVAS::Request_refresh( bool aRedrawImmediately )
{
    if( aRedrawImmediately )
    {
        // Just calling Refresh() does not work always
        // Using an event to call DoRepaint ensure the repaint code will be executed,
        // and PostEvent will take priority to other events like mouse movements, keys, etc.
        // and is executed during the next idle time
        wxCommandEvent redrawEvent( wxEVT_REFRESH_CUSTOM_COMMAND, ID_CUSTOM_EVENT_1 );
        wxPostEvent( this, redrawEvent );
    }
    else
    {
        // Schedule a timed redraw
        m_redraw_trigger_timer.Start( 10 , wxTIMER_ONE_SHOT );
    }
}


void EDA_3D_CANVAS::request_start_moving_camera( float aMovingSpeed, bool aRenderPivot )
{
    wxASSERT( aMovingSpeed > FLT_EPSILON );

    // Fast forward the animation if the animation is disabled
    if( !m_animation_enabled )
    {
        m_camera.Interpolate( 1.0f );
        DisplayStatus();
        Request_refresh();
        return;
    }

    // Map speed multiplier option to actual multiplier value
    // [1,2,3,4,5] -> [0.25, 0.5, 1, 2, 4]
    aMovingSpeed *= static_cast<float>( ( 1 << m_moving_speed_multiplier ) ) / 8.0f;

    m_render_pivot = aRenderPivot;
    m_camera_moving_speed = aMovingSpeed;

    stop_editingTimeOut_Timer();

    DisplayStatus();
    Request_refresh();

    m_camera_is_moving = true;

    m_strtime_camera_movement = GetRunningMicroSecs();
}


void EDA_3D_CANVAS::move_pivot_based_on_cur_mouse_position()
{
    RAY mouseRay = getRayAtCurrentMousePosition();

    float hit_t = 0.0f;

    // Test it with the board bounding box
    if( m_boardAdapter.GetBBox().Intersect( mouseRay, &hit_t ) )
    {
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();
        m_camera.SetLookAtPos_T1( mouseRay.at( hit_t ) );
        m_camera.ResetXYpos_T1();

        request_start_moving_camera();
    }
}


void EDA_3D_CANVAS::ShowIsometricView()
{
    // A pending top/bottom animation must not overwrite the preset on the
    // next paint. No mesh reload is needed for a change to the camera alone.
    m_camera_is_moving = false;
    m_render_pivot = false;
    m_camera.Reset();
    m_camera.RotateX( -0.66f );
    m_camera.RotateZ( 0.40f );
    m_camera.Update();
    m_camera.SetT0_and_T1_current_T();
    DisplayStatus();
    Request_refresh( true );
}


bool EDA_3D_CANVAS::SetView3D( VIEW3D_TYPE aRequestedView )
{
    if( m_camera_is_moving && ( aRequestedView == VIEW3D_TYPE::VIEW3D_TOP
            || aRequestedView == VIEW3D_TYPE::VIEW3D_BOTTOM
            || aRequestedView == VIEW3D_TYPE::VIEW3D_FRONT
            || aRequestedView == VIEW3D_TYPE::VIEW3D_BACK
            || aRequestedView == VIEW3D_TYPE::VIEW3D_LEFT
            || aRequestedView == VIEW3D_TYPE::VIEW3D_RIGHT ) )
        m_camera_is_moving = false;
    if( m_camera_is_moving )
        return false;

    const float delta_move = m_delta_move_step_factor * m_camera.GetZoom();
    const float arrow_moving_time_speed = 8.0f;

    switch( aRequestedView )
    {
    case VIEW3D_TYPE::VIEW3D_PIVOT_CENTER:
        move_pivot_based_on_cur_mouse_position();
        return true;

    case VIEW3D_TYPE::VIEW3D_PAN_LEFT:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::LINEAR );
        m_camera.SetT0_and_T1_current_T();
        m_camera.Pan_T1( SFVEC3F( -delta_move, 0.0f, 0.0f ) );
        request_start_moving_camera( arrow_moving_time_speed, false );
        return true;

    case VIEW3D_TYPE::VIEW3D_PAN_RIGHT:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::LINEAR );
        m_camera.SetT0_and_T1_current_T();
        m_camera.Pan_T1( SFVEC3F( +delta_move, 0.0f, 0.0f ) );
        request_start_moving_camera( arrow_moving_time_speed, false );
        return true;

    case VIEW3D_TYPE::VIEW3D_PAN_UP:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::LINEAR );
        m_camera.SetT0_and_T1_current_T();
        m_camera.Pan_T1( SFVEC3F( 0.0f, +delta_move, 0.0f ) );
        request_start_moving_camera( arrow_moving_time_speed, false );
        return true;

    case VIEW3D_TYPE::VIEW3D_PAN_DOWN:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::LINEAR );
        m_camera.SetT0_and_T1_current_T();
        m_camera.Pan_T1( SFVEC3F( 0.0f, -delta_move, 0.0f ) );
        request_start_moving_camera( arrow_moving_time_speed, false );
        return true;

    case VIEW3D_TYPE::VIEW3D_FIT_SCREEN:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();
        m_camera.Reset_T1();
        request_start_moving_camera( glm::min( glm::max( m_camera.GetZoom(), 1 / 1.26f ), 1.26f ) );
        return true;

    case VIEW3D_TYPE::VIEW3D_ZOOM_IN:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();

        if( m_camera.Zoom_T1( 1.26f ) )   // 3 steps per doubling
            request_start_moving_camera( 3.0f );

        return true;

    case VIEW3D_TYPE::VIEW3D_ZOOM_OUT:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();

        if( m_camera.Zoom_T1( 1/1.26f ) ) // 3 steps per halving
            request_start_moving_camera( 3.0f );

        return true;

    case VIEW3D_TYPE::VIEW3D_RIGHT:
    case VIEW3D_TYPE::VIEW3D_LEFT:
    case VIEW3D_TYPE::VIEW3D_FRONT:
    case VIEW3D_TYPE::VIEW3D_BACK:
    case VIEW3D_TYPE::VIEW3D_FLIP:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();
        m_camera.ViewCommand_T1( aRequestedView );
        request_start_moving_camera();
        return true;

    case VIEW3D_TYPE::VIEW3D_TOP:
    case VIEW3D_TYPE::VIEW3D_BOTTOM:
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();
        m_camera.ViewCommand_T1( aRequestedView );
        request_start_moving_camera( glm::min( glm::max( m_camera.GetZoom(), 0.5f ), 1.125f ) );
        return true;

    default:
        return false;
    }
}


void EDA_3D_CANVAS::EnsureBoardSideVisible( bool aBottomSide, const SFVEC3F* aTargetLookAt )
{
    const glm::vec4 boardNormalInView = m_camera.GetRotationMatrix() * glm::vec4( 0.0f, 0.0f, 1.0f, 0.0f );
    const bool      currentlyShowingBottom = ( boardNormalInView.z < -0.15f );
    const bool      currentlyShowingTop    = ( boardNormalInView.z >  0.15f );

    const bool needSideChange = ( aBottomSide && !currentlyShowingBottom )
                                || ( !aBottomSide && !currentlyShowingTop );

    if( needSideChange )
    {
        if( m_camera_is_moving )
        {
            m_camera.Interpolate( 1.0f );
            m_camera_is_moving = false;
        }

        const float savedZoom = std::clamp( m_camera.GetZoom(), m_camera.GetMinZoom(), m_camera.GetMaxZoom() );

        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();

        if( currentlyShowingBottom || currentlyShowingTop )
        {
            // VIEW3D_FLIP rotates Y by 180 deg while keeping current zoom & center intact.
            m_camera.ViewCommand_T1( VIEW3D_TYPE::VIEW3D_FLIP );
        }
        else
        {
            // Camera was nearly edge-on; snap to clean Top/Bottom orientation without losing zoom.
            m_camera.ViewCommand_T1( aBottomSide ? VIEW3D_TYPE::VIEW3D_BOTTOM : VIEW3D_TYPE::VIEW3D_TOP );
            if( savedZoom > 0.0f && std::abs( savedZoom - 1.0f ) > 1e-3f )
                m_camera.Zoom_T1( 0.9999f );
        }

        if( aTargetLookAt )
            m_camera.SetLookAtPos_T1( *aTargetLookAt );

        request_start_moving_camera( 2.4f, false );
        return;
    }

    if( aTargetLookAt )
    {
        m_camera.SetInterpolateMode( CAMERA_INTERPOLATION::BEZIER );
        m_camera.SetT0_and_T1_current_T();
        m_camera.SetLookAtPos_T1( *aTargetLookAt );
        request_start_moving_camera( 3.2f, false );
    }
    else
    {
        Request_refresh( true );
    }
}


void EDA_3D_CANVAS::RenderEngineChanged()
{
    if( m_cpuPreview )
    {
        m_cpuPreview->ReloadRequest();
        Request_refresh();
        return;
    }
    if( EDA_3D_VIEWER_SETTINGS* cfg = GetAppSettings<EDA_3D_VIEWER_SETTINGS>( "3d_viewer" ) )
    {
        switch( cfg->m_Render.engine )
        {
        case RENDER_ENGINE::OPENGL:     m_3d_render = m_3d_render_opengl;     break;
        case RENDER_ENGINE::RAYTRACING: m_3d_render = m_3d_render_raytracing; break;
        default:                        m_3d_render = nullptr;                break;
        }
    }

    if( m_3d_render )
        m_3d_render->ReloadRequest();

    m_mouse_was_moved = false;

    Request_refresh();
}


RAY EDA_3D_CANVAS::getRayAtCurrentMousePosition()
{
    SFVEC3F rayOrigin;
    SFVEC3F rayDir;

    // Generate a ray origin and direction based on current mouser position and camera
    m_camera.MakeRayAtCurrentMousePosition( rayOrigin, rayDir );

    RAY mouseRay;
    mouseRay.Init( rayOrigin, rayDir );

    return mouseRay;
}


void EDA_3D_CANVAS::ToggleMeasure3DMode()
{
    const bool nextActive = !m_boardAdapter.IsMeasureModeActive();
    m_boardAdapter.SetMeasureModeActive( nextActive );
    if( !nextActive )
        m_boardAdapter.ClearMeasurePoints();

    SetCursor( nextActive ? wxCursor( wxCURSOR_CROSS ) : wxNullCursor );

    if( EDA_3D_VIEWER_FRAME* frame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
        frame->Update3DNavBar();

    Request_refresh( true );
}


void EDA_3D_CANVAS::ToggleMeasure3DUnits()
{
    m_boardAdapter.ToggleMeasureMetric();

    if( EDA_3D_VIEWER_FRAME* frame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
        frame->Update3DNavBar();

    Request_refresh( false );
}


void EDA_3D_CANVAS::ClearMeasure3D()
{
    m_boardAdapter.ClearMeasurePoints();

    if( EDA_3D_VIEWER_FRAME* frame = dynamic_cast<EDA_3D_VIEWER_FRAME*>( GetParent() ) )
        frame->Update3DNavBar();

    Request_refresh( true );
}


bool EDA_3D_CANVAS::pick3DMeasurePoint( SFVEC3F& aOutWorld3d, double& aOutXmm, double& aOutYmm,
                                         double& aOutZmm )
{
    const double biuScale = m_boardAdapter.BiuTo3dUnits();
    if( biuScale <= 0.0 )
        return false;

    RAY         mouseRay      = getRayAtCurrentMousePosition();
    const bool  viewingBottom = ( mouseRay.m_Dir.z > 0.0f );
    const float zTopSurface   = m_boardAdapter.GetLayerTopZPos( F_Cu );
    const float zBotSurface   = m_boardAdapter.GetLayerBottomZPos( B_Cu );
    const float zPlane        = viewingBottom ? zBotSurface : zTopSurface;

    bool    hasHit = false;
    SFVEC3F hit3d( 0.0f, 0.0f, zPlane );

    if( std::abs( mouseRay.m_Dir.z ) > 1e-6f )
    {
        const float t = ( zPlane - mouseRay.m_Origin.z ) / mouseRay.m_Dir.z;
        if( t > 0.0f )
        {
            hit3d  = mouseRay.at( t );
            hasHit = true;
        }
    }

    if( !hasHit )
    {
        float boxT = 0.0f;
        if( m_boardAdapter.GetBBox().Intersect( mouseRay, &boxT ) )
        {
            hit3d  = mouseRay.at( boxT );
            hasHit = true;
        }
    }

    if( !hasHit )
        return false;

    const float dirLen = glm::length( mouseRay.m_Dir );
    if( const BOARD* brd = m_boardAdapter.GetBoard(); brd && dirLen > 1e-6f )
    {
        const SFVEC3F rayDir     = mouseRay.m_Dir / dirLen;
        const float   snapRadius = static_cast<float>( pcbIUScale.mmToIU( 1.2 ) * biuScale );
        float         bestDist   = snapRadius;

        auto trySnap = [&]( const VECTOR2I& aPosBiu, float aPz )
        {
            const SFVEC3F cand( static_cast<float>( aPosBiu.x * biuScale ),
                                static_cast<float>( -aPosBiu.y * biuScale ),
                                aPz );
            const float proj = glm::dot( cand - mouseRay.m_Origin, rayDir );
            if( proj <= 0.0f )
                return;
            const SFVEC3F onRay = mouseRay.m_Origin + rayDir * proj;
            const float   d     = glm::length( cand - onRay );
            if( d < bestDist )
            {
                bestDist = d;
                hit3d    = cand;
            }
        };

        for( const FOOTPRINT* fp : brd->Footprints() )
        {
            if( !fp )
                continue;
            for( const PAD* pad : fp->Pads() )
            {
                if( !pad )
                    continue;
                const bool onTop = pad->IsOnLayer( F_Cu );
                const bool onBot = pad->IsOnLayer( B_Cu );
                if( viewingBottom && !onBot )
                    continue;
                if( !viewingBottom && !onTop )
                    continue;
                const float pz = viewingBottom ? zBotSurface : zTopSurface;
                trySnap( pad->GetPosition(), pz );
            }
        }

        for( const PCB_TRACK* tr : brd->Tracks() )
        {
            if( tr && tr->Type() == PCB_VIA_T )
            {
                trySnap( tr->GetPosition(), viewingBottom ? zBotSurface : zTopSurface );
            }
        }
    }

    const double iuPerMm = static_cast<double>( pcbIUScale.mmToIU( 1.0 ) );
    aOutWorld3d          = hit3d;
    aOutXmm              = ( static_cast<double>( hit3d.x ) / biuScale ) / iuPerMm;
    aOutYmm              = ( -static_cast<double>( hit3d.y ) / biuScale ) / iuPerMm;
    aOutZmm              = ( static_cast<double>( hit3d.z - zTopSurface ) / biuScale ) / iuPerMm;
    return true;
}
