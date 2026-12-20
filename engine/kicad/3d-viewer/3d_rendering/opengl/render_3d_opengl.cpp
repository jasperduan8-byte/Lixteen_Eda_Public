/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2015-2020 Mario Luzeiro <mrluzeiro@ua.pt>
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

#include <cstdint>
#include <kicad_gl/kiglad.h>    // Must be included first

#include "plugins/3dapi/xv3d_types.h"
#include "render_3d_opengl.h"
#include "opengl_utils.h"
#include "common_ogl/ogl_utils.h"
#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <kicad_gl/gl_context_mgr.h>
#include <3d_math.h>
#include <glm/geometric.hpp>
#include <lset.h>
#include <pgm_base.h>
#include <math/util.h>      // for KiROUND
#include <utility>
#include <vector>
#include <wx/log.h>

#include <base_units.h>

/**
 * Scale conversion from 3d model units to pcb units
 */
#define UNITS3D_TO_UNITSPCB ( pcbIUScale.IU_PER_MM )

RENDER_3D_OPENGL::RENDER_3D_OPENGL( EDA_3D_CANVAS* aCanvas, BOARD_ADAPTER& aAdapter, CAMERA& aCamera ) :
        RENDER_3D_BASE( aAdapter, aCamera ),
        m_canvas( aCanvas )
{
    wxLogTrace( m_logTrace, wxT( "RENDER_3D_OPENGL::RENDER_3D_OPENGL" ) );

    m_layers.clear();
    m_outerLayerHoles.clear();
    m_innerLayerHoles.clear();
    m_triangles.clear();
    m_board = nullptr;
    m_antiBoard = nullptr;

    m_platedPadsFront = nullptr;
    m_platedPadsBack = nullptr;
    m_offboardPadsFront = nullptr;
    m_offboardPadsBack = nullptr;

    m_outerThroughHoles = nullptr;
    m_outerThroughHoleRings = nullptr;
    m_outerViaThroughHoles = nullptr;
    m_microviaHoles = nullptr;
    m_padHoles = nullptr;
    m_viaFrontCover = nullptr;
    m_viaBackCover = nullptr;

    m_circleTexture = 0;
    m_grid = 0;
    m_lastGridType = GRID3D_TYPE::NONE;
    m_currentRollOverItem = nullptr;
    m_boardWithHoles = nullptr;
    m_postMachinePlugs = nullptr;

    m_3dModelMap.clear();

    m_spheres_gizmo = new SPHERES_GIZMO( 14, 14 );
}


RENDER_3D_OPENGL::~RENDER_3D_OPENGL()
{
    wxLogTrace( m_logTrace, wxT( "RENDER_3D_OPENGL::RENDER_3D_OPENGL" ) );

    freeAllLists();

    if( m_canvasInitialized )
        glDeleteTextures( 1, &m_circleTexture );

    delete m_spheres_gizmo;
}


int RENDER_3D_OPENGL::GetWaitForEditingTimeOut()
{
    return 50; // ms
}


void RENDER_3D_OPENGL::SetCurWindowSize( const wxSize& aSize )
{
    if( m_windowSize != aSize )
    {
        int viewport[4];
        int fbWidth, fbHeight;
        glGetIntegerv( GL_VIEWPORT, viewport );

        m_windowSize = aSize;
        glViewport( 0, 0, m_windowSize.x, m_windowSize.y );
        setGizmoViewport( 0, 0, m_windowSize.x, m_windowSize.y );
        // Initialize here any screen dependent data here
    }
}


void RENDER_3D_OPENGL::setLightFront( bool enabled )
{
    if( enabled )
        glEnable( GL_LIGHT0 );
    else
        glDisable( GL_LIGHT0 );
}


void RENDER_3D_OPENGL::setLightTop( bool enabled )
{
    if( enabled )
        glEnable( GL_LIGHT1 );
    else
        glDisable( GL_LIGHT1 );
}


void RENDER_3D_OPENGL::setLightBottom( bool enabled )
{
    if( enabled )
        glEnable( GL_LIGHT2 );
    else
        glDisable( GL_LIGHT2 );
}


void RENDER_3D_OPENGL::resetSelectedGizmoSphere()
{
    m_spheres_gizmo->resetSelectedGizmoSphere();
}


SPHERES_GIZMO::GizmoSphereSelection RENDER_3D_OPENGL::getSelectedGizmoSphere() const
{
    return m_spheres_gizmo->getSelectedGizmoSphere();
}


void RENDER_3D_OPENGL::setGizmoViewport( int x, int y, int width, int height )
{
    m_spheres_gizmo->setViewport( x, y, width, height );
}


std::tuple<int, int, int, int> RENDER_3D_OPENGL::getGizmoViewport() const
{
    return m_spheres_gizmo->getViewport();
}


void RENDER_3D_OPENGL::handleGizmoMouseInput( int mouseX, int mouseY )
{
    m_spheres_gizmo->handleMouseInput( mouseX, mouseY );
}


void RENDER_3D_OPENGL::updateGizmoSelection( glm::mat4 aCameraRotationMatrix )
{
    m_spheres_gizmo->updateSelection( aCameraRotationMatrix );
}


void RENDER_3D_OPENGL::setupMaterials()
{
    m_materials = {};

    // http://devernay.free.fr/cours/opengl/materials.html

    // Plated copper
    // Copper material mixed with the copper color
    m_materials.m_Copper.m_Ambient  = SFVEC3F( m_boardAdapter.m_CopperColor.r * 0.1f,
                                               m_boardAdapter.m_CopperColor.g * 0.1f,
                                               m_boardAdapter.m_CopperColor.b * 0.1f);

    m_materials.m_Copper.m_Specular = SFVEC3F( m_boardAdapter.m_CopperColor.r * 0.75f + 0.25f,
                                               m_boardAdapter.m_CopperColor.g * 0.75f + 0.25f,
                                               m_boardAdapter.m_CopperColor.b * 0.75f + 0.25f );

    // This guess the material type(ex: copper vs gold) to determine the
    // shininess factor between 0.1 and 0.4
    float shininessfactor = 0.40f - mapf( fabs( m_boardAdapter.m_CopperColor.r -
                                                m_boardAdapter.m_CopperColor.g ),
                                          0.15f, 1.00f,
                                          0.00f, 0.30f );

    m_materials.m_Copper.m_Shininess = shininessfactor * 128.0f;
    m_materials.m_Copper.m_Emissive = SFVEC3F( 0.0f, 0.0f, 0.0f );


    // Non plated copper (raw copper)
    m_materials.m_NonPlatedCopper.m_Ambient = SFVEC3F( 0.191f, 0.073f, 0.022f );
    m_materials.m_NonPlatedCopper.m_Diffuse = SFVEC3F( 184.0f / 255.0f, 115.0f / 255.0f,
                                                       50.0f / 255.0f );
    m_materials.m_NonPlatedCopper.m_Specular = SFVEC3F( 0.256f, 0.137f, 0.086f );
    m_materials.m_NonPlatedCopper.m_Shininess = 0.1f * 128.0f;
    m_materials.m_NonPlatedCopper.m_Emissive = SFVEC3F( 0.0f, 0.0f, 0.0f );

    // Paste material mixed with paste color
    m_materials.m_Paste.m_Ambient = SFVEC3F( m_boardAdapter.m_SolderPasteColor.r,
                                             m_boardAdapter.m_SolderPasteColor.g,
                                             m_boardAdapter.m_SolderPasteColor.b );

    m_materials.m_Paste.m_Specular = SFVEC3F( m_boardAdapter.m_SolderPasteColor.r *
                                              m_boardAdapter.m_SolderPasteColor.r,
                                              m_boardAdapter.m_SolderPasteColor.g *
                                              m_boardAdapter.m_SolderPasteColor.g,
                                              m_boardAdapter.m_SolderPasteColor.b *
                                              m_boardAdapter.m_SolderPasteColor.b );

    m_materials.m_Paste.m_Shininess = 0.1f * 128.0f;
    m_materials.m_Paste.m_Emissive = SFVEC3F( 0.0f, 0.0f, 0.0f );

    // Silk screen material mixed with silk screen color
    m_materials.m_SilkSTop.m_Ambient = SFVEC3F( m_boardAdapter.m_SilkScreenColorTop.r,
                                                m_boardAdapter.m_SilkScreenColorTop.g,
                                                m_boardAdapter.m_SilkScreenColorTop.b );

    m_materials.m_SilkSTop.m_Specular = SFVEC3F(
            m_boardAdapter.m_SilkScreenColorTop.r * m_boardAdapter.m_SilkScreenColorTop.r + 0.10f,
            m_boardAdapter.m_SilkScreenColorTop.g * m_boardAdapter.m_SilkScreenColorTop.g + 0.10f,
            m_boardAdapter.m_SilkScreenColorTop.b * m_boardAdapter.m_SilkScreenColorTop.b + 0.10f );

    m_materials.m_SilkSTop.m_Shininess = 0.078125f * 128.0f;
    m_materials.m_SilkSTop.m_Emissive  = SFVEC3F( 0.0f, 0.0f, 0.0f );

    // Silk screen material mixed with silk screen color
    m_materials.m_SilkSBot.m_Ambient = SFVEC3F( m_boardAdapter.m_SilkScreenColorBot.r,
                                                m_boardAdapter.m_SilkScreenColorBot.g,
                                                m_boardAdapter.m_SilkScreenColorBot.b );

    m_materials.m_SilkSBot.m_Specular = SFVEC3F(
            m_boardAdapter.m_SilkScreenColorBot.r * m_boardAdapter.m_SilkScreenColorBot.r + 0.10f,
            m_boardAdapter.m_SilkScreenColorBot.g * m_boardAdapter.m_SilkScreenColorBot.g + 0.10f,
            m_boardAdapter.m_SilkScreenColorBot.b * m_boardAdapter.m_SilkScreenColorBot.b + 0.10f );

    m_materials.m_SilkSBot.m_Shininess = 0.078125f * 128.0f;
    m_materials.m_SilkSBot.m_Emissive  = SFVEC3F( 0.0f, 0.0f, 0.0f );

    m_materials.m_SolderMask.m_Shininess    = 0.8f * 128.0f;
    m_materials.m_SolderMask.m_Emissive     = SFVEC3F( 0.0f, 0.0f, 0.0f );

    // Epoxy material
    m_materials.m_EpoxyBoard.m_Ambient   = SFVEC3F( 117.0f / 255.0f, 97.0f / 255.0f,
                                                     47.0f / 255.0f );

    m_materials.m_EpoxyBoard.m_Specular  = SFVEC3F( 18.0f / 255.0f, 3.0f / 255.0f,
                                                    20.0f / 255.0f );

    m_materials.m_EpoxyBoard.m_Shininess = 0.1f * 128.0f;
    m_materials.m_EpoxyBoard.m_Emissive = SFVEC3F( 0.0f, 0.0f, 0.0f );
}


void RENDER_3D_OPENGL::setLayerMaterial( PCB_LAYER_ID aLayerID )
{
    if( m_boardAdapter.GetUseBoardEditorCopperLayerColors() && IsCopperLayer( aLayerID ) )
    {
        COLOR4D copper_color = m_boardAdapter.m_BoardEditorColors[aLayerID];
        m_materials.m_Copper.m_Diffuse = SFVEC3F( copper_color.r, copper_color.g,
                                                  copper_color.b );
        OglSetMaterial( m_materials.m_Copper, 1.0f );
        m_materials.m_NonPlatedCopper.m_Diffuse = m_materials.m_Copper.m_Diffuse;
        OglSetMaterial( m_materials.m_NonPlatedCopper, 1.0f );

        return;
    }

    switch( aLayerID )
    {
    case F_Mask:
    case B_Mask:
    {
        const SFVEC4F layerColor = aLayerID == F_Mask ? m_boardAdapter.m_SolderMaskColorTop
                                                      : m_boardAdapter.m_SolderMaskColorBot;

        m_materials.m_SolderMask.m_Diffuse = layerColor;

        // Convert Opacity to Transparency
        m_materials.m_SolderMask.m_Transparency = 1.0f - layerColor.a;

        m_materials.m_SolderMask.m_Ambient = m_materials.m_SolderMask.m_Diffuse * 0.3f;

        m_materials.m_SolderMask.m_Specular = m_materials.m_SolderMask.m_Diffuse
                                                * m_materials.m_SolderMask.m_Diffuse;

        OglSetMaterial( m_materials.m_SolderMask, 1.0f );
        break;
    }

    case B_Paste:
    case F_Paste:
        m_materials.m_Paste.m_Diffuse = m_boardAdapter.m_SolderPasteColor;
        OglSetMaterial( m_materials.m_Paste, 1.0f );
        break;

    case B_SilkS:
        m_materials.m_SilkSBot.m_Diffuse = m_boardAdapter.m_SilkScreenColorBot;
        OglSetMaterial( m_materials.m_SilkSBot, 1.0f );
        break;

    case F_SilkS:
        m_materials.m_SilkSTop.m_Diffuse = m_boardAdapter.m_SilkScreenColorTop;
        OglSetMaterial( m_materials.m_SilkSTop, 1.0f );
        break;

    case B_Adhes:
    case F_Adhes:
    case Dwgs_User:
    case Cmts_User:
    case Eco1_User:
    case Eco2_User:
    case Edge_Cuts:
    case Margin:
    case B_CrtYd:
    case F_CrtYd:
    case B_Fab:
    case F_Fab:
        switch( aLayerID )
        {
        case Dwgs_User: m_materials.m_Plastic.m_Diffuse = m_boardAdapter.m_UserDrawingsColor; break;
        case Cmts_User: m_materials.m_Plastic.m_Diffuse = m_boardAdapter.m_UserCommentsColor; break;
        case Eco1_User: m_materials.m_Plastic.m_Diffuse = m_boardAdapter.m_ECO1Color;         break;
        case Eco2_User: m_materials.m_Plastic.m_Diffuse = m_boardAdapter.m_ECO2Color;         break;
        case Edge_Cuts: m_materials.m_Plastic.m_Diffuse = m_boardAdapter.m_UserDrawingsColor; break;
        case Margin:    m_materials.m_Plastic.m_Diffuse = m_boardAdapter.m_UserDrawingsColor; break;
        default:
            m_materials.m_Plastic.m_Diffuse = m_boardAdapter.GetLayerColor( aLayerID );
            break;
        }

        m_materials.m_Plastic.m_Ambient = SFVEC3F( m_materials.m_Plastic.m_Diffuse.r * 0.05f,
                                                   m_materials.m_Plastic.m_Diffuse.g * 0.05f,
                                                   m_materials.m_Plastic.m_Diffuse.b * 0.05f );

        m_materials.m_Plastic.m_Specular = SFVEC3F( m_materials.m_Plastic.m_Diffuse.r * 0.7f,
                                                    m_materials.m_Plastic.m_Diffuse.g * 0.7f,
                                                    m_materials.m_Plastic.m_Diffuse.b * 0.7f );

        m_materials.m_Plastic.m_Shininess = 0.078125f * 128.0f;
        m_materials.m_Plastic.m_Emissive  = SFVEC3F( 0.0f, 0.0f, 0.0f );
        OglSetMaterial( m_materials.m_Plastic, 1.0f );
        break;

    default:
    {
        int layer3D = MapPCBLayerTo3DLayer( aLayerID );

        // Note: MUST do this in LAYER_3D space; User_1..User_45 are NOT contiguous
        if( layer3D >= LAYER_3D_USER_1 && layer3D <= LAYER_3D_USER_45 )
        {
            int user_idx = layer3D - LAYER_3D_USER_1;

            m_materials.m_Plastic.m_Diffuse = m_boardAdapter.m_UserDefinedLayerColor[ user_idx ];
            m_materials.m_Plastic.m_Ambient = SFVEC3F( m_materials.m_Plastic.m_Diffuse.r * 0.05f,
                                                       m_materials.m_Plastic.m_Diffuse.g * 0.05f,
                                                       m_materials.m_Plastic.m_Diffuse.b * 0.05f );

            m_materials.m_Plastic.m_Specular = SFVEC3F( m_materials.m_Plastic.m_Diffuse.r * 0.7f,
                                                        m_materials.m_Plastic.m_Diffuse.g * 0.7f,
                                                        m_materials.m_Plastic.m_Diffuse.b * 0.7f );

            m_materials.m_Plastic.m_Shininess = 0.078125f * 128.0f;
            m_materials.m_Plastic.m_Emissive  = SFVEC3F( 0.0f, 0.0f, 0.0f );
            OglSetMaterial( m_materials.m_Plastic, 1.0f );
            break;
        }

        m_materials.m_Copper.m_Diffuse = m_boardAdapter.m_CopperColor;
        OglSetMaterial( m_materials.m_Copper, 1.0f );
        break;
    }
    }
}


void init_lights()
{
    // Setup light
    // https://www.opengl.org/sdk/docs/man2/xhtml/glLight.xml
    const GLfloat ambient[]   = { 0.084f, 0.084f, 0.084f, 1.0f };
    const GLfloat diffuse0[]  = { 0.3f, 0.3f, 0.3f, 1.0f };
    const GLfloat specular0[] = { 0.5f, 0.5f, 0.5f, 1.0f };

    glLightfv( GL_LIGHT0, GL_AMBIENT,  ambient );
    glLightfv( GL_LIGHT0, GL_DIFFUSE,  diffuse0 );
    glLightfv( GL_LIGHT0, GL_SPECULAR, specular0 );

    const GLfloat diffuse12[]  = { 0.7f, 0.7f, 0.7f, 1.0f };
    const GLfloat specular12[] = { 0.7f, 0.7f, 0.7f, 1.0f };

    // defines a directional light that points along the negative z-axis
    GLfloat position[4]  = { 0.0f, 0.0f, 1.0f, 0.0f };

    // This makes a vector slight not perpendicular with XZ plane
    const SFVEC3F vectorLight = SphericalToCartesian( glm::pi<float>() * 0.03f,
                                                      glm::pi<float>() * 0.25f );

    position[0] = vectorLight.x;
    position[1] = vectorLight.y;
    position[2] = vectorLight.z;

    glLightfv( GL_LIGHT1, GL_AMBIENT,  ambient );
    glLightfv( GL_LIGHT1, GL_DIFFUSE,  diffuse12 );
    glLightfv( GL_LIGHT1, GL_SPECULAR, specular12 );
    glLightfv( GL_LIGHT1, GL_POSITION, position );

    // defines a directional light that points along the positive z-axis
    position[2] = -position[2];

    glLightfv( GL_LIGHT2, GL_AMBIENT,  ambient );
    glLightfv( GL_LIGHT2, GL_DIFFUSE,  diffuse12 );
    glLightfv( GL_LIGHT2, GL_SPECULAR, specular12 );
    glLightfv( GL_LIGHT2, GL_POSITION, position );

    const GLfloat lmodel_ambient[] = { 0.0f, 0.0f, 0.0f, 1.0f };

    glLightModelfv( GL_LIGHT_MODEL_AMBIENT, lmodel_ambient );

    glLightModeli( GL_LIGHT_MODEL_TWO_SIDE, GL_FALSE );
}


void RENDER_3D_OPENGL::setCopperMaterial()
{
    OglSetMaterial( m_materials.m_NonPlatedCopper, 1.0f );
}


void RENDER_3D_OPENGL::setPlatedCopperAndDepthOffset( PCB_LAYER_ID aLayer_id )
{
    glEnable( GL_POLYGON_OFFSET_FILL );
    glPolygonOffset( -0.1f, -2.0f );
    setLayerMaterial( aLayer_id );
}


void RENDER_3D_OPENGL::unsetDepthOffset()
{
    glDisable( GL_POLYGON_OFFSET_FILL );
}


void RENDER_3D_OPENGL::renderBoardBody( bool aSkipRenderHoles )
{
    m_materials.m_EpoxyBoard.m_Diffuse   = m_boardAdapter.m_BoardBodyColor;

    // opacity to transparency
    m_materials.m_EpoxyBoard.m_Transparency = 1.0f - m_boardAdapter.m_BoardBodyColor.a;

    OglSetMaterial( m_materials.m_EpoxyBoard, 1.0f );

    OPENGL_RENDER_LIST* ogl_disp_list = nullptr;

    if( aSkipRenderHoles )
        ogl_disp_list = m_board;
    else
        ogl_disp_list = m_boardWithHoles;

    if( ogl_disp_list )
    {
        ogl_disp_list->ApplyScalePosition( -m_boardAdapter.GetBoardBodyThickness() / 2.0f,
                                           m_boardAdapter.GetBoardBodyThickness() );

        ogl_disp_list->SetItIsTransparent( true );
        ogl_disp_list->DrawAll();
    }

    // Also render post-machining plugs (board material that remains after backdrill/counterbore/countersink)
    if( !aSkipRenderHoles && m_postMachinePlugs )
    {
        m_postMachinePlugs->ApplyScalePosition( -m_boardAdapter.GetBoardBodyThickness() / 2.0f,
                                                m_boardAdapter.GetBoardBodyThickness() );

        m_postMachinePlugs->SetItIsTransparent( true );
        m_postMachinePlugs->DrawAll();
    }
}


static inline SFVEC4F premultiplyAlpha( const SFVEC4F& aInput )
{
    return SFVEC4F( aInput.r * aInput.a, aInput.g * aInput.a, aInput.b * aInput.a, aInput.a );
}


bool RENDER_3D_OPENGL::Redraw( bool aIsMoving, REPORTER* aStatusReporter,
                               REPORTER* aWarningReporter )
{
    // Initialize OpenGL
    if( !m_canvasInitialized )
    {
        if( !initializeOpenGL() )
            return false;
    }

    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS& cfg = m_boardAdapter.m_Cfg->m_Render;

    if( m_reloadRequested )
    {
        std::unique_ptr<BUSY_INDICATOR> busy = CreateBusyIndicator();

        if( aStatusReporter )
            aStatusReporter->Report( _( "Loading..." ) );

        // Careful here!
        // We are in the middle of rendering and the reload method may show
        // a dialog box that requires the opengl context for a redraw
        Pgm().GetGLContextManager()->RunWithoutCtxLock( [this, aStatusReporter, aWarningReporter]()
        {
            reload( aStatusReporter, aWarningReporter );
        } );

        // generate a new 3D grid as the size of the board may had changed
        m_lastGridType = static_cast<GRID3D_TYPE>( cfg.grid_type );
        generate3dGrid( m_lastGridType );
    }
    else
    {
        // Check if grid was changed
        if( cfg.grid_type != m_lastGridType )
        {
            // and generate a new one
            m_lastGridType = static_cast<GRID3D_TYPE>( cfg.grid_type );
            generate3dGrid( m_lastGridType );
        }
    }

    setupMaterials();

    // Initial setup
    glDepthFunc( GL_LESS );
    glEnable( GL_CULL_FACE );
    glFrontFace( GL_CCW );    // This is the OpenGL default
    glEnable( GL_NORMALIZE ); // This allow OpenGL to normalize the normals after transformations
    glViewport( 0, 0, m_windowSize.x, m_windowSize.y );

    if( aIsMoving && cfg.opengl_AA_disableOnMove )
        glDisable( GL_MULTISAMPLE );
    else
        glEnable( GL_MULTISAMPLE );

    // clear color and depth buffers
    glClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
    glClearDepth( 1.0f );
    glClearStencil( 0x00 );
    glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT );

    OglResetTextureState();

    // Draw the background ( rectangle with color gradient)
    OglDrawBackground( premultiplyAlpha( m_boardAdapter.m_BgColorTop ),
                       premultiplyAlpha( m_boardAdapter.m_BgColorBot ) );

    glEnable( GL_DEPTH_TEST );

    // Set projection and modelview matrixes
    glMatrixMode( GL_PROJECTION );
    glLoadMatrixf( glm::value_ptr( m_camera.GetProjectionMatrix() ) );
    glMatrixMode( GL_MODELVIEW );
    glLoadIdentity();
    glLoadMatrixf( glm::value_ptr( m_camera.GetViewMatrix() ) );

    // Position the headlight
    setLightFront( true );
    setLightTop( true );
    setLightBottom( true );

    glEnable( GL_LIGHTING );

    {
        const SFVEC3F& cameraPos = m_camera.GetPos();

        // Place the light at a minimum Z so the diffuse factor will not drop
        // and the board will still look with good light.
        float zpos;

        if( cameraPos.z > 0.0f )
            zpos = glm::max( cameraPos.z, 0.5f ) + cameraPos.z * cameraPos.z;
        else
            zpos = glm::min( cameraPos.z,-0.5f ) - cameraPos.z * cameraPos.z;

        // This is a point light.
        const GLfloat headlight_pos[] = { cameraPos.x, cameraPos.y, zpos, 1.0f };

        glLightfv( GL_LIGHT0, GL_POSITION, headlight_pos );
    }

    bool skipThickness = aIsMoving && cfg.opengl_thickness_disableOnMove;
    bool skipRenderHoles = aIsMoving && cfg.opengl_holes_disableOnMove;
    bool skipRenderMicroVias = aIsMoving && cfg.opengl_microvias_disableOnMove;
    bool showThickness = !skipThickness;

    std::bitset<LAYER_3D_END> layerFlags = m_boardAdapter.GetVisibleLayers();
    const bool bentRigidFlex = m_boardAdapter.IsRigidFlexActive() && m_boardAdapter.HasNonZeroRigidFlexBend();

    if( !bentRigidFlex )
    {
        setLayerMaterial( B_Cu );

        if( !( skipRenderMicroVias || skipRenderHoles ) && m_microviaHoles )
            m_microviaHoles->DrawAll();

        if( !skipRenderHoles && m_padHoles )
            m_padHoles->DrawAll();

        // Display copper and tech layers
        for( MAP_OGL_DISP_LISTS::const_iterator ii = m_layers.begin(); ii != m_layers.end(); ++ii )
    {
        const PCB_LAYER_ID layer = ( PCB_LAYER_ID )( ii->first );
        if( !m_boardAdapter.Is3dLayerEnabled( layer, layerFlags ) )
            continue;

        bool  isSilkLayer = layer == F_SilkS || layer == B_SilkS;
        bool  isMaskLayer = layer == F_Mask || layer == B_Mask;
        bool  isPasteLayer = layer == F_Paste || layer == B_Paste;

        // Mask layers are not processed here because they are a special case
        if( isMaskLayer )
            continue;

        // Do not show inner layers when it is displaying the board and board body is opaque
        // enough: the time to create inner layers can be *really significant*.
        // So avoid creating them is they are not very visible
        const double opacity_min = 0.8;

        if( layerFlags.test( LAYER_3D_BOARD ) && m_boardAdapter.m_BoardBodyColor.a > opacity_min )
        {
            // generating internal copper layers is time consuming. so skip them
            // if the board body is masking them (i.e. if the opacity is near 1.0)
            // B_Cu is layer 2 and all inner layers are higher values
            if( layer > B_Cu && IsCopperLayer( layer ) )
                continue;
        }

        glPushMatrix();

        OPENGL_RENDER_LIST* pLayerDispList = static_cast<OPENGL_RENDER_LIST*>( ii->second );

        if( IsCopperLayer( layer ) )
        {
            if( cfg.DifferentiatePlatedCopper() )
                setCopperMaterial();
            else
                setLayerMaterial( layer );

            OPENGL_RENDER_LIST* outerTH = nullptr;
            OPENGL_RENDER_LIST* viaHoles = nullptr;

            if( !skipRenderHoles )
            {
                outerTH = m_outerThroughHoles;
                viaHoles = m_outerLayerHoles[layer];
            }

            if( m_antiBoard )
                m_antiBoard->ApplyScalePosition( pLayerDispList );

            if( outerTH )
                outerTH->ApplyScalePosition( pLayerDispList );

            pLayerDispList->DrawCulled( showThickness, outerTH, viaHoles, m_antiBoard );

            // Draw plated & offboard pads
            if( layer == F_Cu && ( m_platedPadsFront || m_offboardPadsFront ) )
            {
                setPlatedCopperAndDepthOffset( layer );

                if( m_platedPadsFront )
                    m_platedPadsFront->DrawCulled( showThickness, outerTH, viaHoles, m_antiBoard );

                if( m_offboardPadsFront )
                    m_offboardPadsFront->DrawCulled( showThickness, outerTH, viaHoles );
            }
            else if( layer == B_Cu && ( m_platedPadsBack || m_offboardPadsBack ) )
            {
                setPlatedCopperAndDepthOffset( layer );

                if( m_platedPadsBack )
                    m_platedPadsBack->DrawCulled( showThickness, outerTH, viaHoles, m_antiBoard );

                if( m_offboardPadsBack )
                    m_offboardPadsBack->DrawCulled( showThickness, outerTH, viaHoles );
            }

            unsetDepthOffset();
        }
        else
        {
            setLayerMaterial( layer );

            OPENGL_RENDER_LIST* throughHolesOuter = nullptr;
            OPENGL_RENDER_LIST* anti_board = nullptr;
            OPENGL_RENDER_LIST* solder_mask = nullptr;

            if( !skipRenderHoles )
            {
                if( isSilkLayer && cfg.clip_silk_on_via_annuli )
                    throughHolesOuter = m_outerThroughHoleRings;
                else
                    throughHolesOuter = m_outerThroughHoles;
            }

            if( isSilkLayer && cfg.show_off_board_silk )
                anti_board = nullptr;
            else if( LSET::PhysicalLayersMask().test( layer ) )
                anti_board = m_antiBoard;

            if( isSilkLayer && cfg.subtract_mask_from_silk && !cfg.show_off_board_silk )
                solder_mask = m_layers[ ( layer == B_SilkS) ? B_Mask : F_Mask ];

            if( throughHolesOuter )
                throughHolesOuter->ApplyScalePosition( pLayerDispList );

            if( anti_board )
                anti_board->ApplyScalePosition( pLayerDispList );

            if( solder_mask )
                solder_mask->ApplyScalePosition( pLayerDispList );

            // Offset non-copper layers slightly closer to the screen than soldermask to avoid Z-fighting.
            glEnable( GL_POLYGON_OFFSET_FILL );
            glPolygonOffset( 0.0f, -4.0f );

            pLayerDispList->DrawCulled( showThickness, solder_mask, throughHolesOuter, anti_board );

            glDisable( GL_POLYGON_OFFSET_FILL );
            glPolygonOffset( 0.0f, 0.0f );
        }

        glPopMatrix();
        }
    } // end if( !bentRigidFlex )

    glm::mat4 cameraViewMatrix;

    glGetFloatv( GL_MODELVIEW_MATRIX, glm::value_ptr( cameraViewMatrix ) );

    if( bentRigidFlex )
    {
        renderRigidFlexBentBoardAndCopper( layerFlags );
        renderRigidFlexStiffenersAndGuides( false );
    }

    // Render 3D Models (Non-transparent) - automatically transformed by BendFrame3d when Rigid-Flex active
    renderOpaqueModels( cameraViewMatrix );

    if( !bentRigidFlex )
    {
        // Display board body
        if( layerFlags.test( LAYER_3D_BOARD ) )
        {
            // Make the board body appear further from the screen
            // to avoid Z-fighting with copper items.
            glEnable( GL_POLYGON_OFFSET_FILL );
            glPolygonOffset( 0.0f, 2.0f );

            renderBoardBody( skipRenderHoles );

            glDisable( GL_POLYGON_OFFSET_FILL );
            glPolygonOffset( 0.0f, 0.0f );
        }

        // Display transparent mask layers
        if( layerFlags.test( LAYER_3D_SOLDERMASK_TOP )
          || layerFlags.test( LAYER_3D_SOLDERMASK_BOTTOM ) )
        {
            // Make the soldermask appear closer to the screen
            // to avoid Z-fighting with copper items
            glEnable( GL_POLYGON_OFFSET_FILL );
            glPolygonOffset( 0.0f, -2.0f );

            if( m_camera.GetPos().z > 0 )
            {
                if( layerFlags.test( LAYER_3D_SOLDERMASK_BOTTOM ) )
                {
                    renderSolderMaskLayer( B_Mask, m_boardAdapter.GetLayerTopZPos( B_Mask ),
                                           showThickness, skipRenderHoles );
                }

                if( layerFlags.test( LAYER_3D_SOLDERMASK_TOP ) )
                {
                    renderSolderMaskLayer( F_Mask, m_boardAdapter.GetLayerBottomZPos( F_Mask ),
                                           showThickness, skipRenderHoles );
                }
            }
            else
            {
                if( layerFlags.test( LAYER_3D_SOLDERMASK_TOP ) )
                {
                    renderSolderMaskLayer( F_Mask, m_boardAdapter.GetLayerBottomZPos( F_Mask ),
                                           showThickness, skipRenderHoles );
                }

                if( layerFlags.test( LAYER_3D_SOLDERMASK_BOTTOM ) )
                {
                    renderSolderMaskLayer( B_Mask, m_boardAdapter.GetLayerTopZPos( B_Mask ),
                                           showThickness, skipRenderHoles );
                }
            }

            glDisable( GL_POLYGON_OFFSET_FILL );
            glPolygonOffset( 0.0f, 0.0f );
        }

        if( m_boardAdapter.IsRigidFlexActive() )
        {
            renderRigidFlexStiffenersAndGuides( true );
        }
    }

    // Render 3D Models (Transparent)
    // !TODO: this can be optimized. If there are no transparent models (or no opacity),
    // then there is no need to make this function call.
    glDepthMask( GL_FALSE );
    glEnable( GL_BLEND );
    glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );

    // Enables Texture Env so it can combine model transparency with each footprint opacity
    glEnable( GL_TEXTURE_2D );
    glActiveTexture( GL_TEXTURE0 );

    // Uses an existent texture so the glTexEnv operations will work.
    glBindTexture( GL_TEXTURE_2D, m_circleTexture );

    glTexEnvi( GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE );
    glTexEnvf( GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE );
    glTexEnvf( GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE );

    glTexEnvi( GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PRIMARY_COLOR );
    glTexEnvi( GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR );

    glTexEnvi( GL_TEXTURE_ENV, GL_SRC1_RGB, GL_PREVIOUS );
    glTexEnvi( GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR );

    glTexEnvi( GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR );
    glTexEnvi( GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA );
    glTexEnvi( GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_CONSTANT );
    glTexEnvi( GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA );

    renderTransparentModels( cameraViewMatrix );

    glDisable( GL_BLEND );
    OglResetTextureState();

    glDepthMask( GL_TRUE );

    // Render 3D cross-probe / selection highlights (boxes around selected footprints & highlighted net pads)
    if( const BOARD* brd = m_boardAdapter.GetBoard() )
    {
        const bool hasCrossProbe = m_boardAdapter.HasCrossProbeTargets();
        const float bodyThick3d  = std::max( 0.012f, m_boardAdapter.GetBoardBodyThickness() );
        const float zTopSurface  = m_boardAdapter.GetLayerTopZPos( F_Cu );
        const float zBotSurface  = m_boardAdapter.GetLayerBottomZPos( B_Cu );
        const float zLift        = std::max( 0.004f, bodyThick3d * 0.08f );
        const float defaultFpH   = std::max( static_cast<float>( pcbIUScale.mmToIU( 1.4 ) * m_boardAdapter.BiuTo3dUnits() ),
                                             bodyThick3d * 0.85f );
        const double biuScale3d  = m_boardAdapter.BiuTo3dUnits();

        struct BoxDraw3D
        {
            float minX, minY, minZ;
            float maxX, maxY, maxZ;
            bool  crossProbed;
        };

        std::vector<BoxDraw3D> fpBoxes;
        std::vector<BoxDraw3D> padBoxes;

        for( const FOOTPRINT* fp : brd->Footprints() )
        {
            if( !fp )
                continue;

            const bool isCpFp  = hasCrossProbe && m_boardAdapter.IsFootprintCrossProbed( fp );
            const bool isSelFp = fp->IsSelected();

            if( isCpFp || isSelFp )
            {
                bool   hasModelBox = false;
                bool   hasBox = false;
                float  minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;
                auto   expandPt = [&]( float x, float y, float z )
                {
                    if( !hasBox )
                    {
                        minX = maxX = x;
                        minY = maxY = y;
                        minZ = maxZ = z;
                        hasBox = true;
                    }
                    else
                    {
                        minX = std::min( minX, x );
                        maxX = std::max( maxX, x );
                        minY = std::min( minY, y );
                        maxY = std::max( maxY, y );
                        minZ = std::min( minZ, z );
                        maxZ = std::max( maxZ, z );
                    }
                };

                if( !fp->Models().empty() )
                {
                    const double zpos = m_boardAdapter.GetFootprintZPos( fp->IsFlipped() );
                    const VECTOR2I fpos = fp->GetPosition();
                    glm::mat4 fpMtx( 1.0f );
                    fpMtx = glm::translate( fpMtx, SFVEC3F( fpos.x * biuScale3d,
                                                            -fpos.y * biuScale3d,
                                                            zpos ) );
                    if( !fp->GetOrientation().IsZero() )
                        fpMtx = glm::rotate( fpMtx, static_cast<float>( fp->GetOrientation().AsRadians() ),
                                             SFVEC3F( 0.0f, 0.0f, 1.0f ) );
                    if( fp->IsFlipped() )
                    {
                        fpMtx = glm::rotate( fpMtx, glm::pi<float>(), SFVEC3F( 0.0f, 1.0f, 0.0f ) );
                        fpMtx = glm::rotate( fpMtx, glm::pi<float>(), SFVEC3F( 0.0f, 0.0f, 1.0f ) );
                    }
                    fpMtx = glm::scale( fpMtx, SFVEC3F( biuScale3d * UNITS3D_TO_UNITSPCB ) );

                    for( const FP_3DMODEL& sM : fp->Models() )
                    {
                        if( !sM.m_Show || sM.m_Filename.empty() )
                            continue;
                        auto cit = m_3dModelMap.find( sM.m_Filename );
                        if( cit == m_3dModelMap.end() || !cit->second )
                            continue;
                        const BBOX_3D& mb = cit->second->GetBBox();
                        if( !mb.IsInitialized() )
                            continue;

                        glm::mat4 mtx( 1.0f );
                        mtx = glm::translate( mtx, SFVEC3F( sM.m_Offset.x, sM.m_Offset.y, sM.m_Offset.z ) );
                        mtx = glm::rotate( mtx, glm::radians( -static_cast<float>( sM.m_Rotation.z ) ), { 0.0f, 0.0f, 1.0f } );
                        mtx = glm::rotate( mtx, glm::radians( -static_cast<float>( sM.m_Rotation.y ) ), { 0.0f, 1.0f, 0.0f } );
                        mtx = glm::rotate( mtx, glm::radians( -static_cast<float>( sM.m_Rotation.x ) ), { 1.0f, 0.0f, 0.0f } );
                        mtx = glm::scale( mtx, SFVEC3F( sM.m_Scale.x, sM.m_Scale.y, sM.m_Scale.z ) );
                        const glm::mat4 worldM = fpMtx * mtx;

                        const SFVEC3F bMin = mb.Min();
                        const SFVEC3F bMax = mb.Max();
                        for( int corner = 0; corner < 8; ++corner )
                        {
                            const glm::vec4 wp = worldM * glm::vec4(
                                    ( corner & 1 ) ? bMax.x : bMin.x,
                                    ( corner & 2 ) ? bMax.y : bMin.y,
                                    ( corner & 4 ) ? bMax.z : bMin.z, 1.0f );
                            expandPt( wp.x, wp.y, wp.z );
                        }
                        hasModelBox = true;
                    }
                }

                // Only fall back to tight 2D pad/fabrication body bounds when no 3D mesh exists;
                // never merge oversized silkscreen/RefDes GetBoundingBox() into a 3D model box!
                if( !hasModelBox )
                {
                    BOX2I tightBb;
                    bool  hasTight = false;
                    auto  mergeBox = [&]( const BOX2I& b )
                    {
                        if( b.GetWidth() <= 0 && b.GetHeight() <= 0 )
                            return;
                        if( !hasTight )
                        {
                            tightBb  = b;
                            hasTight = true;
                        }
                        else
                        {
                            tightBb.Merge( b );
                        }
                    };

                    for( const PAD* p : fp->Pads() )
                    {
                        if( p )
                            mergeBox( p->GetBoundingBox() );
                    }
                    for( const BOARD_ITEM* gi : fp->GraphicalItems() )
                    {
                        if( gi && ( gi->GetLayer() == F_Fab || gi->GetLayer() == B_Fab ) )
                            mergeBox( gi->GetBoundingBox() );
                    }
                    if( !hasTight )
                        tightBb = fp->GetBoundingBox( false );

                    if( tightBb.GetWidth() > 0 || tightBb.GetHeight() > 0 )
                    {
                        const float x0 = static_cast<float>( tightBb.GetLeft() * biuScale3d );
                        const float x1 = static_cast<float>( tightBb.GetRight() * biuScale3d );
                        const float y0 = static_cast<float>( -tightBb.GetBottom() * biuScale3d );
                        const float y1 = static_cast<float>( -tightBb.GetTop() * biuScale3d );
                        const float spanMin = std::min( std::abs( x1 - x0 ), std::abs( y1 - y0 ) );
                        const float minH3d  = static_cast<float>( pcbIUScale.mmToIU( 0.28 ) * biuScale3d );
                        const float maxH3d  = std::min( defaultFpH * 0.7f,
                                                        static_cast<float>( pcbIUScale.mmToIU( 1.0 ) * biuScale3d ) );
                        const float fpH     = std::clamp( spanMin * 0.45f, minH3d, std::max( minH3d, maxH3d ) );
                        const float zA = fp->IsFlipped() ? ( zBotSurface - fpH ) : ( zTopSurface + zLift * 0.5f );
                        const float zB = fp->IsFlipped() ? ( zBotSurface - zLift * 0.5f ) : ( zTopSurface + fpH );
                        expandPt( x0, y0, zA );
                        expandPt( x1, y1, zB );
                    }
                }

                if( hasBox )
                {
                    // Razor-tight clearance (~0.04 mm) so dense 0402/0201 neighbors are never obscured
                    const float padXY = static_cast<float>( pcbIUScale.mmToIU( 0.04 ) * biuScale3d );
                    const float padZ  = static_cast<float>( pcbIUScale.mmToIU( 0.03 ) * biuScale3d );
                    fpBoxes.push_back( { minX - padXY, minY - padXY, minZ - padZ,
                                         maxX + padXY, maxY + padXY, maxZ + padZ, isCpFp } );
                }
            }

            if( hasCrossProbe && !m_boardAdapter.GetCrossProbedNetCodes().empty() )
            {
                for( const PAD* pad : fp->Pads() )
                {
                    if( !pad || !m_boardAdapter.IsNetCrossProbed( pad->GetNetCode() ) )
                        continue;

                    const BOX2I pbox = pad->GetBoundingBox();
                    const float x0   = static_cast<float>( pbox.GetLeft() * biuScale3d ) - zLift;
                    const float x1   = static_cast<float>( pbox.GetRight() * biuScale3d ) + zLift;
                    const float y0   = static_cast<float>( -pbox.GetBottom() * biuScale3d ) - zLift;
                    const float y1   = static_cast<float>( -pbox.GetTop() * biuScale3d ) + zLift;
                    const bool onTop = pad->IsOnLayer( F_Cu );
                    const bool onBot = pad->IsOnLayer( B_Cu );
                    const float pMinZ = onBot ? ( zBotSurface - zLift * 2.5f ) : ( zTopSurface );
                    const float pMaxZ = onTop ? ( zTopSurface + zLift * 2.5f ) : ( zBotSurface );
                    padBoxes.push_back( { x0, y0, pMinZ, x1, y1, pMaxZ, true } );
                }
            }
        }

        const bool hasNetTracks = hasCrossProbe && !m_boardAdapter.GetCrossProbedNetCodes().empty();

        if( !fpBoxes.empty() || !padBoxes.empty() || hasNetTracks )
        {
            glPushAttrib( GL_ENABLE_BIT | GL_LINE_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT );
            glDisable( GL_LIGHTING );
            glDisable( GL_TEXTURE_2D );
            glEnable( GL_BLEND );
            glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
            glDepthFunc( GL_LEQUAL );

            auto drawWireBox = []( const BoxDraw3D& b )
            {
                const float x0 = b.minX, x1 = b.maxX;
                const float y0 = b.minY, y1 = b.maxY;
                const float z0 = b.minZ, z1 = b.maxZ;
                glBegin( GL_LINES );
                glVertex3f( x0, y0, z0 ); glVertex3f( x1, y0, z0 );
                glVertex3f( x1, y0, z0 ); glVertex3f( x1, y1, z0 );
                glVertex3f( x1, y1, z0 ); glVertex3f( x0, y1, z0 );
                glVertex3f( x0, y1, z0 ); glVertex3f( x0, y0, z0 );

                glVertex3f( x0, y0, z1 ); glVertex3f( x1, y0, z1 );
                glVertex3f( x1, y0, z1 ); glVertex3f( x1, y1, z1 );
                glVertex3f( x1, y1, z1 ); glVertex3f( x0, y1, z1 );
                glVertex3f( x0, y1, z1 ); glVertex3f( x0, y0, z1 );

                glVertex3f( x0, y0, z0 ); glVertex3f( x0, y0, z1 );
                glVertex3f( x1, y0, z0 ); glVertex3f( x1, y0, z1 );
                glVertex3f( x1, y1, z0 ); glVertex3f( x1, y1, z1 );
                glVertex3f( x0, y1, z0 ); glVertex3f( x0, y1, z1 );
                glEnd();
            };

            auto drawFillFaces = []( const BoxDraw3D& b )
            {
                const float x0 = b.minX, x1 = b.maxX;
                const float y0 = b.minY, y1 = b.maxY;
                const float z0 = b.minZ, z1 = b.maxZ;
                glBegin( GL_QUADS );
                // Top & bottom
                glVertex3f( x0, y0, z1 ); glVertex3f( x1, y0, z1 ); glVertex3f( x1, y1, z1 ); glVertex3f( x0, y1, z1 );
                glVertex3f( x0, y1, z0 ); glVertex3f( x1, y1, z0 ); glVertex3f( x1, y0, z0 ); glVertex3f( x0, y0, z0 );
                // 4 sides
                glVertex3f( x0, y0, z0 ); glVertex3f( x1, y0, z0 ); glVertex3f( x1, y0, z1 ); glVertex3f( x0, y0, z1 );
                glVertex3f( x1, y0, z0 ); glVertex3f( x1, y1, z0 ); glVertex3f( x1, y1, z1 ); glVertex3f( x1, y0, z1 );
                glVertex3f( x1, y1, z0 ); glVertex3f( x0, y1, z0 ); glVertex3f( x0, y1, z1 ); glVertex3f( x1, y1, z1 );
                glVertex3f( x0, y1, z0 ); glVertex3f( x0, y0, z0 ); glVertex3f( x0, y0, z1 ); glVertex3f( x0, y1, z1 );
                glEnd();
            };

            if( !padBoxes.empty() )
            {
                glDepthMask( GL_FALSE );
                glColor4f( 1.00f, 0.78f, 0.06f, 0.34f );
                for( const auto& b : padBoxes )
                    drawFillFaces( b );

                glLineWidth( 2.8f );
                glColor4f( 1.00f, 0.90f, 0.16f, 1.00f );
                for( const auto& b : padBoxes )
                    drawWireBox( b );
                glDepthMask( GL_TRUE );
            }

            if( hasNetTracks )
            {
                glLineWidth( 3.6f );
                glColor4f( 1.00f, 0.84f, 0.08f, 0.98f );
                glBegin( GL_LINES );
                for( const PCB_TRACK* tr : brd->Tracks() )
                {
                    if( !tr || !m_boardAdapter.IsNetCrossProbed( tr->GetNetCode() ) )
                        continue;

                    const PCB_LAYER_ID layer = tr->GetLayer();
                    if( layer == F_Cu || layer == B_Cu )
                    {
                        const float zt = ( layer == B_Cu ) ? ( zBotSurface - zLift * 1.4f )
                                                           : ( zTopSurface + zLift * 1.4f );
                        const VECTOR2I p0 = tr->GetStart();
                        const VECTOR2I p1 = tr->GetEnd();
                        glVertex3f( static_cast<float>( p0.x * biuScale3d ),
                                    static_cast<float>( -p0.y * biuScale3d ), zt );
                        glVertex3f( static_cast<float>( p1.x * biuScale3d ),
                                    static_cast<float>( -p1.y * biuScale3d ), zt );
                    }
                    else if( tr->Type() == PCB_VIA_T )
                    {
                        const VECTOR2I pos = tr->GetPosition();
                        const float vx = static_cast<float>( pos.x * biuScale3d );
                        const float vy = static_cast<float>( -pos.y * biuScale3d );
                        glVertex3f( vx, vy, zBotSurface - zLift * 2.0f );
                        glVertex3f( vx, vy, zTopSurface + zLift * 2.0f );
                    }
                }
                glEnd();
            }

            if( !fpBoxes.empty() )
            {
                glDepthMask( GL_FALSE );
                // Pass 1: Visible glowing amber-gold volume + crisp wireframe
                for( const auto& b : fpBoxes )
                {
                    if( b.crossProbed )
                        glColor4f( 1.00f, 0.78f, 0.06f, 0.24f );
                    else
                        glColor4f( 1.00f, 0.82f, 0.10f, 0.20f );
                    drawFillFaces( b );
                }
                glLineWidth( 3.2f );
                for( const auto& b : fpBoxes )
                {
                    if( b.crossProbed )
                        glColor4f( 1.00f, 0.90f, 0.16f, 1.00f );
                    else
                        glColor4f( 1.00f, 0.86f, 0.14f, 0.96f );
                    drawWireBox( b );
                }

                // Pass 2: Subtle X-ray outline behind tall neighbors so hidden targets remain easy to spot
                glDepthFunc( GL_GREATER );
                glLineWidth( 1.8f );
                for( const auto& b : fpBoxes )
                {
                    glColor4f( 1.00f, 0.78f, 0.08f, b.crossProbed ? 0.42f : 0.30f );
                    drawWireBox( b );
                }
                glDepthFunc( GL_LEQUAL );
                glDepthMask( GL_TRUE );
            }

            glPopAttrib();
        }
    }

    // Render Lixteen interactive 3D measurement overlay
    if( m_boardAdapter.IsMeasureModeActive() && m_boardAdapter.HasMeasureStart() )
    {
        const SFVEC3F p0    = m_boardAdapter.GetMeasureStart3d();
        const SFVEC3F p1    = m_boardAdapter.GetMeasureEnd3d();
        const float   bodyT = std::max( 0.012f, m_boardAdapter.GetBoardBodyThickness() );
        const float   tick  = std::max( 0.014f, bodyT * 0.45f );

        glPushAttrib( GL_ENABLE_BIT | GL_LINE_BIT | GL_POINT_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT );
        glDisable( GL_LIGHTING );
        glDisable( GL_TEXTURE_2D );
        glEnable( GL_BLEND );
        glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
        glDisable( GL_DEPTH_TEST );

        auto drawCross3D = [&]( const SFVEC3F& pt )
        {
            glBegin( GL_LINES );
            glVertex3f( pt.x - tick, pt.y, pt.z ); glVertex3f( pt.x + tick, pt.y, pt.z );
            glVertex3f( pt.x, pt.y - tick, pt.z ); glVertex3f( pt.x, pt.y + tick, pt.z );
            glVertex3f( pt.x, pt.y, pt.z - tick ); glVertex3f( pt.x, pt.y, pt.z + tick );
            glEnd();
        };

        glLineWidth( 2.2f );
        glColor4f( 0.12f, 0.90f, 1.00f, 0.98f );
        drawCross3D( p0 );

        if( m_boardAdapter.HasMeasureEnd() )
        {
            // Orthogonal ΔX / ΔY / ΔZ guide projections
            glLineWidth( 1.5f );
            glColor4f( 0.25f, 0.85f, 1.00f, 0.55f );
            glBegin( GL_LINE_STRIP );
            glVertex3f( p0.x, p0.y, p0.z );
            glVertex3f( p1.x, p0.y, p0.z );
            glVertex3f( p1.x, p1.y, p0.z );
            glVertex3f( p1.x, p1.y, p1.z );
            glEnd();

            // Primary 3D distance ruler segment
            glLineWidth( 3.2f );
            glColor4f( 1.00f, 0.72f, 0.08f, 0.98f );
            glBegin( GL_LINES );
            glVertex3f( p0.x, p0.y, p0.z );
            glVertex3f( p1.x, p1.y, p1.z );
            glEnd();

            glLineWidth( 2.2f );
            glColor4f( 1.00f, 0.78f, 0.16f, 0.98f );
            drawCross3D( p1 );
        }

        glPopAttrib();
    }

    // Render Grid
    if( cfg.grid_type != GRID3D_TYPE::NONE )
    {
        glDisable( GL_LIGHTING );

        if( glIsList( m_grid ) )
            glCallList( m_grid );

        glEnable( GL_LIGHTING );
    }

    // Render 3D arrows
    if( cfg.show_navigator )
        m_spheres_gizmo->render3dSpheresGizmo( m_camera.GetRotationMatrix() );

    // Return back to the original viewport (this is important if we want
    // to take a screenshot after the render)
    glViewport( 0, 0, m_windowSize.x, m_windowSize.y );

    return false;
}


bool RENDER_3D_OPENGL::initializeOpenGL()
{
    glEnable( GL_LINE_SMOOTH );
    glShadeModel( GL_SMOOTH );

    // 4-byte pixel alignment
    glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );

    // Initialize the open GL texture to draw the filled semi-circle of the segments
    IMAGE* circleImage = new IMAGE( SIZE_OF_CIRCLE_TEXTURE, SIZE_OF_CIRCLE_TEXTURE );

    if( !circleImage )
        return false;

    unsigned int circleRadius = ( SIZE_OF_CIRCLE_TEXTURE / 2 ) - 4;

    circleImage->CircleFilled( ( SIZE_OF_CIRCLE_TEXTURE / 2 ) - 0,
                               ( SIZE_OF_CIRCLE_TEXTURE / 2 ) - 0,
                               circleRadius,
                               0xFF );

    IMAGE* circleImageBlured = new IMAGE( circleImage->GetWidth(), circleImage->GetHeight() );

    circleImageBlured->EfxFilter_SkipCenter( circleImage, IMAGE_FILTER::GAUSSIAN_BLUR, circleRadius - 8 );

    m_circleTexture = OglLoadTexture( *circleImageBlured );

    delete circleImageBlured;
    circleImageBlured = nullptr;

    delete circleImage;
    circleImage = nullptr;

    init_lights();

    // Use this mode if you want see the triangle lines (debug proposes)
    //glPolygonMode( GL_FRONT_AND_BACK,  GL_LINE );
    m_canvasInitialized = true;

    return true;
}


void RENDER_3D_OPENGL::setArrowMaterial()
{
    glEnable( GL_COLOR_MATERIAL );
    glColorMaterial( GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE );

    const SFVEC4F ambient  = SFVEC4F( 0.0f, 0.0f, 0.0f, 1.0f );
    const SFVEC4F diffuse  = SFVEC4F( 0.0f, 0.0f, 0.0f, 1.0f );
    const SFVEC4F emissive = SFVEC4F( 0.0f, 0.0f, 0.0f, 1.0f );
    const SFVEC4F specular = SFVEC4F( 0.1f, 0.1f, 0.1f, 1.0f );

    glMaterialfv( GL_FRONT_AND_BACK, GL_SPECULAR, &specular.r );
    glMaterialf( GL_FRONT_AND_BACK, GL_SHININESS, 96.0f );

    glMaterialfv( GL_FRONT_AND_BACK, GL_AMBIENT,  &ambient.r );
    glMaterialfv( GL_FRONT_AND_BACK, GL_DIFFUSE,  &diffuse.r );
    glMaterialfv( GL_FRONT_AND_BACK, GL_EMISSION, &emissive.r );
}


bool RENDER_3D_OPENGL::IsLayerDisplayListReady( int aLayer3D ) const
{
    auto hasPcbLayer = [&]( PCB_LAYER_ID aId ) -> bool
    {
        auto it = m_layers.find( aId );
        return it != m_layers.end() && it->second != nullptr;
    };

    switch( aLayer3D )
    {
    case LAYER_3D_COPPER_TOP:        return hasPcbLayer( F_Cu );
    case LAYER_3D_COPPER_BOTTOM:     return hasPcbLayer( B_Cu );
    case LAYER_3D_SILKSCREEN_TOP:    return hasPcbLayer( F_SilkS );
    case LAYER_3D_SILKSCREEN_BOTTOM: return hasPcbLayer( B_SilkS );
    case LAYER_3D_SOLDERMASK_TOP:    return hasPcbLayer( F_Mask );
    case LAYER_3D_SOLDERMASK_BOTTOM: return hasPcbLayer( B_Mask );
    case LAYER_3D_SOLDERPASTE:       return hasPcbLayer( F_Paste ) && hasPcbLayer( B_Paste );
    case LAYER_3D_ADHESIVE:          return hasPcbLayer( F_Adhes ) && hasPcbLayer( B_Adhes );
    default:                         return false;
    }
}


void RENDER_3D_OPENGL::Clear3dModelCache()
{
    for( auto& [ name, ptr ] : m_3dModelMap )
        delete ptr;

    m_3dModelMap.clear();
    m_hasCachedModelsMaterialMode = false;
}


void RENDER_3D_OPENGL::freeAllLists( bool aPreserve3dModels )
{
#define DELETE_AND_FREE( ptr ) \
    {                          \
        delete ptr;            \
        ptr = nullptr;         \
    }                          \

#define DELETE_AND_FREE_MAP( map )        \
    {                                     \
        for( auto& [ layer, ptr ] : map ) \
            delete ptr;                   \
                                          \
        map.clear();                      \
    }

    if( m_canvasInitialized && glIsList( m_grid ) )
        glDeleteLists( m_grid, 1 );

    m_grid = 0;

    DELETE_AND_FREE_MAP( m_layers )

    DELETE_AND_FREE( m_platedPadsFront )
    DELETE_AND_FREE( m_platedPadsBack )
    DELETE_AND_FREE( m_offboardPadsFront )
    DELETE_AND_FREE( m_offboardPadsBack )

    DELETE_AND_FREE_MAP( m_outerLayerHoles )
    DELETE_AND_FREE_MAP( m_innerLayerHoles )

    for( TRIANGLE_DISPLAY_LIST* list : m_triangles )
        delete list;

    m_triangles.clear();

    if( !aPreserve3dModels )
    {
        DELETE_AND_FREE_MAP( m_3dModelMap )
        m_hasCachedModelsMaterialMode = false;
    }

    m_3dModelMatrixMap.clear();

    DELETE_AND_FREE( m_board )
    DELETE_AND_FREE( m_boardWithHoles )
    DELETE_AND_FREE( m_postMachinePlugs )
    DELETE_AND_FREE( m_antiBoard )

    DELETE_AND_FREE( m_outerThroughHoles )
    DELETE_AND_FREE( m_outerViaThroughHoles )
    DELETE_AND_FREE( m_outerThroughHoleRings )

    DELETE_AND_FREE( m_microviaHoles )
    DELETE_AND_FREE( m_padHoles )
    DELETE_AND_FREE( m_viaFrontCover )
    DELETE_AND_FREE( m_viaBackCover )
}


void RENDER_3D_OPENGL::renderSolderMaskLayer( PCB_LAYER_ID aLayerID, float aZPos,
                                              bool aShowThickness, bool aSkipRenderHoles )
{
    wxASSERT( (aLayerID == B_Mask) || (aLayerID == F_Mask) );

    if( m_board )
    {
        OPENGL_RENDER_LIST* solder_mask = m_layers[ aLayerID ];
        OPENGL_RENDER_LIST* via_holes = aSkipRenderHoles ? nullptr : m_outerThroughHoles;

        if( via_holes )
            via_holes->ApplyScalePosition( aZPos, m_boardAdapter.GetNonCopperLayerThickness() );

        m_board->ApplyScalePosition( aZPos, m_boardAdapter.GetNonCopperLayerThickness() );

        setLayerMaterial( aLayerID );
        m_board->SetItIsTransparent( true );
        m_board->DrawCulled( aShowThickness, solder_mask, via_holes );

        if( aLayerID == F_Mask && m_viaFrontCover )
        {
            m_viaFrontCover->ApplyScalePosition( aZPos, 4 * m_boardAdapter.GetNonCopperLayerThickness() );
            m_viaFrontCover->DrawTop();
        }
        else if( aLayerID == B_Mask && m_viaBackCover )
        {
            m_viaBackCover->ApplyScalePosition( aZPos, 4 * m_boardAdapter.GetNonCopperLayerThickness() );
            m_viaBackCover->DrawBot();
        }
    }
}


void RENDER_3D_OPENGL::get3dModelsSelected( std::list<MODELTORENDER> &aDstRenderList, bool aGetTop,
                                            bool aGetBot, bool aRenderTransparentOnly,
                                            bool aRenderSelectedOnly )
{
    wxASSERT( ( aGetTop == true ) || ( aGetBot == true ) );

    if( !m_boardAdapter.GetBoard() )
        return;

    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS& cfg = m_boardAdapter.m_Cfg->m_Render;

    // Go for all footprints
    for( FOOTPRINT* fp : m_boardAdapter.GetBoard()->Footprints() )
    {
        bool highlight = false;

        if( m_boardAdapter.m_IsBoardView )
        {
            if( fp->IsSelected() || m_boardAdapter.IsFootprintCrossProbed( fp ) )
                highlight = true;

            if( cfg.highlight_on_rollover && fp == m_currentRollOverItem )
                highlight = true;

            if( aRenderSelectedOnly != highlight )
                continue;
        }

        if( !fp->Models().empty() )
        {
            if( m_boardAdapter.IsFootprintShown( fp ) )
            {
                const bool isFlipped = fp->IsFlipped();

                if( aGetTop == !isFlipped || aGetBot == isFlipped )
                    get3dModelsFromFootprint( aDstRenderList, fp, aRenderTransparentOnly,
                                              highlight );
            }
        }
    }
}


void RENDER_3D_OPENGL::get3dModelsFromFootprint( std::list<MODELTORENDER> &aDstRenderList,
                                                 const FOOTPRINT* aFootprint,
                                                 bool aRenderTransparentOnly, bool aIsSelected )
{
    if( !aFootprint->Models().empty() )
    {
        const double zpos = m_boardAdapter.GetFootprintZPos( aFootprint->IsFlipped() );

        VECTOR2I pos = aFootprint->GetPosition();

        glm::mat4 fpMatrix( 1.0f );

        if( m_boardAdapter.IsRigidFlexActive() )
        {
            const auto&  solver     = m_boardAdapter.GetRigidFlexSolver();
            const double mmTo3du    = pcbIUScale.mmToIU( 1.0 ) * m_boardAdapter.BiuTo3dUnits();
            const double defThickMm = ( mmTo3du > 1e-9 )
                                              ? ( m_boardAdapter.GetBoardBodyThickness() / mmTo3du )
                                              : 1.60;
            const double fpXmm      = pcbIUScale.IUTomm( pos.x );
            const double fpYmm      = pcbIUScale.IUTomm( pos.y );
            const double localTmm   = solver.LocalBoardThicknessMm( fpXmm, fpYmm, defThickMm );
            const double surfaceZmm = aFootprint->IsFlipped() ? ( -localTmm * 0.5 ) : ( localTmm * 0.5 );
            const auto   frame      = solver.EvalFrameMm( fpXmm, fpYmm );

            const float px = static_cast<float>( ( frame.pos.x + surfaceZmm * frame.basisZ.x ) * mmTo3du );
            const float py = static_cast<float>( -( frame.pos.y + surfaceZmm * frame.basisZ.y ) * mmTo3du );
            const float pz = static_cast<float>( ( frame.pos.z + surfaceZmm * frame.basisZ.z ) * mmTo3du );

            // Right-handed basis mapping KiCad 2D (+X right, -Y up, +Z top) into 3DU space
            fpMatrix[0] = glm::vec4( static_cast<float>( frame.basisX.x ),
                                     static_cast<float>( -frame.basisX.y ),
                                     static_cast<float>( frame.basisX.z ), 0.0f );
            fpMatrix[1] = glm::vec4( static_cast<float>( -frame.basisY.x ),
                                     static_cast<float>( frame.basisY.y ),
                                     static_cast<float>( -frame.basisY.z ), 0.0f );
            fpMatrix[2] = glm::vec4( static_cast<float>( frame.basisZ.x ),
                                     static_cast<float>( -frame.basisZ.y ),
                                     static_cast<float>( frame.basisZ.z ), 0.0f );
            fpMatrix[3] = glm::vec4( px, py, pz, 1.0f );
        }
        else
        {
            fpMatrix = glm::translate( fpMatrix, SFVEC3F( pos.x * m_boardAdapter.BiuTo3dUnits(),
                                                          -pos.y * m_boardAdapter.BiuTo3dUnits(),
                                                          zpos ) );
        }

        if( !aFootprint->GetOrientation().IsZero() )
        {
            fpMatrix = glm::rotate( fpMatrix, (float) aFootprint->GetOrientation().AsRadians(),
                                    SFVEC3F( 0.0f, 0.0f, 1.0f ) );
        }

        if( aFootprint->IsFlipped() )
        {
            fpMatrix = glm::rotate( fpMatrix, glm::pi<float>(), SFVEC3F( 0.0f, 1.0f, 0.0f ) );
            fpMatrix = glm::rotate( fpMatrix, glm::pi<float>(), SFVEC3F( 0.0f, 0.0f, 1.0f ) );
        }

        double modelunit_to_3d_units_factor = m_boardAdapter.BiuTo3dUnits() * UNITS3D_TO_UNITSPCB;

        fpMatrix = glm::scale( fpMatrix, SFVEC3F( modelunit_to_3d_units_factor ) );

        // Get the list of model files for this model
        for( const FP_3DMODEL& sM : aFootprint->Models() )
        {
            if( !sM.m_Show || sM.m_Filename.empty() )
                continue;

            // Check if the model is present in our cache map
            auto cache_i = m_3dModelMap.find( sM.m_Filename );

            if( cache_i == m_3dModelMap.end() )
                continue;

            if( const MODEL_3D* modelPtr = cache_i->second )
            {
                bool opaque = sM.m_Opacity >= 1.0;

                if( ( !aRenderTransparentOnly && modelPtr->HasOpaqueMeshes() && opaque ) ||
                    ( aRenderTransparentOnly && ( modelPtr->HasTransparentMeshes() || !opaque ) ) )
                {
                    glm::mat4 modelworldMatrix = fpMatrix;

                    const SFVEC3F offset = SFVEC3F( sM.m_Offset.x, sM.m_Offset.y, sM.m_Offset.z );
                    const SFVEC3F rotation = SFVEC3F( sM.m_Rotation.x, sM.m_Rotation.y,
                                                      sM.m_Rotation.z );
                    const SFVEC3F scale = SFVEC3F( sM.m_Scale.x, sM.m_Scale.y, sM.m_Scale.z );

                    std::vector<float> key = { offset.x, offset.y, offset.z,
                                               rotation.x, rotation.y, rotation.z,
                                               scale.x, scale.y, scale.z };

                    auto it = m_3dModelMatrixMap.find( key );

                    if( it != m_3dModelMatrixMap.end() )
                    {
                        modelworldMatrix *= it->second;
                    }
                    else
                    {
                        glm::mat4 mtx( 1.0f );
                        mtx = glm::translate( mtx, offset );
                        mtx = glm::rotate( mtx, glm::radians( -rotation.z ), { 0.0f, 0.0f, 1.0f } );
                        mtx = glm::rotate( mtx, glm::radians( -rotation.y ), { 0.0f, 1.0f, 0.0f } );
                        mtx = glm::rotate( mtx, glm::radians( -rotation.x ), { 1.0f, 0.0f, 0.0f } );
                        mtx = glm::scale( mtx, scale );
                        m_3dModelMatrixMap[ key ] = mtx;

                        modelworldMatrix *= mtx;
                    }

                    aDstRenderList.emplace_back( modelworldMatrix, modelPtr,
                                                 aRenderTransparentOnly ? sM.m_Opacity : 1.0f,
                                                 aRenderTransparentOnly,
                                                 aFootprint->IsSelected() || aIsSelected );
                }
            }
        }
    }
}


void RENDER_3D_OPENGL::renderOpaqueModels( const glm::mat4 &aCameraViewMatrix )
{
    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS& cfg = m_boardAdapter.m_Cfg->m_Render;

    SFVEC3F selColor = m_boardAdapter.GetColor( cfg.opengl_selection_color );
    // Upgrade legacy KiCad pure-green (0,1,0) saved configs to vivid amber-gold so highlighted
    // parts stand out clearly against green soldermask.
    if( selColor.r < 0.05f && selColor.g > 0.95f && selColor.b < 0.05f )
        selColor = SFVEC3F( 1.00f, 0.80f, 0.06f );

    glPushMatrix();

    std::list<MODELTORENDER> renderList;

    if( m_boardAdapter.m_IsBoardView )
    {
        renderList.clear();

        get3dModelsSelected( renderList, true, true, false, true );

        if( !renderList.empty() )
        {
            MODEL_3D::BeginDrawMulti( false );

            for( const MODELTORENDER& mtr : renderList )
                renderModel( aCameraViewMatrix, mtr, selColor, nullptr );

            MODEL_3D::EndDrawMulti();
        }
    }

    renderList.clear();
    get3dModelsSelected( renderList, true, true, false, false );

    if( !renderList.empty() )
    {
        MODEL_3D::BeginDrawMulti( true );

        for( const MODELTORENDER& mtr : renderList )
            renderModel( aCameraViewMatrix, mtr, selColor, nullptr );

        MODEL_3D::EndDrawMulti();
    }

    glPopMatrix();
}


void RENDER_3D_OPENGL::renderTransparentModels( const glm::mat4 &aCameraViewMatrix )
{
    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS& cfg = m_boardAdapter.m_Cfg->m_Render;

    SFVEC3F selColor = m_boardAdapter.GetColor( cfg.opengl_selection_color );
    // Upgrade legacy KiCad pure-green (0,1,0) saved configs to vivid amber-gold so highlighted
    // parts stand out clearly against green soldermask.
    if( selColor.r < 0.05f && selColor.g > 0.95f && selColor.b < 0.05f )
        selColor = SFVEC3F( 1.00f, 0.80f, 0.06f );

    std::list<MODELTORENDER> renderListModels; // do not clear it until this function returns

    if( m_boardAdapter.m_IsBoardView )
    {
        // Get Transparent Selected
        get3dModelsSelected( renderListModels, true, true, true, true );
    }

    // Get Transparent Not Selected
    get3dModelsSelected( renderListModels, true, true, true, false );

    if( renderListModels.empty() )
        return;

    std::vector<std::pair<const MODELTORENDER *, float>> transparentModelList;

    transparentModelList.reserve( renderListModels.size() );

    // Calculate the distance to the camera for each model
    const SFVEC3F &cameraPos = m_camera.GetPos();

    for( const MODELTORENDER& mtr : renderListModels )
    {
        const BBOX_3D& bBox = mtr.m_model->GetBBox();
        const SFVEC3F& bBoxCenter = bBox.GetCenter();
        const SFVEC3F bBoxWorld = mtr.m_modelWorldMat * glm::vec4( bBoxCenter, 1.0f );

        const float distanceToCamera = glm::length( cameraPos - bBoxWorld );

        transparentModelList.emplace_back( &mtr, distanceToCamera );
    }

    // Sort from back to front
    std::sort( transparentModelList.begin(), transparentModelList.end(),
            [&]( std::pair<const MODELTORENDER *, float>& a,
                 std::pair<const MODELTORENDER *, float>& b )
            {
                if( a.second != b.second )
                    return a.second > b.second;

                return a.first > b.first;   // use pointers as a last resort
            } );

    // Start rendering calls
    glPushMatrix();

    bool isUsingColorInformation = !( transparentModelList.begin()->first->m_isSelected &&
                                      m_boardAdapter.m_IsBoardView );

    MODEL_3D::BeginDrawMulti( isUsingColorInformation );

    for( const std::pair<const MODELTORENDER *, float>& mtr : transparentModelList )
    {
        if( m_boardAdapter.m_IsBoardView )
        {
            // Toggle between using model color or the select color
            if( !isUsingColorInformation && !mtr.first->m_isSelected )
            {
                isUsingColorInformation = true;

                glEnableClientState( GL_COLOR_ARRAY );
                glEnableClientState( GL_TEXTURE_COORD_ARRAY );
                glEnable( GL_COLOR_MATERIAL );
            }
            else if( isUsingColorInformation && mtr.first->m_isSelected )
            {
                isUsingColorInformation = false;

                glDisableClientState( GL_COLOR_ARRAY );
                glDisableClientState( GL_TEXTURE_COORD_ARRAY );
                glDisable( GL_COLOR_MATERIAL );
            }
        }

        // Render model, sort each individuall material group
        // by passing cameraPos
        renderModel( aCameraViewMatrix, *mtr.first, selColor, &cameraPos );
    }

    MODEL_3D::EndDrawMulti();

    glPopMatrix();
}


void RENDER_3D_OPENGL::renderModel( const glm::mat4 &aCameraViewMatrix,
                                    const MODELTORENDER &aModelToRender,
                                    const SFVEC3F &aSelColor, const SFVEC3F *aCameraWorldPos )
{
    EDA_3D_VIEWER_SETTINGS::RENDER_SETTINGS& cfg = m_boardAdapter.m_Cfg->m_Render;

    const glm::mat4 modelviewMatrix = aCameraViewMatrix * aModelToRender.m_modelWorldMat;

    glLoadMatrixf( glm::value_ptr( modelviewMatrix ) );

    aModelToRender.m_model->Draw( aModelToRender.m_isTransparent, aModelToRender.m_opacity,
                                  aModelToRender.m_isSelected, aSelColor,
                                  &aModelToRender.m_modelWorldMat, aCameraWorldPos );

    if( cfg.show_model_bbox )
    {
        const bool wasBlendEnabled = glIsEnabled( GL_BLEND );

        if( !wasBlendEnabled )
        {
            glEnable( GL_BLEND );
            glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
        }

        glDisable( GL_LIGHTING );

        glLineWidth( 1 );
        aModelToRender.m_model->DrawBboxes();

        glLineWidth( 4 );
        aModelToRender.m_model->DrawBbox();

        glEnable( GL_LIGHTING );

        if( !wasBlendEnabled )
            glDisable( GL_BLEND );
    }
}


void RENDER_3D_OPENGL::generate3dGrid( GRID3D_TYPE aGridType )
{
    if( glIsList( m_grid ) )
        glDeleteLists( m_grid, 1 );

    m_grid = 0;

    if( aGridType == GRID3D_TYPE::NONE )
        return;

    m_grid = glGenLists( 1 );

    if( !glIsList( m_grid ) )
        return;

    glNewList( m_grid, GL_COMPILE );

    glEnable( GL_BLEND );
    glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );

    const double zpos = 0.0;

    // Color of grid lines
    const SFVEC3F gridColor = m_boardAdapter.GetColor( DARKGRAY );

    // Color of grid lines every 5 lines
    const SFVEC3F gridColor_marker = m_boardAdapter.GetColor( LIGHTBLUE );
    const double  scale            = m_boardAdapter.BiuTo3dUnits();
    const GLfloat transparency     = 0.35f;

    double griSizeMM = 0.0;

    switch( aGridType )
    {
    case GRID3D_TYPE::GRID_1MM:   griSizeMM = 1.0;  break;
    case GRID3D_TYPE::GRID_2P5MM: griSizeMM = 2.5;  break;
    case GRID3D_TYPE::GRID_5MM:   griSizeMM = 5.0;  break;
    case GRID3D_TYPE::GRID_10MM:  griSizeMM = 10.0; break;

    default:
    case GRID3D_TYPE::NONE:       return;
    }

    glNormal3f( 0.0, 0.0, 1.0 );

    const VECTOR2I brd_size = m_boardAdapter.GetBoardSize();
    VECTOR2I       brd_center_pos = m_boardAdapter.GetBoardPos();

    brd_center_pos.y = -brd_center_pos.y;

    const int xsize = std::max( brd_size.x, pcbIUScale.mmToIU( 100 ) ) * 1.2;
    const int ysize = std::max( brd_size.y, pcbIUScale.mmToIU( 100 ) ) * 1.2;

    // Grid limits, in 3D units
    double  xmin = ( brd_center_pos.x - xsize / 2 ) * scale;
    double  xmax = ( brd_center_pos.x + xsize / 2 ) * scale;
    double  ymin = ( brd_center_pos.y - ysize / 2 ) * scale;
    double  ymax = ( brd_center_pos.y + ysize / 2 ) * scale;
    double  zmin = pcbIUScale.mmToIU( -50 ) * scale;
    double  zmax = pcbIUScale.mmToIU( 100 ) * scale;

    // Set rasterised line width (min value = 1)
    glLineWidth( 1 );

    // Draw horizontal grid centered on 3D origin (center of the board)
    for( int ii = 0; ; ii++ )
    {
        if( (ii % 5) )
            glColor4f( gridColor.r, gridColor.g, gridColor.b, transparency );
        else
            glColor4f( gridColor_marker.r, gridColor_marker.g, gridColor_marker.b,
                       transparency );

        const int delta = KiROUND( ii * griSizeMM * pcbIUScale.IU_PER_MM );

        if( delta <= xsize / 2 )    // Draw grid lines parallel to X axis
        {
            glBegin( GL_LINES );
            glVertex3f( (brd_center_pos.x + delta) * scale, -ymin, zpos );
            glVertex3f( (brd_center_pos.x + delta) * scale, -ymax, zpos );
            glEnd();

            if( ii != 0 )
            {
                glBegin( GL_LINES );
                glVertex3f( (brd_center_pos.x - delta) * scale, -ymin, zpos );
                glVertex3f( (brd_center_pos.x - delta) * scale, -ymax, zpos );
                glEnd();
            }
        }

        if( delta <= ysize / 2 )    // Draw grid lines parallel to Y axis
        {
            glBegin( GL_LINES );
            glVertex3f( xmin, -( brd_center_pos.y + delta ) * scale, zpos );
            glVertex3f( xmax, -( brd_center_pos.y + delta ) * scale, zpos );
            glEnd();

            if( ii != 0 )
            {
                glBegin( GL_LINES );
                glVertex3f( xmin, -( brd_center_pos.y - delta ) * scale, zpos );
                glVertex3f( xmax, -( brd_center_pos.y - delta ) * scale, zpos );
                glEnd();
            }
        }

        if( ( delta > ysize / 2 ) && ( delta > xsize / 2 ) )
            break;
    }

    // Draw vertical grid on Z axis
    glNormal3f( 0.0, -1.0, 0.0 );

    // Draw vertical grid lines (parallel to Z axis)
    double posy = -brd_center_pos.y * scale;

    for( int ii = 0; ; ii++ )
    {
        if( (ii % 5) )
            glColor4f( gridColor.r, gridColor.g, gridColor.b, transparency );
        else
            glColor4f( gridColor_marker.r, gridColor_marker.g, gridColor_marker.b,
                       transparency );

        const double delta = ii * griSizeMM * pcbIUScale.IU_PER_MM;

        glBegin( GL_LINES );
        xmax = ( brd_center_pos.x + delta ) * scale;

        glVertex3f( xmax, posy, zmin );
        glVertex3f( xmax, posy, zmax );
        glEnd();

        if( ii != 0 )
        {
            glBegin( GL_LINES );
            xmin = ( brd_center_pos.x - delta ) * scale;
            glVertex3f( xmin, posy, zmin );
            glVertex3f( xmin, posy, zmax );
            glEnd();
        }

        if( delta > xsize / 2.0f )
            break;
    }

    // Draw horizontal grid lines on Z axis (parallel to X axis)
    for( int ii = 0; ; ii++ )
    {
        if( ii % 5 )
            glColor4f( gridColor.r, gridColor.g, gridColor.b, transparency );
        else
            glColor4f( gridColor_marker.r, gridColor_marker.g, gridColor_marker.b, transparency );

        const double delta = ii * griSizeMM * pcbIUScale.IU_PER_MM * scale;

        if( delta <= zmax )
        {
            // Draw grid lines on Z axis (positive Z axis coordinates)
            glBegin( GL_LINES );
            glVertex3f( xmin, posy, delta );
            glVertex3f( xmax, posy, delta );
            glEnd();
        }

        if( delta <= -zmin && ( ii != 0 ) )
        {
            // Draw grid lines on Z axis (negative Z axis coordinates)
            glBegin( GL_LINES );
            glVertex3f( xmin, posy, -delta );
            glVertex3f( xmax, posy, -delta );
            glEnd();
        }

        if( ( delta > zmax ) && ( delta > -zmin ) )
            break;
    }

    glDisable( GL_BLEND );

    glEndList();
}


namespace
{

inline SFVEC3F to3duPoint( const lixteen::pcb::Vec3d& aPtMm, double aMmTo3du )
{
    return SFVEC3F( static_cast<float>( aPtMm.x * aMmTo3du ),
                    static_cast<float>( -aPtMm.y * aMmTo3du ),
                    static_cast<float>( aPtMm.z * aMmTo3du ) );
}

inline void emitLitQuad( const SFVEC3F& a0, const SFVEC3F& a1, const SFVEC3F& a2, const SFVEC3F& a3 )
{
    const SFVEC3F u = a1 - a0;
    const SFVEC3F v = a2 - a0;
    SFVEC3F       n = glm::cross( u, v );
    const float   l = glm::length( n );
    if( l > 1e-7f )
        n /= l;
    else
        n = SFVEC3F( 0.0f, 0.0f, 1.0f );

    glNormal3f( n.x, n.y, n.z );
    glVertex3f( a0.x, a0.y, a0.z );
    glVertex3f( a1.x, a1.y, a1.z );
    glVertex3f( a2.x, a2.y, a2.z );
    glVertex3f( a3.x, a3.y, a3.z );
}

void drawBentExtrudedSlab( const lixteen::pcb::RigidFlexBendSolver& aSolver,
                           lixteen::pcb::BendAxisDirection          aAxis,
                           double                                   aMmTo3du,
                           double                                   aX0,
                           double                                   aY0,
                           double                                   aX1,
                           double                                   aY1,
                           double                                   aZBotMm,
                           double                                   aZTopMm,
                           int                                      aSubdivs,
                           float                                    aR,
                           float                                    aG,
                           float                                    aB,
                           float                                    aAlpha )
{
    const double l = std::min( aX0, aX1 );
    const double r = std::max( aX0, aX1 );
    const double t = std::min( aY0, aY1 );
    const double b = std::max( aY0, aY1 );
    if( r - l < 0.02 || b - t < 0.02 )
        return;

    const int steps = std::clamp( aSubdivs, 1, 64 );
    const bool alongX = ( aAxis == lixteen::pcb::BendAxisDirection::AlongX );

    auto pt = [&]( double x, double y, double z ) -> SFVEC3F
    {
        return to3duPoint( aSolver.EvalPointMm( x, y, z ), aMmTo3du );
    };

    glBegin( GL_QUADS );
    for( int i = 0; i < steps; ++i )
    {
        const double u0 = static_cast<double>( i ) / static_cast<double>( steps );
        const double u1 = static_cast<double>( i + 1 ) / static_cast<double>( steps );

        const double xa = alongX ? ( l + ( r - l ) * u0 ) : l;
        const double xb = alongX ? ( l + ( r - l ) * u1 ) : r;
        const double ya = alongX ? t : ( t + ( b - t ) * u0 );
        const double yb = alongX ? b : ( t + ( b - t ) * u1 );

        // Note: in KiCad 2D, y=ya is top (higher 3D Y), y=yb is bottom (lower 3D Y)
        const SFVEC3F t00 = pt( xa, yb, aZTopMm );
        const SFVEC3F t10 = pt( xb, yb, aZTopMm );
        const SFVEC3F t11 = pt( xb, ya, aZTopMm );
        const SFVEC3F t01 = pt( xa, ya, aZTopMm );

        const SFVEC3F b00 = pt( xa, yb, aZBotMm );
        const SFVEC3F b10 = pt( xb, yb, aZBotMm );
        const SFVEC3F b11 = pt( xb, ya, aZBotMm );
        const SFVEC3F b01 = pt( xa, ya, aZBotMm );

        // Top & Bottom faces
        glColor4f( aR, aG, aB, aAlpha );
        emitLitQuad( t00, t10, t11, t01 );
        emitLitQuad( b01, b11, b10, b00 );

        // Slightly darker perimeter edge faces
        glColor4f( aR * 0.78f, aG * 0.78f, aB * 0.78f, aAlpha );
        if( alongX || i == steps - 1 )
            emitLitQuad( b00, b10, t10, t00 );
        if( alongX || i == 0 )
            emitLitQuad( b11, b01, t01, t11 );
        if( !alongX || i == 0 )
            emitLitQuad( b01, b00, t00, t01 );
        if( !alongX || i == steps - 1 )
            emitLitQuad( b10, b11, t11, t10 );
    }
    glEnd();
}

} // namespace


void RENDER_3D_OPENGL::renderRigidFlexStiffenersAndGuides( bool aIncludeFlexTint )
{
    if( !m_boardAdapter.IsRigidFlexActive() )
        return;

    const auto&  cfg       = m_boardAdapter.GetRigidFlexConfig();
    const auto&  solver    = m_boardAdapter.GetRigidFlexSolver();
    const double mmTo3du   = pcbIUScale.mmToIU( 1.0 ) * m_boardAdapter.BiuTo3dUnits();
    const double defThick  = ( mmTo3du > 1e-9 ) ? ( m_boardAdapter.GetBoardBodyThickness() / mmTo3du ) : 1.60;
    const int    subdivs   = solver.HasNonZeroBend() ? std::clamp( cfg.bend_subdivisions, 8, 64 ) : 1;

    glPushAttrib( GL_ENABLE_BIT | GL_LIGHTING_BIT | GL_CURRENT_BIT | GL_LINE_BIT | GL_POLYGON_BIT );
    glEnable( GL_LIGHTING );
    glEnable( GL_COLOR_MATERIAL );
    glColorMaterial( GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE );
    glDisable( GL_CULL_FACE );
    glDisable( GL_TEXTURE_2D );

    // 1. Optional translucent amber PI flex tint when rendering flat KiCad board body
    if( aIncludeFlexTint )
    {
        glEnable( GL_BLEND );
        glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
        glEnable( GL_POLYGON_OFFSET_FILL );
        glPolygonOffset( -1.0f, -2.0f );

        for( const auto& reg : cfg.regions )
        {
            if( reg.kind != lixteen::pcb::RegionKind::Flex )
                continue;
            float r = 0.82f, g = 0.56f, b = 0.11f;
            lixteen::pcb::ParseHexColorRgb( reg.coverlay_color_hex, r, g, b );
            const double halfT = defThick * 0.5 + 0.035;
            drawBentExtrudedSlab( solver, cfg.bend_axis, mmTo3du,
                                  reg.x0_mm, reg.y0_mm, reg.x1_mm, reg.y1_mm,
                                  -halfT, halfT, 1, r, g, b, 0.58f );
        }
        glDisable( GL_POLYGON_OFFSET_FILL );
    }

    // 2. Solid 3D Stiffeners (PI / FR4 / SUS304 / Aluminum / EMI) & 3M PSA
    for( const auto& st : cfg.stiffeners )
    {
        if( !st.enabled )
            continue;
        const bool isPsa = ( st.material == lixteen::pcb::StiffenerMaterial::PSA3M );
        if( isPsa && !cfg.show_psa_3d )
            continue;
        if( !isPsa && !cfg.show_stiffeners_3d )
            continue;

        const auto   sty    = lixteen::pcb::GetStiffenerVisualStyle( st.material );
        const double cx     = 0.5 * ( st.x0_mm + st.x1_mm );
        const double cy     = 0.5 * ( st.y0_mm + st.y1_mm );
        const double hostT  = solver.HasNonZeroBend()
                                      ? solver.LocalBoardThicknessMm( cx, cy, defThick )
                                      : defThick;
        const double stThick = std::clamp( st.thickness_mm, 0.02, 4.0 );
        const double zBot    = ( st.side == lixteen::pcb::BoardSide::Top )
                                       ? ( hostT * 0.5 + 0.015 )
                                       : ( -hostT * 0.5 - stThick - 0.015 );
        const double zTop    = ( st.side == lixteen::pcb::BoardSide::Top )
                                       ? ( hostT * 0.5 + stThick + 0.015 )
                                       : ( -hostT * 0.5 - 0.015 );

        if( sty.alpha < 0.99f )
        {
            glEnable( GL_BLEND );
            glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
        }
        else
        {
            glDisable( GL_BLEND );
        }

        const GLfloat spec[4] = {
            sty.is_metallic ? 0.85f : 0.22f,
            sty.is_metallic ? 0.85f : 0.22f,
            sty.is_metallic ? 0.85f : 0.22f,
            1.0f
        };
        glMaterialfv( GL_FRONT_AND_BACK, GL_SPECULAR, spec );
        glMaterialf( GL_FRONT_AND_BACK, GL_SHININESS, sty.is_metallic ? 64.0f : 18.0f );

        drawBentExtrudedSlab( solver, cfg.bend_axis, mmTo3du,
                              st.x0_mm, st.y0_mm, st.x1_mm, st.y1_mm,
                              zBot, zTop, subdivs,
                              sty.r, sty.g, sty.b, sty.alpha );
    }

    // 3. 3D Bend Axis & Zone Guide Lines
    if( cfg.show_bend_overlay )
    {
        double minX = 0.0, minY = 0.0, maxX = 60.0, maxY = 30.0;
        m_boardAdapter.GetBoardBBoxMm( minX, minY, maxX, maxY );
        const bool   alongX = ( cfg.bend_axis == lixteen::pcb::BendAxisDirection::AlongX );
        const double guideZ = defThick * 0.5 + 0.35;

        glDisable( GL_LIGHTING );
        glEnable( GL_BLEND );
        glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
        glLineWidth( 2.4f );

        auto drawGuideAtAxis = [&]( double aPos, float r, float g, float b )
        {
            glColor4f( r, g, b, 0.92f );
            const SFVEC3F p0 = to3duPoint(
                    alongX ? solver.EvalPointMm( aPos, minY - 2.0, guideZ )
                           : solver.EvalPointMm( minX - 2.0, aPos, guideZ ),
                    mmTo3du );
            const SFVEC3F p1 = to3duPoint(
                    alongX ? solver.EvalPointMm( aPos, maxY + 2.0, guideZ )
                           : solver.EvalPointMm( maxX + 2.0, aPos, guideZ ),
                    mmTo3du );
            glBegin( GL_LINES );
            glVertex3f( p0.x, p0.y, p0.z );
            glVertex3f( p1.x, p1.y, p1.z );
            glEnd();
        };

        if( cfg.curve_profile == lixteen::pcb::BendCurveProfile::FoldLine )
        {
            for( const auto& bl : cfg.bend_lines )
            {
                if( bl.enabled )
                    drawGuideAtAxis( bl.axis_pos_mm, 0.95f, 0.26f, 0.62f );
            }
        }
        else
        {
            for( const auto& sp : solver.ActiveFlexSpans() )
            {
                drawGuideAtAxis( sp.s0_mm, 0.25f, 0.78f, 0.98f );
                drawGuideAtAxis( sp.s1_mm, 0.25f, 0.78f, 0.98f );
            }
        }
    }

    glPopAttrib();
}


void RENDER_3D_OPENGL::renderRigidFlexBentBoardAndCopper( const std::bitset<LAYER_3D_END>& aLayerFlags )
{
    const auto&  cfg      = m_boardAdapter.GetRigidFlexConfig();
    const auto&  solver   = m_boardAdapter.GetRigidFlexSolver();
    const double mmTo3du  = pcbIUScale.mmToIU( 1.0 ) * m_boardAdapter.BiuTo3dUnits();
    const double defThick = ( mmTo3du > 1e-9 ) ? ( m_boardAdapter.GetBoardBodyThickness() / mmTo3du ) : 1.60;
    const bool   alongX   = ( cfg.bend_axis == lixteen::pcb::BendAxisDirection::AlongX );

    double minX = 0.0, minY = 0.0, maxX = 60.0, maxY = 30.0;
    m_boardAdapter.GetBoardBBoxMm( minX, minY, maxX, maxY );
    const double bw = std::max( 2.0, maxX - minX );
    const double bh = std::max( 2.0, maxY - minY );

    glPushAttrib( GL_ENABLE_BIT | GL_LIGHTING_BIT | GL_CURRENT_BIT | GL_POLYGON_BIT );
    glEnable( GL_LIGHTING );
    glEnable( GL_COLOR_MATERIAL );
    glColorMaterial( GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE );
    glDisable( GL_CULL_FACE );
    glDisable( GL_TEXTURE_2D );

    // 1. Subdivided Bent Board Body (clipped cleanly to real board outline SHAPE_POLY_SET)
    if( aLayerFlags.test( LAYER_3D_BOARD ) || aLayerFlags.test( LAYER_3D_SOLDERMASK_TOP ) ||
        aLayerFlags.test( LAYER_3D_SOLDERMASK_BOTTOM ) )
    {
        const SHAPE_POLY_SET& boardPoly = m_boardAdapter.GetBoardPoly();
        const bool            hasPoly   = !boardPoly.IsEmpty();

        const int primarySteps   = std::clamp( cfg.bend_subdivisions * 2, 28, 96 );
        const int secondarySteps = hasPoly ? 24 : 1;
        const int nx             = alongX ? primarySteps : secondarySteps;
        const int ny             = alongX ? secondarySteps : primarySteps;
        const double dx          = bw / static_cast<double>( nx );
        const double dy          = bh / static_cast<double>( ny );

        std::vector<uint8_t> cellInside( static_cast<size_t>( nx * ny ), 1 );
        if( hasPoly )
        {
            for( int iy = 0; iy < ny; ++iy )
            {
                const double cy = minY + ( static_cast<double>( iy ) + 0.5 ) * dy;
                for( int ix = 0; ix < nx; ++ix )
                {
                    const double cx = minX + ( static_cast<double>( ix ) + 0.5 ) * dx;
                    const VECTOR2I ptIu( pcbIUScale.mmToIU( cx ), pcbIUScale.mmToIU( cy ) );
                    cellInside[static_cast<size_t>( iy * nx + ix )] = boardPoly.Contains( ptIu ) ? 1 : 0;
                }
            }
        }

        auto isIn = [&]( int ix, int iy ) -> bool
        {
            if( ix < 0 || ix >= nx || iy < 0 || iy >= ny )
                return false;
            return cellInside[static_cast<size_t>( iy * nx + ix )] != 0;
        };

        auto pt = [&]( double x, double y, double z ) -> SFVEC3F
        {
            return to3duPoint( solver.EvalPointMm( x, y, z ), mmTo3du );
        };

        const SFVEC4F maskTop = m_boardAdapter.m_SolderMaskColorTop;
        const GLfloat spec[4] = { 0.25f, 0.25f, 0.25f, 1.0f };
        glMaterialfv( GL_FRONT_AND_BACK, GL_SPECULAR, spec );
        glMaterialf( GL_FRONT_AND_BACK, GL_SHININESS, 24.0f );

        glBegin( GL_QUADS );
        for( int iy = 0; iy < ny; ++iy )
        {
            const double ya = minY + static_cast<double>( iy ) * dy;
            const double yb = ya + dy;
            const double cy = 0.5 * ( ya + yb );

            for( int ix = 0; ix < nx; ++ix )
            {
                if( !isIn( ix, iy ) )
                    continue;
                const double xa = minX + static_cast<double>( ix ) * dx;
                const double xb = xa + dx;
                const double cx = 0.5 * ( xa + xb );

                const double localT = solver.LocalBoardThicknessMm( cx, cy, defThick );
                const double halfT  = localT * 0.5;
                const bool   isFlex = solver.IsPointInFlexMm( cx, cy );

                float cr = maskTop.r, cg = maskTop.g, cb = maskTop.b;
                if( !solver.LocalSurfaceColorRgb( cx, cy, cr, cg, cb ) )
                {
                    if( isFlex )
                    {
                        cr = 0.82f; cg = 0.56f; cb = 0.11f;
                    }
                }

                const SFVEC3F t00 = pt( xa, yb, halfT );
                const SFVEC3F t10 = pt( xb, yb, halfT );
                const SFVEC3F t11 = pt( xb, ya, halfT );
                const SFVEC3F t01 = pt( xa, ya, halfT );

                const SFVEC3F b00 = pt( xa, yb, -halfT );
                const SFVEC3F b10 = pt( xb, yb, -halfT );
                const SFVEC3F b11 = pt( xb, ya, -halfT );
                const SFVEC3F b01 = pt( xa, ya, -halfT );

                glColor4f( cr, cg, cb, 1.0f );
                emitLitQuad( t00, t10, t11, t01 );
                emitLitQuad( b01, b11, b10, b00 );

                // Emit crisp side walls on board boundaries & rigid-flex step transitions
                const float er = isFlex ? 0.62f : 0.36f;
                const float eg = isFlex ? 0.40f : 0.38f;
                const float eb = isFlex ? 0.05f : 0.26f;
                glColor4f( er, eg, eb, 1.0f );

                if( !isIn( ix - 1, iy ) ||
                    std::abs( solver.LocalBoardThicknessMm( cx - dx, cy, defThick ) - localT ) > 0.15 )
                    emitLitQuad( b01, b00, t00, t01 );
                if( !isIn( ix + 1, iy ) ||
                    std::abs( solver.LocalBoardThicknessMm( cx + dx, cy, defThick ) - localT ) > 0.15 )
                    emitLitQuad( b10, b11, t11, t10 );
                if( !isIn( ix, iy - 1 ) ||
                    std::abs( solver.LocalBoardThicknessMm( cx, cy - dy, defThick ) - localT ) > 0.15 )
                    emitLitQuad( b11, b01, t01, t11 );
                if( !isIn( ix, iy + 1 ) ||
                    std::abs( solver.LocalBoardThicknessMm( cx, cy + dy, defThick ) - localT ) > 0.15 )
                    emitLitQuad( b00, b10, t10, t00 );
            }
        }
        glEnd();
    }

    // 2. Bent Top & Bottom Copper Tracks and Pads (curved cleanly with the substrate!)
    const BOARD* brd = m_boardAdapter.GetBoard();
    if( brd && ( aLayerFlags.test( LAYER_3D_COPPER_TOP ) || aLayerFlags.test( LAYER_3D_COPPER_BOTTOM ) ) )
    {
        const SFVEC4F cuCol   = m_boardAdapter.m_CopperColor;
        const GLfloat spec[4] = { 0.85f, 0.72f, 0.35f, 1.0f };
        glMaterialfv( GL_FRONT_AND_BACK, GL_SPECULAR, spec );
        glMaterialf( GL_FRONT_AND_BACK, GL_SHININESS, 56.0f );
        glColor4f( cuCol.r, cuCol.g, cuCol.b, 1.0f );

        auto pt = [&]( double x, double y, double z ) -> SFVEC3F
        {
            return to3duPoint( solver.EvalPointMm( x, y, z ), mmTo3du );
        };

        glBegin( GL_QUADS );

        // Tracks on F_Cu and B_Cu
        for( const PCB_TRACK* trk : brd->Tracks() )
        {
            if( !trk || trk->Type() == PCB_VIA_T )
                continue;
            const PCB_LAYER_ID lid = trk->GetLayer();
            if( lid == F_Cu && !aLayerFlags.test( LAYER_3D_COPPER_TOP ) )
                continue;
            if( lid == B_Cu && !aLayerFlags.test( LAYER_3D_COPPER_BOTTOM ) )
                continue;
            if( lid != F_Cu && lid != B_Cu )
                continue;

            const double x0 = pcbIUScale.IUTomm( trk->GetStart().x );
            const double y0 = pcbIUScale.IUTomm( trk->GetStart().y );
            const double x1 = pcbIUScale.IUTomm( trk->GetEnd().x );
            const double y1 = pcbIUScale.IUTomm( trk->GetEnd().y );
            const double dx = x1 - x0;
            const double dy = y1 - y0;
            const double len = std::hypot( dx, dy );
            if( len < 0.02 )
                continue;

            const double hw  = std::max( 0.08, pcbIUScale.IUTomm( trk->GetWidth() ) * 0.5 );
            const double px  = -dy / len * hw;
            const double py  =  dx / len * hw;
            const int    seg = std::clamp( static_cast<int>( std::ceil( len / 1.5 ) ), 1, 32 );
            const bool   top = ( lid == F_Cu );

            for( int k = 0; k < seg; ++k )
            {
                const double t0 = static_cast<double>( k ) / static_cast<double>( seg );
                const double t1 = static_cast<double>( k + 1 ) / static_cast<double>( seg );
                const double ax = x0 + dx * t0, ay = y0 + dy * t0;
                const double bx = x0 + dx * t1, by = y0 + dy * t1;
                const double zA = ( top ? 1.0 : -1.0 ) * ( solver.LocalBoardThicknessMm( ax, ay, defThick ) * 0.5 + 0.028 );
                const double zB = ( top ? 1.0 : -1.0 ) * ( solver.LocalBoardThicknessMm( bx, by, defThick ) * 0.5 + 0.028 );

                const SFVEC3F v0 = pt( ax - px, ay - py, zA );
                const SFVEC3F v1 = pt( bx - px, by - py, zB );
                const SFVEC3F v2 = pt( bx + px, by + py, zB );
                const SFVEC3F v3 = pt( ax + px, ay + py, zA );
                if( top )
                    emitLitQuad( v0, v1, v2, v3 );
                else
                    emitLitQuad( v3, v2, v1, v0 );
            }
        }

        // Pads on footprints (including gold fingers & SMD/THT pads)
        for( const FOOTPRINT* fp : brd->Footprints() )
        {
            if( !fp ) continue;
            for( const PAD* pad : fp->Pads() )
            {
                if( !pad ) continue;
                const bool hasTop = pad->IsOnLayer( F_Cu ) && aLayerFlags.test( LAYER_3D_COPPER_TOP );
                const bool hasBot = pad->IsOnLayer( B_Cu ) && aLayerFlags.test( LAYER_3D_COPPER_BOTTOM );
                if( !hasTop && !hasBot ) continue;

                const BOX2I  pb = pad->GetBoundingBox();
                const double l  = pcbIUScale.IUTomm( pb.GetLeft() );
                const double r  = pcbIUScale.IUTomm( pb.GetRight() );
                const double t  = pcbIUScale.IUTomm( pb.GetTop() );
                const double b  = pcbIUScale.IUTomm( pb.GetBottom() );
                const double cx = 0.5 * ( l + r ), cy = 0.5 * ( t + b );
                const double lt = solver.LocalBoardThicknessMm( cx, cy, defThick );

                if( hasTop )
                {
                    const double z = lt * 0.5 + 0.032;
                    emitLitQuad( pt( l, b, z ), pt( r, b, z ), pt( r, t, z ), pt( l, t, z ) );
                }
                if( hasBot )
                {
                    const double z = -lt * 0.5 - 0.032;
                    emitLitQuad( pt( l, t, z ), pt( r, t, z ), pt( r, b, z ), pt( l, b, z ) );
                }
            }
        }

        glEnd();
    }

    glPopAttrib();
}
