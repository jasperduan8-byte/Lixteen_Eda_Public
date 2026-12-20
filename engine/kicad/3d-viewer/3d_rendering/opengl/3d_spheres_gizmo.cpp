/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright 2025, Damjan Prerad <damjanovmail@gmail.com>
 * Copyright (C) The KiCad Developers, see AUTHORS.txt for contributors.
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
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "3d_spheres_gizmo.h"


SPHERES_GIZMO::~SPHERES_GIZMO()
{
    if( m_quadric )
    {
        gluDeleteQuadric( m_quadric );
        m_quadric = nullptr;
    }
}


SPHERES_GIZMO::SPHERES_GIZMO( int aGizmoPosX, int aGizmoPosY )
{
    m_gizmoPosX = aGizmoPosX;
    m_gizmoPosY = aGizmoPosY;

    m_quadric = gluNewQuadric();
    gluQuadricNormals( m_quadric, GLU_SMOOTH );
}


void SPHERES_GIZMO::setViewport( int ax, int ay, int aWidth, int aHeight )
{
    m_viewportX = ax;
    m_viewportY = ay;
    m_viewportW = aWidth;
    m_viewportH = aHeight;
}


std::tuple<int, int, int, int> SPHERES_GIZMO::getViewport() const
{
    return std::make_tuple( m_viewportX, m_viewportY, m_viewportW, m_viewportH );
}


void SPHERES_GIZMO::setGizmoPosition( int ax, int ay )
{
    m_gizmoPosX = ax;
    m_gizmoPosY = ay;
}


void SPHERES_GIZMO::setGizmoMaterial()
{
    glEnable( GL_COLOR_MATERIAL );
    glColorMaterial( GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE );

    const SFVEC4F ambient = SFVEC4F( 0.0f, 0.0f, 0.0f, 1.0f );
    const SFVEC4F diffuse = SFVEC4F( 0.0f, 0.0f, 0.0f, 1.0f );
    const SFVEC4F emissive = SFVEC4F( 0.0f, 0.0f, 0.0f, 1.0f );
    const SFVEC4F specular = SFVEC4F( 0.1f, 0.1f, 0.1f, 1.0f );

    glMaterialfv( GL_FRONT_AND_BACK, GL_SPECULAR, &specular.r );
    glMaterialf( GL_FRONT_AND_BACK, GL_SHININESS, 96.0f );

    glMaterialfv( GL_FRONT_AND_BACK, GL_AMBIENT, &ambient.r );
    glMaterialfv( GL_FRONT_AND_BACK, GL_DIFFUSE, &diffuse.r );
    glMaterialfv( GL_FRONT_AND_BACK, GL_EMISSION, &emissive.r );
}

int SPHERES_GIZMO::getGizmoPixelSize() const
{
    return std::clamp( m_viewportH / 7, 92, 136 );
}


void SPHERES_GIZMO::handleMouseInput( int aMouseX, int aMouseY )
{
    const int smallViewportW = getGizmoPixelSize();
    const int smallViewportH = smallViewportW;

    bool inside = ( aMouseX >= m_gizmoPosX && aMouseX <= m_gizmoPosX + smallViewportW && aMouseY >= m_gizmoPosY
                    && aMouseY <= m_gizmoPosY + smallViewportH );

    if( inside )
    {
        m_ndcX = 2.0f * static_cast<float>( aMouseX - m_gizmoPosX ) / smallViewportW - 1.0f;
        m_ndcY = 2.0f * static_cast<float>( aMouseY - m_gizmoPosY ) / smallViewportH - 1.0f;
    }
    else
    {
        m_ndcX = -1.0f;
        m_ndcY = -1.0f;
    }
}


void SPHERES_GIZMO::render3dSpheresGizmo( glm::mat4 aCameraRotationMatrix )
{
    m_cameraRotationMatrix = aCameraRotationMatrix;
    const float fov        = 60.0f;
    const int   gizmoPx    = getGizmoPixelSize();

    glPushAttrib( GL_ALL_ATTRIB_BITS );
    glDisable( GL_CULL_FACE );
    glDisable( GL_LIGHTING );
    glDisable( GL_DEPTH_TEST );
    glDisable( GL_TEXTURE_2D );
    glEnable( GL_BLEND );
    glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );

    // Square HUD viewport in the bottom-left corner with breathing room
    glViewport( m_gizmoPosX, m_gizmoPosY, gizmoPx, gizmoPx );

    glMatrixMode( GL_PROJECTION );
    glPushMatrix();
    glLoadIdentity();
    gluPerspective( fov, 1.0f, 0.001f, 2.0f * RANGE_SCALE_3D );

    glMatrixMode( GL_MODELVIEW );
    glPushMatrix();
    glLoadIdentity();

    const glm::mat4 TranslationMatrix =
            glm::translate( glm::mat4( 1.0f ), SFVEC3F( 0.0f, 0.0f, -( m_arrowSize * 2.75f ) ) );
    const glm::mat4 ViewMatrix = TranslationMatrix * aCameraRotationMatrix;
    glLoadMatrixf( glm::value_ptr( ViewMatrix ) );

    const glm::vec3 camRight( aCameraRotationMatrix[0][0], aCameraRotationMatrix[1][0],
                              aCameraRotationMatrix[2][0] );
    const glm::vec3 camUp( aCameraRotationMatrix[0][1], aCameraRotationMatrix[1][1],
                           aCameraRotationMatrix[2][1] );

    auto drawBillboardDisc =
            [&]( const glm::vec3& aCenter, float aRadius, const glm::vec4& aColor, int aSegments = 48 )
            {
                glColor4f( aColor.r, aColor.g, aColor.b, aColor.a );
                glBegin( GL_TRIANGLE_FAN );
                glVertex3f( aCenter.x, aCenter.y, aCenter.z );
                for( int i = 0; i <= aSegments; ++i )
                {
                    const float     angle = 2.0f * glm::pi<float>() * static_cast<float>( i ) / aSegments;
                    const glm::vec3 p     = aCenter + ( std::cos( angle ) * camRight + std::sin( angle ) * camUp ) * aRadius;
                    glVertex3f( p.x, p.y, p.z );
                }
                glEnd();
            };

    auto drawBillboardRing =
            [&]( const glm::vec3& aCenter, float aInnerR, float aOuterR, const glm::vec4& aColor,
                 int aSegments = 48 )
            {
                glColor4f( aColor.r, aColor.g, aColor.b, aColor.a );
                glBegin( GL_TRIANGLE_STRIP );
                for( int i = 0; i <= aSegments; ++i )
                {
                    const float     angle = 2.0f * glm::pi<float>() * static_cast<float>( i ) / aSegments;
                    const glm::vec3 dir   = std::cos( angle ) * camRight + std::sin( angle ) * camUp;
                    const glm::vec3 outer = aCenter + dir * aOuterR;
                    const glm::vec3 inner = aCenter + dir * aInnerR;
                    glVertex3f( outer.x, outer.y, outer.z );
                    glVertex3f( inner.x, inner.y, inner.z );
                }
                glEnd();
            };

    // Draw a smooth camera-facing quad stroke inside the local 2D plane of a glyph badge
    auto drawGlyphStroke =
            [&]( const glm::vec3& aCenter, float aHalfW, float aHalfH, float aHalfThick,
                 float aU0, float aV0, float aU1, float aV1, const glm::vec4& aColor )
            {
                const float x0   = aU0 * aHalfW;
                const float y0   = aV0 * aHalfH;
                const float x1   = aU1 * aHalfW;
                const float y1   = aV1 * aHalfH;
                const float dx   = x1 - x0;
                const float dy   = y1 - y0;
                const float dist = std::hypot( dx, dy );
                if( dist < 1e-6f )
                    return;

                const float ux = dx / dist;
                const float uy = dy / dist;
                const float nx = -uy * aHalfThick;
                const float ny = ux * aHalfThick;

                const glm::vec3 p0 = aCenter + camRight * x0 + camUp * y0;
                const glm::vec3 p1 = aCenter + camRight * x1 + camUp * y1;
                const glm::vec3 n  = camRight * nx + camUp * ny;

                glColor4f( aColor.r, aColor.g, aColor.b, aColor.a );
                glBegin( GL_QUADS );
                const glm::vec3 v0 = p0 - n;
                const glm::vec3 v1 = p0 + n;
                const glm::vec3 v2 = p1 + n;
                const glm::vec3 v3 = p1 - n;
                glVertex3f( v0.x, v0.y, v0.z );
                glVertex3f( v1.x, v1.y, v1.z );
                glVertex3f( v2.x, v2.y, v2.z );
                glVertex3f( v3.x, v3.y, v3.z );
                glEnd();

                // Soft round end-caps for Apple SF-Rounded letter precision
                drawBillboardDisc( p0, aHalfThick, aColor, 14 );
                drawBillboardDisc( p1, aHalfThick, aColor, 14 );
            };

    auto drawAxisGlyph =
            [&]( char aAxisChar, const glm::vec3& aCenter, float aDiscR )
            {
                const float     halfW = aDiscR * 0.41f;
                const float     halfH = aDiscR * 0.45f;
                const float     thick = aDiscR * 0.115f;
                const glm::vec4 white( 1.0f, 1.0f, 1.0f, 0.98f );

                if( aAxisChar == 'X' )
                {
                    drawGlyphStroke( aCenter, halfW, halfH, thick, -0.82f, 0.88f, 0.82f, -0.88f, white );
                    drawGlyphStroke( aCenter, halfW, halfH, thick, 0.82f, 0.88f, -0.82f, -0.88f, white );
                }
                else if( aAxisChar == 'Y' )
                {
                    drawGlyphStroke( aCenter, halfW, halfH, thick, -0.84f, 0.88f, 0.0f, -0.04f, white );
                    drawGlyphStroke( aCenter, halfW, halfH, thick, 0.84f, 0.88f, 0.0f, -0.04f, white );
                    drawGlyphStroke( aCenter, halfW, halfH, thick, 0.0f, -0.04f, 0.0f, -0.90f, white );
                }
                else if( aAxisChar == 'Z' )
                {
                    drawGlyphStroke( aCenter, halfW, halfH, thick, -0.80f, 0.86f, 0.80f, 0.86f, white );
                    drawGlyphStroke( aCenter, halfW, halfH, thick, 0.80f, 0.86f, -0.80f, -0.86f, white );
                    drawGlyphStroke( aCenter, halfW, halfH, thick, -0.80f, -0.86f, 0.80f, -0.86f, white );
                }
            };

    auto drawAxisStem =
            [&]( const glm::vec3& aEndPos, float aDiscR, const glm::vec3& aColor, float aDepthFade )
            {
                const float pu   = glm::dot( aEndPos, camRight );
                const float pv   = glm::dot( aEndPos, camUp );
                const float pLen = std::hypot( pu, pv );
                if( pLen < aDiscR * 0.45f )
                    return;

                const glm::vec3 perp = camRight * ( -pv / pLen ) + camUp * ( pu / pLen );
                const float     tEnd = std::clamp( 1.0f - ( aDiscR * 0.82f ) / pLen, 0.0f, 1.0f );
                const glm::vec3 endP = aEndPos * tEnd;

                const float w0 = m_sphereRadius * 0.16f;
                const float w1 = m_sphereRadius * 0.22f;

                const glm::vec3 a0 = -perp * w0;
                const glm::vec3 a1 = perp * w0;
                const glm::vec3 b0 = endP - perp * w1;
                const glm::vec3 b1 = endP + perp * w1;

                glBegin( GL_QUADS );
                glColor4f( aColor.r * 0.85f + 0.10f, aColor.g * 0.85f + 0.10f,
                           aColor.b * 0.85f + 0.10f, 0.65f * aDepthFade );
                glVertex3f( a0.x, a0.y, a0.z );
                glVertex3f( a1.x, a1.y, a1.z );
                glColor4f( aColor.r, aColor.g, aColor.b, 0.96f * aDepthFade );
                glVertex3f( b1.x, b1.y, b1.z );
                glVertex3f( b0.x, b0.y, b0.z );
                glEnd();
            };

    // 1. Subtle Apple frosted glass circular backdrop halo (reads cleanly on both Light & Dark 3D canvas)
    const float haloR = m_arrowSize * 1.42f;
    drawBillboardDisc( glm::vec3( 0.0f ), haloR, glm::vec4( 0.16f, 0.17f, 0.20f, 0.11f ), 56 );
    drawBillboardRing( glm::vec3( 0.0f ), haloR - m_sphereRadius * 0.07f, haloR,
                       glm::vec4( 0.52f, 0.55f, 0.62f, 0.22f ), 56 );

    // 2. Depth-sort all 6 directional endpoints + origin hub strictly back-to-front in camera view space
    struct GizmoDrawItem
    {
        int   index; // 0..5 = sphere index, -1 = origin hub
        float viewZ;
    };

    std::vector<GizmoDrawItem> order;
    order.reserve( 7 );

    const float originZ = ( ViewMatrix * glm::vec4( 0.0f, 0.0f, 0.0f, 1.0f ) ).z;
    order.push_back( { -1, originZ } );

    for( int i = 0; i < static_cast<int>( m_spheres.size() ); ++i )
    {
        const glm::vec4 vp = ViewMatrix * glm::vec4( m_spheres[i].m_position, 1.0f );
        order.push_back( { i, vp.z } );
    }

    std::sort( order.begin(), order.end(),
               []( const GizmoDrawItem& a, const GizmoDrawItem& b ) { return a.viewZ < b.viewZ; } );

    static constexpr std::array<char, 6> kAxisChars = { 'X', '\0', 'Y', '\0', 'Z', '\0' };

    for( const GizmoDrawItem& item : order )
    {
        if( item.index < 0 )
        {
            // Sleek neutral center origin pivot dot tying the 3 axes together
            const float hubR = m_sphereRadius * 0.34f;
            drawBillboardDisc( glm::vec3( 0.0f ), hubR, glm::vec4( 0.56f, 0.58f, 0.62f, 0.92f ), 24 );
            drawBillboardRing( glm::vec3( 0.0f ), hubR * 0.78f, hubR,
                               glm::vec4( 0.92f, 0.94f, 0.97f, 0.65f ), 24 );
            continue;
        }

        const int          i          = item.index;
        const bool         isPositive = ( i % 2 == 0 );
        const GizmoSphere& sphere     = m_spheres[i];
        const glm::vec3    col        = sphere.m_color;

        // Subtle atmospheric depth cue: axes pointing away from camera gently soften slightly
        const float relZ      = std::clamp( ( item.viewZ - originZ ) / std::max( m_arrowSize, 1e-4f ), -1.0f, 1.0f );
        const float depthFade = 0.78f + 0.22f * ( relZ * 0.5f + 0.5f );

        if( isPositive )
        {
            const float discR = m_sphereRadius * 1.06f;
            drawAxisStem( sphere.m_position, discR, col, depthFade );

            // Subtle crisp ambient contact shadow behind front-facing disc
            drawBillboardDisc( sphere.m_position, discR * 1.10f,
                               glm::vec4( 0.0f, 0.0f, 0.0f, 0.14f * depthFade ), 40 );
            // Solid Apple semantic disc
            drawBillboardDisc( sphere.m_position, discR,
                               glm::vec4( col.r, col.g, col.b, 0.98f * depthFade ), 48 );
            // Delicate luminous top rim sheen
            drawBillboardRing( sphere.m_position, discR * 0.89f, discR,
                               glm::vec4( std::min( 1.0f, col.r + 0.24f ),
                                          std::min( 1.0f, col.g + 0.24f ),
                                          std::min( 1.0f, col.b + 0.24f ), 0.55f * depthFade ),
                               48 );

            if( kAxisChars[i] != '\0' )
                drawAxisGlyph( kAxisChars[i], sphere.m_position, discR );
        }
        else
        {
            // Negative axis node: minimal Apple translucent tinted disc + refined colored outline ring
            const float discR = m_sphereRadius * 0.72f;
            drawBillboardDisc( sphere.m_position, discR,
                               glm::vec4( col.r, col.g, col.b, 0.26f * depthFade ), 36 );
            drawBillboardRing( sphere.m_position, discR * 0.78f, discR,
                               glm::vec4( col.r, col.g, col.b, 0.86f * depthFade ), 36 );
        }
    }

    glMatrixMode( GL_MODELVIEW );
    glPopMatrix();
    glMatrixMode( GL_PROJECTION );
    glPopMatrix();
    glPopAttrib();
}

SPHERES_GIZMO::GizmoSphereSelection SPHERES_GIZMO::getSelectedGizmoSphere() const
{
    return m_selectedGizmoSphere;
}

void SPHERES_GIZMO::resetSelectedGizmoSphere()
{
    m_selectedGizmoSphere = GizmoSphereSelection::None;
    m_ndcX = -1.0f;
    m_ndcY = -1.0f;
}


void SPHERES_GIZMO::updateSelection( glm::mat4 aCameraRotationMatrix )
{
    m_cameraRotationMatrix = aCameraRotationMatrix;

    float     fov = 60.0f;
    glm::mat4 TranslationMatrix = glm::translate( glm::mat4( 1.0f ), SFVEC3F( 0.0f, 0.0f, -( m_arrowSize * 2.75f ) ) );
    glm::mat4 ViewMatrix = TranslationMatrix * aCameraRotationMatrix;

    glm::mat4 proj = glm::perspective( glm::radians( fov ), 1.0f, 0.001f, 2.0f * RANGE_SCALE_3D );
    glm::mat4 invVP = glm::inverse( proj * ViewMatrix );

    glm::vec4 rayStartNDC( m_ndcX, m_ndcY, -1.0f, 1.0f );
    glm::vec4 rayEndNDC( m_ndcX, m_ndcY, 1.0f, 1.0f );

    glm::vec4 rayStartWorld = invVP * rayStartNDC;
    rayStartWorld /= rayStartWorld.w;

    glm::vec4 rayEndWorld = invVP * rayEndNDC;
    rayEndWorld /= rayEndWorld.w;

    glm::vec3 rayOrigin = glm::vec3( rayStartWorld );
    glm::vec3 rayDirection = glm::normalize( glm::vec3( rayEndWorld - rayStartWorld ) );

    auto intersectDist = []( const glm::vec3& aRayOrigin, const glm::vec3& aRayDir, const glm::vec3& aSphereCenter,
                             float aRadius ) -> float
    {
        glm::vec3 L = aSphereCenter - aRayOrigin;
        float     tca = glm::dot( L, aRayDir );
        float     d2 = glm::dot( L, L ) - tca * tca;

        if( d2 > aRadius * aRadius )
            return -1.0f;

        return tca;
    };

    int   clickedIndex = -1;
    float closestDist = std::numeric_limits<float>::max();
    m_selectedGizmoSphere = GizmoSphereSelection::None;

    for( size_t i = 0; i < m_spheres.size(); ++i )
    {
        const auto& sphere = m_spheres[i];
        float       dist = intersectDist( rayOrigin, rayDirection, sphere.m_position, sphere.m_radius );

        if( dist >= 0.0f && dist < closestDist )
        {
            closestDist = dist;
            clickedIndex = static_cast<int>( i );
            m_selectedGizmoSphere = static_cast<GizmoSphereSelection>( i );
        }
    }

    for( size_t i = 0; i < m_spheres.size(); ++i )
    {
        if( static_cast<int>( i ) == clickedIndex )
            m_spheres[i].m_color = { 1.0f, 1.0f, 1.0f };
        else
            m_spheres[i].m_color = m_spheres[i].m_originalColor;
    }
}
