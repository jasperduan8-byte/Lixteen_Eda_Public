/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.TXT for contributors.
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

#include <render_settings.h>

using namespace KIGFX;


RENDER_SETTINGS::RENDER_SETTINGS() :
        m_highlightNetcodes(),
        m_drawBoundingBoxes( false ),
        m_dashLengthRatio( 12 ), // From ISO 128-2
        m_gapLengthRatio( 3 ),   // From ISO 128-2
        m_printDC( nullptr )
{
    // Set the default initial values
    m_activeLayer           = F_Cu;
    m_highlightFactor       = 0.5f;
    m_selectFactor          = 0.5f;
    m_highlightEnabled      = false;
    m_hiContrastEnabled     = false;
    m_hiContrastFactor      = 0.2f;
    m_outlineWidth          = 1;
    m_drawingSheetLineWidth = 100000;
    m_defaultPenWidth       = 0;
    m_minPenWidth           = 0;
    m_isPrinting            = false;
    m_printBlackAndWite     = false;
}


RENDER_SETTINGS::~RENDER_SETTINGS()
{
}


#if 0
constexpr double correction = 0.8;  // Looks best visually
#else
constexpr double correction = 1.0;  // Matches ISO 128-2, but can creates issues on GTK and MSW:
                                    // "dots" are not always visible depending on the zoom level
                                    // because they create 0 lenght lines
                                    // So they will drawn as segments, even with correction = 1.0
#endif


double RENDER_SETTINGS::GetDashLength( int aLineWidth ) const
{
    return std::max( m_dashLengthRatio - correction, 1.0 ) * aLineWidth;
}


double RENDER_SETTINGS::GetDotLength( int aLineWidth ) const
{
    // The minimal length scale is arbitrary set to 0.2 after trials
    // 0 lenght can create drawing issues
    return std::max( ( 1.0 - correction ), 0.2 ) * aLineWidth;
}


double RENDER_SETTINGS::GetGapLength( int aLineWidth ) const
{
    return std::max( m_gapLengthRatio + correction, 1.0 ) * aLineWidth;
}


void RENDER_SETTINGS::update()
{
    // Compute a vivid, unmistakable highlight hue instead of washing colors out toward white.
    // Default highlight is luminous electric amber-gold (#FFD60D), which pops against red F.Cu,
    // blue B.Cu, white silkscreen, green/violet inner layers, and dark PCB backgrounds.
    // For layers that are already warm yellow/gold (e.g. Edge.Cuts, light-theme B.SilkS),
    // automatically shift to vivid electric cyan (#0DF0FF) so contrast stays maximum.
    auto makeVividHighlight = []( const COLOR4D& aBase, double aBlend ) -> COLOR4D
    {
        const bool    alreadyYellow = ( aBase.r > 0.72 && aBase.g > 0.60 && aBase.b < 0.42 );
        const COLOR4D accent = alreadyYellow ? COLOR4D( 0.05, 0.94, 1.00, aBase.a )
                                             : COLOR4D( 1.00, 0.84, 0.06, aBase.a );
        COLOR4D       out    = aBase.Mix( accent, aBlend );
        out.a = aBase.a;
        return out;
    };

    // Background-aware dimming for non-highlighted nets: fade toward the actual canvas background
    // so Dark, Light, and Eyecare themes stay clean without muddy black/brown casts.
    COLOR4D canvasBg = m_layerColors[LAYER_PCB_BACKGROUND];
    if( canvasBg.a <= 0.0 )
        canvasBg = m_backgroundColor;
    const bool isLightCanvas = ( canvasBg.GetBrightness() >= 0.45 );

    auto dimTowardBg = [&]( const COLOR4D& aBase, double aMixRatio ) -> COLOR4D
    {
        COLOR4D out = aBase.Mix( canvasBg, aMixRatio );
        out.a = aBase.a;
        return out;
    };

    auto makeNetHighlight = [&]( const COLOR4D& aBase, int aLayer ) -> COLOR4D
    {
        // Keep true copper hue vivid and crisp during routing/net highlight (AD-style),
        // rather than washing entire copper pours into yellow.
        if( IsCopperLayer( aLayer ) || IsPadCopperLayer( aLayer ) || IsViaCopperLayer( aLayer )
            || IsZoneFillLayer( aLayer ) )
        {
            if( isLightCanvas )
                return aBase.Darkened( 0.08 ).WithAlpha( aBase.a );

            COLOR4D punch = aBase.Mix( COLOR4D( 1.0, 0.96, 0.88, aBase.a ), 0.16 );
            punch.a = aBase.a;
            return punch;
        }

        const bool    alreadyYellow = ( aBase.r > 0.72 && aBase.g > 0.60 && aBase.b < 0.42 );
        const COLOR4D accent = alreadyYellow ? COLOR4D( 0.05, 0.94, 1.00, aBase.a )
                                             : COLOR4D( 1.00, 0.84, 0.06, aBase.a );
        COLOR4D       out    = aBase.Mix( accent, 0.65 );
        out.a = aBase.a;
        return out;
    };

    // Calculate dimmed/highlighted variants of layer colors
    for( int i = 0; i < LAYER_ID_COUNT; i++ )
    {
        m_hiContrastColor[i] = m_layerColors[i].Mix( canvasBg, m_hiContrastFactor );

        // Skip netname text and background layers from copper selection tinting
        if( IsNetnameLayer( i ) || i == LAYER_PCB_BACKGROUND || m_layerColors[i].GetBrightness() < 0.05 )
        {
            m_layerColorsHi[i]   = isLightCanvas ? m_layerColors[i].Darkened( 0.15 )
                                               : m_layerColors[i].Brightened( m_highlightFactor );
            m_layerColorsDark[i] = dimTowardBg( m_layerColors[i], 0.56 );
            m_layerColorsSel[i]  = m_layerColors[i];
            continue;
        }

        m_layerColorsHi[i]   = makeNetHighlight( m_layerColors[i], i );
        m_layerColorsDark[i] = dimTowardBg( m_layerColors[i], isLightCanvas ? 0.58 : 0.60 );

        // Item selection (footprints, pads, tracks, vias, silkscreen): vivid golden glow
        m_layerColorsSel[i]  = makeVividHighlight( m_layerColors[i], 0.84 );
    }
}

