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

#include <gal/color4d.h>
#include <gal/graphics_abstraction_layer.h>
#include <gal/painter.h>
#include <view/view.h>
#include <kiplatform/ui.h>
#include <layer_ids.h>
#include <wx/settings.h>

#include "preview_items/preview_utils.h"
#include "router_status_view_item.h"
#include "gr_text.h"
#include <lixteen_theme_bridge.h>

using namespace KIGFX;


const BOX2I ROUTER_STATUS_VIEW_ITEM::ViewBBox() const
{
    BOX2I tmp;

    // this is an edit-time artefact; no reason to try and be smart with the bounding box
    // (besides, we can't tell the text extents without a view to know what the scale is)
    tmp.SetMaximum();
    return tmp;
}

std::vector<int> ROUTER_STATUS_VIEW_ITEM::ViewGetLayers() const
{
    // Single-layer GL_LESS depth-safe draw (prevents background card from occluding text)
    return { LAYER_UI_START + 1 };
}

void ROUTER_STATUS_VIEW_ITEM::ViewDraw( int aLayer, KIGFX::VIEW* aView ) const
{
    KIGFX::GAL* gal = aView ? aView->GetGAL() : nullptr;
    if( !gal )
        return;

    const bool   isDarkCanvas = ( aView->GetPainter() && aView->GetPainter()->GetSettings() )
                                    ? ( aView->GetPainter()->GetSettings()->GetBackgroundColor().GetBrightness() < 0.5 )
                                    : true;
    const double invScale     = 1.0 / std::max( 1e-9, gal->GetWorldScale() );
    const double baseDepth    = gal->GetMinDepth();

    gal->Save();
    gal->Scale( { 1., 1. } );

    KIGFX::PREVIEW::TEXT_DIMS textDims    = KIGFX::PREVIEW::GetConstantGlyphHeight( gal, 0 );
    KIGFX::PREVIEW::TEXT_DIMS hintDims    = KIGFX::PREVIEW::GetConstantGlyphHeight( gal, -1 );
    KIFONT::FONT*             font        = KIFONT::FONT::GetFont();
    const KIFONT::METRICS&    fontMetrics = KIFONT::METRICS::Default();

    const int mainStroke = std::max<int>( 1, KiROUND( textDims.GlyphSize.y * 0.16 ) );
    const int subStroke  = std::max<int>( 1, KiROUND( hintDims.GlyphSize.y * 0.14 ) );

    const int w1 = GRTextWidth( m_status, font, textDims.GlyphSize, mainStroke,
                                false, false, fontMetrics );
    const int w2 = m_hint.IsEmpty() ? 0 : GRTextWidth( m_hint, font, hintDims.GlyphSize, subStroke,
                                                       false, false, fontMetrics );
    const int textWidth = std::max( w1, w2 );

    const int padX   = KiROUND( 12.0 * invScale );
    const int padY   = KiROUND( 8.0 * invScale );
    const int stripW = KiROUND( 4.0 * invScale );
    const int row1H  = KiROUND( textDims.GlyphSize.y * 1.45 );
    const int row2H  = m_hint.IsEmpty() ? 0 : KiROUND( hintDims.GlyphSize.y * 1.40 );
    const int cardW  = textWidth + padX * 2 + stripW;
    const int cardH  = padY * 2 + row1H + row2H;

    const VECTOR2I offset( KiROUND( 18.0 * invScale ), -( cardH + KiROUND( 18.0 * invScale ) ) );
    const VECTOR2I p0 = GetPosition() + offset;
    const VECTOR2I p1 = p0 + VECTOR2I( cardW, cardH );

    const bool    isDrcWarn = m_status.Contains( wxS( "DRC" ) ) || m_status.Contains( wxS( "violat" ) );
    const COLOR4D accentCol = isDrcWarn
                                  ? ( isDarkCanvas ? COLOR4D( 1.00, 0.42, 0.36, 1.0 ) : COLOR4D( 0.85, 0.18, 0.16, 1.0 ) )
                                  : ( isDarkCanvas ? COLOR4D( 0.32, 0.72, 1.00, 1.0 ) : COLOR4D( 0.10, 0.44, 0.88, 1.0 ) );
    const COLOR4D bgCol     = isDarkCanvas ? COLOR4D( 0.05, 0.08, 0.13, 0.94 ) : COLOR4D( 0.97, 0.98, 1.00, 0.95 );
    const COLOR4D fgMain    = isDarkCanvas ? COLOR4D( 0.96, 0.98, 1.00, 1.00 ) : COLOR4D( 0.08, 0.12, 0.20, 1.00 );
    const COLOR4D fgSub     = isDarkCanvas ? COLOR4D( 0.74, 0.82, 0.92, 0.96 ) : COLOR4D( 0.30, 0.38, 0.48, 0.96 );

    // 1. Background card strictly BEHIND border and text
    gal->SetLayerDepth( baseDepth + 2.0 );
    gal->SetIsFill( true );
    gal->SetIsStroke( false );
    gal->SetFillColor( bgCol );
    gal->DrawRectangle( p0, p1 );

    // 2. Left accent bar & crisp outline
    gal->SetLayerDepth( baseDepth + 1.0 );
    gal->SetFillColor( accentCol );
    gal->DrawRectangle( p0, VECTOR2I( p0.x + stripW, p1.y ) );

    gal->SetIsFill( false );
    gal->SetIsStroke( true );
    gal->SetLineWidth( 1.6 * invScale );
    gal->SetStrokeColor( accentCol.WithAlpha( 0.88 ) );
    gal->DrawRectangle( p0, p1 );

    // 3. Crisp text strictly IN FRONT of card
    gal->SetLayerDepth( baseDepth + 0.15 );
    gal->SetIsFill( false );
    gal->SetIsStroke( true );

    TEXT_ATTRIBUTES textAttrs;
    textAttrs.m_Halign   = gal->IsFlippedX() ? GR_TEXT_H_ALIGN_RIGHT : GR_TEXT_H_ALIGN_LEFT;
    textAttrs.m_Valign   = GR_TEXT_V_ALIGN_TOP;
    textAttrs.m_Mirrored = gal->IsFlippedX();

    VECTOR2I textPos( gal->IsFlippedX() ? ( p1.x - padX ) : ( p0.x + stripW + padX ), p0.y + padY );

    textAttrs.m_Size        = textDims.GlyphSize;
    textAttrs.m_StrokeWidth = mainStroke;
    gal->SetStrokeColor( isDrcWarn ? accentCol : fgMain );
    font->Draw( gal, m_status, textPos, textAttrs, fontMetrics );

    if( !m_hint.IsEmpty() )
    {
        textAttrs.m_Size        = hintDims.GlyphSize;
        textAttrs.m_StrokeWidth = subStroke;
        textPos.y += row1H;
        gal->SetStrokeColor( fgSub );
        font->Draw( gal, m_hint, textPos, textAttrs, fontMetrics );
    }

    gal->Restore();
}

