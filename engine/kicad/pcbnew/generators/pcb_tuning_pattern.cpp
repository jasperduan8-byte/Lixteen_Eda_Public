/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2023 Alex Shvartzkop <dudesuchamazing@gmail.com>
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

#include <pcb_generator.h>
#include <generators_mgr.h>

#include <functional>
#include <optional>
#include <magic_enum.hpp>

#include <wx/debug.h>
#include <wx/log.h>

#include <gal/graphics_abstraction_layer.h>
#include <geometry/shape_circle.h>
#include <geometry/geometry_utils.h>
#include <kiplatform/ui.h>
#include <dialogs/dialog_unit_entry.h>
#include <collectors.h>
#include <scoped_set_reset.h>
#include <core/mirror.h>
#include <string_utils.h>

#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <pcb_shape.h>
#include <pcb_group.h>
#include <project.h>
#include <lixteen_impedance_bridge.h>

#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <unordered_set>

#include <tool/edit_points.h>
#include <tool/tool_manager.h>
#include <tools/drawing_tool.h>
#include <tools/generator_tool.h>
#include <lixteen/pcb/xsignals_store.h>
#include <unordered_map>
#include <tools/pcb_picker_tool.h>
#include <tools/pcb_selection_tool.h>
#include <tools/zone_filler_tool.h>

#include <preview_items/draw_context.h>
#include <preview_items/preview_utils.h>
#include <view/view.h>
#include <gal/painter.h>
#include <view/view_controls.h>

#include <router/pns_dp_meander_placer.h>
#include <router/pns_meander_skew_placer.h>
#include <router/pns_meander_placer_base.h>
#include <board_stackup_manager/panel_board_stackup.h>
#include <lixteen/cad/efficiency_ops.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <lixteen_theme_bridge.h>
#include <router/pns_meander.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_segment.h>
#include <router/pns_arc.h>
#include <router/pns_solid.h>
#include <router/pns_topology.h>
#include <router/router_preview_item.h>

#include <dialogs/dialog_tuning_pattern_properties.h>

#include <generators/pcb_tuning_pattern.h>
#include <project/project_file.h>
#include <project/tuning_profiles.h>
#include <properties/property.h>
#include <properties/property_mgr.h>

TUNING_STATUS_VIEW_ITEM::TUNING_STATUS_VIEW_ITEM( PCB_BASE_EDIT_FRAME* aFrame ) :
        EDA_ITEM( NOT_USED ), // Never added to anything - just a preview
        m_frame( aFrame ),
        m_min( 0.0 ),
        m_max( 0.0 ),
        m_current( 0.0 ),
        m_isTimeDomain( false )
{ }


wxString TUNING_STATUS_VIEW_ITEM::GetClass() const
{
    return wxT( "TUNING_STATUS" );
}

#if defined(DEBUG)
void TUNING_STATUS_VIEW_ITEM::Show( int nestLevel, std::ostream& os ) const  {}
#endif


VECTOR2I TUNING_STATUS_VIEW_ITEM::GetPosition() const  { return m_pos; }
void     TUNING_STATUS_VIEW_ITEM::SetPosition( const VECTOR2I& aPos )  { m_pos = aPos; };


void TUNING_STATUS_VIEW_ITEM::SetMinMax( const double aMin, const double aMax )
{
    const EDA_DATA_TYPE unitType = m_isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;

    m_min = aMin;
    m_minText = m_frame->MessageTextFromValue( m_min, false, unitType );
    m_max = aMax;
    m_maxText = m_frame->MessageTextFromValue( m_max, false, unitType );
}


void TUNING_STATUS_VIEW_ITEM::ClearMinMax()
{
    m_min = 0.0;
    m_minText = wxT( "---" );
    m_max = std::numeric_limits<double>::max();
    m_maxText = wxT( "---" );
}


void TUNING_STATUS_VIEW_ITEM::SetCurrent( const double aCurrent, const wxString& aLabel )
{
    const EDA_DATA_TYPE unitType = m_isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;

    m_current = aCurrent;
    m_currentText = m_frame->MessageTextFromValue( aCurrent, true, unitType );
    m_currentLabel = aLabel;
}


void TUNING_STATUS_VIEW_ITEM::SetIsTimeDomain( const bool aIsTimeDomain )
{
    m_isTimeDomain = aIsTimeDomain;
}


void TUNING_STATUS_VIEW_ITEM::SetLixteenHudData( const std::string& aHeadline,
                                                 const std::string& aLengthLine,
                                                 const std::string& aSkewDelayLine,
                                                 int                aStatusCode,
                                                 double             aProgress0To1 )
{
    m_hasLixteenHud     = true;
    m_lixteenHeadline   = wxString::FromUTF8( aHeadline );
    m_lixteenLengthLine = wxString::FromUTF8( aLengthLine );
    m_lixteenSkewLine   = wxString::FromUTF8( aSkewDelayLine );
    m_lixteenStatusCode = aStatusCode;
    m_lixteenProgress   = std::clamp( aProgress0To1, 0.0, 1.0 );
}


const BOX2I TUNING_STATUS_VIEW_ITEM::ViewBBox() const
{
    BOX2I tmp;

    // this is an edit-time artefact; no reason to try and be smart with the bounding box
    // (besides, we can't tell the text extents without a view to know what the scale is)
    tmp.SetMaximum();
    return tmp;
}


std::vector<int> TUNING_STATUS_VIEW_ITEM::ViewGetLayers() const
{
    // Single-layer GL_LESS depth-safe draw (prevents background card from occluding text)
    return { LAYER_UI_START + 1 };
}


void TUNING_STATUS_VIEW_ITEM::ViewDraw( int aLayer, KIGFX::VIEW* aView ) const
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

    KIGFX::PREVIEW::TEXT_DIMS headerDims = KIGFX::PREVIEW::GetConstantGlyphHeight( gal, -1 );
    KIGFX::PREVIEW::TEXT_DIMS textDims   = KIGFX::PREVIEW::GetConstantGlyphHeight( gal, 0 );
    KIFONT::FONT*             font       = KIFONT::FONT::GetFont();
    const KIFONT::METRICS&    fontMetrics = KIFONT::METRICS::Default();

    const int mainStroke = std::max<int>( 1, KiROUND( textDims.GlyphSize.y * 0.16 ) );
    const int subStroke  = std::max<int>( 1, KiROUND( headerDims.GlyphSize.y * 0.14 ) );

    const COLOR4D bgCol  = isDarkCanvas ? COLOR4D( 0.05, 0.08, 0.13, 0.94 ) : COLOR4D( 0.97, 0.98, 1.00, 0.95 );
    const COLOR4D fgMain = isDarkCanvas ? COLOR4D( 0.96, 0.98, 1.00, 1.00 ) : COLOR4D( 0.08, 0.12, 0.20, 1.00 );
    const COLOR4D fgSub  = isDarkCanvas ? COLOR4D( 0.74, 0.82, 0.92, 0.96 ) : COLOR4D( 0.30, 0.38, 0.48, 0.96 );

    TEXT_ATTRIBUTES textAttrs;
    textAttrs.m_Halign   = GR_TEXT_H_ALIGN_LEFT;
    textAttrs.m_Valign   = GR_TEXT_V_ALIGN_TOP;
    textAttrs.m_Mirrored = gal->IsFlippedX();
    if( gal->IsFlippedX() )
        textAttrs.m_Halign = GR_TEXT_H_ALIGN_RIGHT;

    // High-Contrast Live Length + Skew (mm / mil / ps) Floating HUD Bubble
    if( m_hasLixteenHud )
    {
        const int w1 = GRTextWidth( m_lixteenHeadline, font, textDims.GlyphSize, mainStroke,
                                    false, false, fontMetrics );
        const int w2 = GRTextWidth( m_lixteenLengthLine, font, headerDims.GlyphSize, subStroke,
                                    false, false, fontMetrics );
        const int w3 = GRTextWidth( m_lixteenSkewLine, font, headerDims.GlyphSize, subStroke,
                                    false, false, fontMetrics );
        const int maxW = std::max( { w1, w2, w3, KiROUND( textDims.GlyphSize.x * 20.0 ) } );

        const int padX   = KiROUND( 12.0 * invScale );
        const int padY   = KiROUND( 9.0 * invScale );
        const int stripW = KiROUND( 4.0 * invScale );
        const int row1H  = KiROUND( textDims.GlyphSize.y * 1.45 );
        const int row2H  = KiROUND( headerDims.GlyphSize.y * 1.45 );
        const int barH   = std::max<int>( 2, KiROUND( 5.0 * invScale ) );
        const int cardW  = maxW + padX * 2 + stripW;
        const int cardH  = padY * 2 + row1H + row2H * 2 + barH + KiROUND( 6.0 * invScale );

        const VECTOR2I offset( KiROUND( 18.0 * invScale ), -( cardH + KiROUND( 18.0 * invScale ) ) );
        const VECTOR2I p0 = GetPosition() + offset;
        const VECTOR2I p1 = p0 + VECTOR2I( cardW, cardH );

        COLOR4D accentCol = isDarkCanvas ? COLOR4D( 0.30, 0.68, 1.00, 1.0 ) : COLOR4D( 0.10, 0.44, 0.88, 1.0 );
        if( m_lixteenStatusCode == 0 ) // Matched
            accentCol = isDarkCanvas ? COLOR4D( 0.22, 0.86, 0.48, 1.0 ) : COLOR4D( 0.08, 0.62, 0.28, 1.0 );
        else if( m_lixteenStatusCode == 1 || m_lixteenStatusCode == 3 ) // TooShort / SkewWarning
            accentCol = isDarkCanvas ? COLOR4D( 1.00, 0.74, 0.22, 1.0 ) : COLOR4D( 0.85, 0.48, 0.02, 1.0 );
        else if( m_lixteenStatusCode == 2 ) // TooLong
            accentCol = isDarkCanvas ? COLOR4D( 1.00, 0.38, 0.38, 1.0 ) : COLOR4D( 0.82, 0.16, 0.16, 1.0 );

        // 1. Background card strictly BEHIND border and text (GL_LESS depth-safe)
        gal->SetLayerDepth( baseDepth + 2.0 );
        gal->SetIsFill( true );
        gal->SetIsStroke( false );
        gal->SetFillColor( bgCol );
        gal->DrawRectangle( p0, p1 );

        // 2. Crisp border + left accent bar
        gal->SetLayerDepth( baseDepth + 1.0 );
        gal->SetIsFill( true );
        gal->SetIsStroke( false );
        gal->SetFillColor( accentCol );
        gal->DrawRectangle( p0, VECTOR2I( p0.x + stripW, p1.y ) );

        gal->SetIsFill( false );
        gal->SetIsStroke( true );
        gal->SetLineWidth( 1.6 * invScale );
        gal->SetStrokeColor( accentCol.WithAlpha( 0.90 ) );
        gal->DrawRectangle( p0, p1 );

        // 3. Progress bar track & active fill
        const int contentX = p0.x + stripW + padX;
        const int barY0    = p1.y - padY - barH;
        const int barW     = maxW;
        gal->SetLayerDepth( baseDepth + 0.6 );
        gal->SetIsFill( true );
        gal->SetIsStroke( false );
        gal->SetFillColor( fgSub.WithAlpha( 0.24 ) );
        gal->DrawRectangle( VECTOR2I( contentX, barY0 ), VECTOR2I( contentX + barW, barY0 + barH ) );

        const double prog = std::clamp( m_lixteenProgress, 0.03, 1.0 );
        gal->SetLayerDepth( baseDepth + 0.4 );
        gal->SetFillColor( accentCol );
        gal->DrawRectangle( VECTOR2I( contentX, barY0 ),
                            VECTOR2I( contentX + KiROUND( barW * prog ), barY0 + barH ) );

        // 4. Crisp high-contrast text strictly IN FRONT of card & progress bar
        gal->SetLayerDepth( baseDepth + 0.15 );
        gal->SetIsFill( false );
        gal->SetIsStroke( true );

        VECTOR2I tp( gal->IsFlippedX() ? ( p1.x - padX ) : contentX, p0.y + padY );

        textAttrs.m_Size        = textDims.GlyphSize;
        textAttrs.m_StrokeWidth = mainStroke;
        gal->SetStrokeColor( accentCol );
        font->Draw( gal, m_lixteenHeadline, tp, textAttrs, fontMetrics );

        tp.y += row1H;
        textAttrs.m_Size        = headerDims.GlyphSize;
        textAttrs.m_StrokeWidth = subStroke;
        gal->SetStrokeColor( fgMain );
        font->Draw( gal, m_lixteenLengthLine, tp, textAttrs, fontMetrics );

        tp.y += row2H;
        gal->SetStrokeColor( fgSub );
        font->Draw( gal, m_lixteenSkewLine, tp, textAttrs, fontMetrics );

        gal->Restore();
        return;
    }

    // Fallback compact HUD when stackup/Lixteen HUD strings are unavailable
    const int      glyphWidth = textDims.GlyphSize.x;
    const int      padX       = KiROUND( 10.0 * invScale );
    const int      padY       = KiROUND( 8.0 * invScale );
    const int      stripW     = KiROUND( 4.0 * invScale );
    const VECTOR2I size( glyphWidth * 26 + padX * 2 + stripW,
                         KiROUND( headerDims.GlyphSize.y * 1.45 + textDims.GlyphSize.y * 1.45 ) + padY * 2 );
    const VECTOR2I offset( KiROUND( 18.0 * invScale ), -( size.y + KiROUND( 18.0 * invScale ) ) );
    const VECTOR2I p0 = GetPosition() + offset;
    const VECTOR2I p1 = p0 + size;

    const bool    inRange   = ( m_current >= m_min && m_current <= m_max );
    const COLOR4D red       = isDarkCanvas ? COLOR4D( 1.00, 0.42, 0.38, 1.0 ) : COLOR4D( 0.82, 0.16, 0.16, 1.0 );
    const COLOR4D green     = isDarkCanvas ? COLOR4D( 0.24, 0.88, 0.50, 1.0 ) : COLOR4D( 0.08, 0.62, 0.28, 1.0 );
    const COLOR4D accentCol = inRange ? green : red;

    gal->SetLayerDepth( baseDepth + 2.0 );
    gal->SetIsFill( true );
    gal->SetIsStroke( false );
    gal->SetFillColor( bgCol );
    gal->DrawRectangle( p0, p1 );

    gal->SetLayerDepth( baseDepth + 1.0 );
    gal->SetFillColor( accentCol );
    gal->DrawRectangle( p0, VECTOR2I( p0.x + stripW, p1.y ) );
    gal->SetIsFill( false );
    gal->SetIsStroke( true );
    gal->SetLineWidth( 1.5 * invScale );
    gal->SetStrokeColor( accentCol.WithAlpha( 0.88 ) );
    gal->DrawRectangle( p0, p1 );

    gal->SetLayerDepth( baseDepth + 0.15 );
    gal->SetIsFill( false );
    gal->SetIsStroke( true );
    gal->SetStrokeColor( fgSub );

    const int contentX      = p0.x + stripW + padX;
    textAttrs.m_Size        = headerDims.GlyphSize;
    textAttrs.m_StrokeWidth = subStroke;

    VECTOR2I textPos( contentX, p0.y + padY );
    font->Draw( gal, m_currentLabel, textPos, textAttrs, fontMetrics );

    textPos.x += glyphWidth * 11 + padX;
    font->Draw( gal, _( "min" ), textPos, textAttrs, fontMetrics );

    textPos.x += glyphWidth * 7 + padX;
    font->Draw( gal, _( "max" ), textPos, textAttrs, fontMetrics );

    textAttrs.m_Size        = textDims.GlyphSize;
    textAttrs.m_StrokeWidth = mainStroke;

    textPos   = VECTOR2I( contentX, p0.y + padY + KiROUND( headerDims.GlyphSize.y * 1.45 ) );
    gal->SetStrokeColor( inRange ? green : red );
    font->Draw( gal, m_currentText, textPos, textAttrs, fontMetrics );

    textPos.x += glyphWidth * 11 + padX;
    gal->SetStrokeColor( m_current < m_min ? red : green );
    font->Draw( gal, m_minText, textPos, textAttrs, fontMetrics );

    textPos.x += glyphWidth * 7 + padX;
    gal->SetStrokeColor( m_current > m_max ? red : green );
    font->Draw( gal, m_maxText, textPos, textAttrs, fontMetrics );

    gal->Restore();
}


static LENGTH_TUNING_MODE tuningFromString( const std::string& aStr )
{
    if( aStr == "single" )
        return LENGTH_TUNING_MODE::SINGLE;
    else if( aStr == "diff_pair" )
        return LENGTH_TUNING_MODE::DIFF_PAIR;
    else if( aStr == "diff_pair_skew" )
        return LENGTH_TUNING_MODE::DIFF_PAIR_SKEW;
    else
    {
        wxFAIL_MSG( wxS( "Unknown length tuning token" ) );
        return LENGTH_TUNING_MODE::SINGLE;
    }
}


static std::string tuningToString( const LENGTH_TUNING_MODE aTuning )
{
    switch( aTuning )
    {
    case LENGTH_TUNING_MODE::SINGLE:         return "single";
    case LENGTH_TUNING_MODE::DIFF_PAIR:      return "diff_pair";
    case LENGTH_TUNING_MODE::DIFF_PAIR_SKEW: return "diff_pair_skew";
    default:            wxFAIL;              return "";
    }
}


static LENGTH_TUNING_MODE fromPNSMode( PNS::ROUTER_MODE aRouterMode )
{
    switch( aRouterMode )
    {
    case PNS::PNS_MODE_TUNE_SINGLE:         return LENGTH_TUNING_MODE::SINGLE;
    case PNS::PNS_MODE_TUNE_DIFF_PAIR:      return LENGTH_TUNING_MODE::DIFF_PAIR;
    case PNS::PNS_MODE_TUNE_DIFF_PAIR_SKEW: return LENGTH_TUNING_MODE::DIFF_PAIR_SKEW;
    default:                                return LENGTH_TUNING_MODE::SINGLE;
    }
}


static PNS::MEANDER_SIDE sideFromString( const std::string& aStr )
{
    if( aStr == "default" )
        return PNS::MEANDER_SIDE_DEFAULT;
    else if( aStr == "left" )
        return PNS::MEANDER_SIDE_LEFT;
    else if( aStr == "right" )
        return PNS::MEANDER_SIDE_RIGHT;
    else
    {
        wxFAIL_MSG( wxS( "Unknown length-tuning side token" ) );
        return PNS::MEANDER_SIDE_DEFAULT;
    }
}


static std::string statusToString( const PNS::MEANDER_PLACER_BASE::TUNING_STATUS aStatus )
{
    switch( aStatus )
    {
    case PNS::MEANDER_PLACER_BASE::TOO_LONG:  return "too_long";
    case PNS::MEANDER_PLACER_BASE::TOO_SHORT: return "too_short";
    case PNS::MEANDER_PLACER_BASE::TUNED:     return "tuned";
    default:           wxFAIL;                return "";
    }
}


static PNS::MEANDER_PLACER_BASE::TUNING_STATUS statusFromString( const std::string& aStr )
{
    if( aStr == "too_long" )
        return PNS::MEANDER_PLACER_BASE::TOO_LONG;
    else if( aStr == "too_short" )
        return PNS::MEANDER_PLACER_BASE::TOO_SHORT;
    else if( aStr == "tuned" )
        return PNS::MEANDER_PLACER_BASE::TUNED;
    else
    {
        wxFAIL_MSG( wxS( "Unknown tuning status token" ) );
        return PNS::MEANDER_PLACER_BASE::TUNED;
    }
}


static std::string sideToString( const PNS::MEANDER_SIDE aValue )
{
    switch( aValue )
    {
    case PNS::MEANDER_SIDE_DEFAULT: return "default";
    case PNS::MEANDER_SIDE_LEFT:    return "left";
    case PNS::MEANDER_SIDE_RIGHT:   return "right";
    default:        wxFAIL;         return "";
    }
}


PCB_TUNING_PATTERN::PCB_TUNING_PATTERN( BOARD_ITEM* aParent, PCB_LAYER_ID aLayer,
                                        LENGTH_TUNING_MODE aMode ) :
        PCB_GENERATOR( aParent, aLayer ),
        m_trackWidth( 0 ),
        m_diffPairGap( 0 ),
        m_tuningMode( aMode ),
        m_tuningLength( 0 ),
        m_tuningStatus( PNS::MEANDER_PLACER_BASE::TUNING_STATUS::TUNED ),
        m_updateSideFromEnd( false )
{
    m_generatorType = GENERATOR_TYPE;
    m_name = DISPLAY_NAME;
    m_end = VECTOR2I( pcbIUScale.mmToIU( 10 ), 0 );
    m_settings.m_initialSide = PNS::MEANDER_SIDE_LEFT;
}


static VECTOR2I snapToNearestTrack( const VECTOR2I& aP, BOARD* aBoard, NETINFO_ITEM* aNet,
                                    PCB_TRACK** aNearestTrack )
{
    SEG::ecoord   minDist_sq = VECTOR2I::ECOORD_MAX;
    VECTOR2I      closestPt = aP;

    for( PCB_TRACK *track : aBoard->Tracks() )
    {
        if( aNet && track->GetNet() != aNet )
            continue;

        VECTOR2I nearest;

        if( track->Type() == PCB_ARC_T )
        {
            PCB_ARC*  pcbArc = static_cast<PCB_ARC*>( track );
            SHAPE_ARC arc( pcbArc->GetStart(), pcbArc->GetMid(), pcbArc->GetEnd(),
                           pcbArc->GetWidth() );

            nearest = arc.NearestPoint( aP );
        }
        else
        {
            SEG seg( track->GetStart(), track->GetEnd() );
            nearest = seg.NearestPoint( aP );
        }

        SEG::ecoord dist_sq = ( nearest - aP ).SquaredEuclideanNorm();

        if( dist_sq < minDist_sq )
        {
            minDist_sq = dist_sq;
            closestPt = nearest;

            if( aNearestTrack )
                *aNearestTrack = track;
        }
    }

    return closestPt;
}


bool PCB_TUNING_PATTERN::baselineValid()
{
    if( m_tuningMode == DIFF_PAIR || m_tuningMode == DIFF_PAIR_SKEW )
    {
        return( m_baseLine && m_baseLine->PointCount() > 1
                    && m_baseLineCoupled && m_baseLineCoupled->PointCount() > 1 );
    }
    else
    {
        return( m_baseLine && m_baseLine->PointCount() > 1 );
    }
}


PCB_TUNING_PATTERN* PCB_TUNING_PATTERN::CreateNew( GENERATOR_TOOL* aTool,
                                                   PCB_BASE_EDIT_FRAME* aFrame,
                                                   BOARD_CONNECTED_ITEM* aStartItem,
                                                   LENGTH_TUNING_MODE aMode )
{
    BOARD*                 board = aStartItem->GetBoard();
    BOARD_DESIGN_SETTINGS& bds = board->GetDesignSettings();
    DRC_CONSTRAINT         constraint;
    PCB_LAYER_ID           layer = aStartItem->GetLayer();

    PCB_TUNING_PATTERN* pattern = new PCB_TUNING_PATTERN( board, layer, aMode );

    switch( aMode )
    {
    case SINGLE:         pattern->m_settings = bds.m_SingleTrackMeanderSettings; break;
    case DIFF_PAIR:      pattern->m_settings = bds.m_DiffPairMeanderSettings;    break;
    case DIFF_PAIR_SKEW: pattern->m_settings = bds.m_SkewMeanderSettings;        break;
    }

    if( aMode == SINGLE || aMode == DIFF_PAIR )
    {
        constraint = bds.m_DRCEngine->EvalRules( LENGTH_CONSTRAINT, aStartItem, nullptr, layer );

        if( !constraint.IsNull() )
        {
            if( constraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN ) )
            {
                pattern->m_settings.SetTargetLengthDelay( constraint.GetValue() );
                pattern->m_settings.SetTargetLength( MINOPTMAX<int>() );
                pattern->m_settings.m_isTimeDomain = true;
            }
            else
            {
                pattern->m_settings.SetTargetLengthDelay( MINOPTMAX<int>() );
                pattern->m_settings.SetTargetLength( constraint.GetValue() );
                pattern->m_settings.m_isTimeDomain = false;
            }
        }
        else if( aStartItem->GetEffectiveNetClass()->HasTuningProfile() )
        {
            // Check if the tuning profile has time domain tuning enabled
            const std::shared_ptr<TUNING_PROFILES> tuningParams =
                    board->GetProject()->GetProjectFile().TuningProfileParameters();
            TUNING_PROFILE& profile =
                    tuningParams->GetTuningProfile( aStartItem->GetEffectiveNetClass()->GetTuningProfile() );

            if( profile.m_EnableTimeDomainTuning )
                pattern->m_settings.m_isTimeDomain = true;
        }
    }
    else
    {
        constraint = bds.m_DRCEngine->EvalRules( SKEW_CONSTRAINT, aStartItem, nullptr, layer );

        if( !constraint.IsNull() )
        {
            if( constraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN ) )
            {
                pattern->m_settings.SetTargetSkew( MINOPTMAX<int>() );
                pattern->m_settings.SetTargetLengthDelay( constraint.GetValue() );
                pattern->m_settings.m_isTimeDomain = true;
            }
            else
            {
                pattern->m_settings.SetTargetSkew( constraint.GetValue() );
                pattern->m_settings.SetTargetSkewDelay( MINOPTMAX<int>() );
                pattern->m_settings.m_isTimeDomain = true;
            }
        }
    }

    pattern->SetFlags( IS_NEW );
    pattern->m_settings.m_netClass = aStartItem->GetEffectiveNetClass();

    return pattern;
}

void PCB_TUNING_PATTERN::EditStart( GENERATOR_TOOL* aTool, BOARD* aBoard, BOARD_COMMIT* aCommit )
{
    if( aCommit )
    {
        if( IsNew() )
            aCommit->Add( this );
        else
            aCommit->Modify( this );
    }

    SetFlags( IN_EDIT );

    PNS::ROUTER* router = aTool->Router();
    int          layer = router->GetInterface()->GetPNSLayerFromBoardLayer( GetLayer() );

    aTool->ClearRouterChanges();
    router->SyncWorld();

    PNS::RULE_RESOLVER* resolver = router->GetRuleResolver();
    PNS::CONSTRAINT     constraint;

    if( !baselineValid() )
        initBaseLines( router, layer, aBoard );

    if( m_updateSideFromEnd )
    {
        VECTOR2I centerlineOffsetEnd;

        if( m_tuningMode == DIFF_PAIR && m_baseLineCoupled
            && m_baseLineCoupled->SegmentCount() > 0 )
        {
            centerlineOffsetEnd =
                    ( m_baseLineCoupled->CLastPoint() - m_baseLine->CLastPoint() ) / 2;
        }

        SEG baseEnd = m_baseLine && m_baseLine->SegmentCount() > 0 ? m_baseLine->CSegment( -1 )
                                                                   : SEG( m_origin, m_end );

        baseEnd.A += centerlineOffsetEnd;
        baseEnd.B += centerlineOffsetEnd;

        if( baseEnd.A != baseEnd.B )
        {
            int side = baseEnd.Side( m_end );

            if( side < 0 )
                m_settings.m_initialSide = PNS::MEANDER_SIDE_LEFT;
            else
                m_settings.m_initialSide = PNS::MEANDER_SIDE_RIGHT;
        }

        m_updateSideFromEnd = false;
    }

    PCB_TRACK* track = nullptr;
    m_origin = snapToNearestTrack( m_origin, aBoard, nullptr, &track );
    wxCHECK( track, /* void */ );

    m_settings.m_netClass = track->GetEffectiveNetClass();

    auto getTimeDomainTuningEnabled = [this, aBoard]()
    {
        const std::shared_ptr<TUNING_PROFILES> tuningParams =
                aBoard->GetProject()->GetProjectFile().TuningProfileParameters();
        const TUNING_PROFILE& profile = tuningParams->GetTuningProfile( m_settings.m_netClass->GetTuningProfile() );

        if( profile.m_EnableTimeDomainTuning )
            return true;

        return false;
    };

    if( !m_settings.m_overrideCustomRules )
    {
        PNS::SEGMENT  pnsItem;
        NETINFO_ITEM* net = track->GetNet();

        pnsItem.SetParent( track );
        pnsItem.SetNet( net );

        if( m_tuningMode == SINGLE )
        {
            if( resolver->QueryConstraint( PNS::CONSTRAINT_TYPE::CT_LENGTH,
                                           &pnsItem, nullptr, layer, &constraint ) )
            {
                if( constraint.m_IsTimeDomain )
                {
                    m_settings.SetTargetLengthDelay( constraint.m_Value );
                    m_settings.SetTargetLength( MINOPTMAX<int>() );
                }
                else
                {
                    m_settings.SetTargetLengthDelay( MINOPTMAX<int>() );
                    m_settings.SetTargetLength( constraint.m_Value );
                }

                m_settings.m_isTimeDomain = constraint.m_IsTimeDomain;
                aTool->GetManager()->PostEvent( EVENTS::SelectedItemsModified );
            }
            else if( track->GetEffectiveNetClass()->HasTuningProfile() )
            {
                m_settings.m_isTimeDomain = getTimeDomainTuningEnabled();
                aTool->GetManager()->PostEvent( EVENTS::SelectedItemsModified );
            }
        }
        else
        {
            PCB_TRACK*    coupledTrack = nullptr;
            PNS::SEGMENT  pnsCoupledItem;
            NETINFO_ITEM* coupledNet = aBoard->DpCoupledNet( net );

            if( coupledNet )
                snapToNearestTrack( m_origin, aBoard, coupledNet, &coupledTrack );

            pnsCoupledItem.SetParent( coupledTrack );
            pnsCoupledItem.SetNet( coupledNet );

            if( m_tuningMode == DIFF_PAIR )
            {
                if( resolver->QueryConstraint( PNS::CONSTRAINT_TYPE::CT_LENGTH,
                                               &pnsItem, &pnsCoupledItem, layer, &constraint ) )
                {
                    if( constraint.m_IsTimeDomain )
                    {
                        m_settings.SetTargetLengthDelay( constraint.m_Value );
                        m_settings.SetTargetLength( MINOPTMAX<int>() );
                    }
                    else
                    {
                        m_settings.SetTargetLengthDelay( MINOPTMAX<int>() );
                        m_settings.SetTargetLength( constraint.m_Value );
                    }

                    m_settings.m_isTimeDomain = constraint.m_IsTimeDomain;
                    aTool->GetManager()->PostEvent( EVENTS::SelectedItemsModified );
                }
                else if( track->GetEffectiveNetClass()->HasTuningProfile() )
                {
                    m_settings.m_isTimeDomain = getTimeDomainTuningEnabled();
                    aTool->GetManager()->PostEvent( EVENTS::SelectedItemsModified );
                }
            }
            else
            {
                if( resolver->QueryConstraint( PNS::CONSTRAINT_TYPE::CT_DIFF_PAIR_SKEW,
                                               &pnsItem, &pnsCoupledItem, layer, &constraint ) )
                {
                    if( constraint.m_IsTimeDomain )
                    {
                        m_settings.SetTargetSkewDelay( constraint.m_Value );
                        m_settings.SetTargetSkew( MINOPTMAX<int>() );
                    }
                    else
                    {
                        m_settings.SetTargetSkewDelay( MINOPTMAX<int>() );
                        m_settings.SetTargetSkew( constraint.m_Value );
                    }

                    m_settings.m_isTimeDomain = constraint.m_IsTimeDomain;
                    aTool->GetManager()->PostEvent( EVENTS::SelectedItemsModified );
                }
            }
        }
    }
}


static PNS::LINKED_ITEM* pickSegment( PNS::ROUTER* aRouter, const VECTOR2I& aWhere, int aLayer,
                                      VECTOR2I&               aPointOut,
                                      const SHAPE_LINE_CHAIN& aBaseline = SHAPE_LINE_CHAIN() )
{
    int  maxSlopRadius = aRouter->Sizes().Clearance() + aRouter->Sizes().TrackWidth() / 2;

    static const int  candidateCount = 2;
    PNS::LINKED_ITEM* prioritized[candidateCount];
    SEG::ecoord       dist[candidateCount];
    SEG::ecoord       distBaseline[candidateCount];
    VECTOR2I          point[candidateCount];

    for( int i = 0; i < candidateCount; i++ )
    {
        prioritized[i] = nullptr;
        dist[i] = VECTOR2I::ECOORD_MAX;
        distBaseline[i] = VECTOR2I::ECOORD_MAX;
    }

    for( int slopRadius : { 0, maxSlopRadius } )
    {
        PNS::ITEM_SET candidates = aRouter->QueryHoverItems( aWhere, slopRadius );

        for( PNS::ITEM* item : candidates.Items() )
        {
            if( !item->OfKind( PNS::ITEM::SEGMENT_T | PNS::ITEM::ARC_T ) )
                continue;

            if( !item->IsRoutable() )
                continue;

            if( !item->Layers().Overlaps( aLayer ) )
                continue;

            PNS::LINKED_ITEM* linked = static_cast<PNS::LINKED_ITEM*>( item );

            if( item->Kind() & PNS::ITEM::ARC_T )
            {
                PNS::ARC* pnsArc = static_cast<PNS::ARC*>( item );

                VECTOR2I    nearest = pnsArc->Arc().NearestPoint( aWhere );
                SEG::ecoord d0 = ( nearest - aWhere ).SquaredEuclideanNorm();

                if( d0 > dist[1] )
                    continue;

                if( aBaseline.PointCount() > 0 )
                {
                    SEG::ecoord dcBaseline;
                    VECTOR2I    target = pnsArc->Arc().GetArcMid();

                    if( aBaseline.SegmentCount() > 0 )
                        dcBaseline = aBaseline.SquaredDistance( target );
                    else
                        dcBaseline = ( aBaseline.CPoint( 0 ) - target ).SquaredEuclideanNorm();

                    if( dcBaseline > distBaseline[1] )
                        continue;

                    distBaseline[1] = dcBaseline;
                }

                prioritized[1] = linked;
                dist[1] = d0;
                point[1] = nearest;
            }
            else if( item->Kind() & PNS::ITEM::SEGMENT_T )
            {
                PNS::SEGMENT* segm = static_cast<PNS::SEGMENT*>( item );

                VECTOR2I    nearest = segm->CLine().NearestPoint( aWhere, false );
                SEG::ecoord dd = ( aWhere - nearest ).SquaredEuclideanNorm();

                if( dd > dist[1] )
                    continue;

                if( aBaseline.PointCount() > 0 )
                {
                    SEG::ecoord dcBaseline;
                    VECTOR2I    target = segm->Shape( -1 )->Centre();

                    if( aBaseline.SegmentCount() > 0 )
                        dcBaseline = aBaseline.SquaredDistance( target );
                    else
                        dcBaseline = ( aBaseline.CPoint( 0 ) - target ).SquaredEuclideanNorm();

                    if( dcBaseline > distBaseline[1] )
                        continue;

                    distBaseline[1] = dcBaseline;
                }

                prioritized[1] = segm;
                dist[1] = dd;
                point[1] = nearest;
            }
        }
    }

    PNS::LINKED_ITEM* rv = nullptr;

    for( int i = 0; i < candidateCount; i++ )
    {
        PNS::LINKED_ITEM* item = prioritized[i];

        if( item && ( aLayer < 0 || item->Layers().Overlaps( aLayer ) ) )
        {
            rv = item;
            aPointOut = point[i];
            break;
        }
    }

    return rv;
}


static std::optional<PNS::LINE> getPNSLine( const VECTOR2I& aStart, const VECTOR2I& aEnd,
                                            PNS::ROUTER* router, int layer, VECTOR2I& aStartOut,
                                            VECTOR2I& aEndOut )
{
    PNS::NODE* world = router->GetWorld();

    PNS::LINKED_ITEM* startItem = pickSegment( router, aStart, layer, aStartOut );
    PNS::LINKED_ITEM* endItem = pickSegment( router, aEnd, layer, aEndOut );

    for( PNS::LINKED_ITEM* testItem : { startItem, endItem } )
    {
        if( !testItem )
            continue;

        PNS::LINE        line = world->AssembleLine( testItem, nullptr, false, false );
        SHAPE_LINE_CHAIN oldChain = line.CLine();

        if( oldChain.PointOnEdge( aStartOut, 1 ) && oldChain.PointOnEdge( aEndOut, 1 ) )
            return line;
    }

    return std::nullopt;
}


bool PCB_TUNING_PATTERN::initBaseLine( PNS::ROUTER* aRouter, int aPNSLayer, BOARD* aBoard,
                                       VECTOR2I& aStart, VECTOR2I& aEnd, NETINFO_ITEM* aNet,
                                       std::optional<SHAPE_LINE_CHAIN>& aBaseLine )
{
    PNS::NODE* world = aRouter->GetWorld();

    aStart = snapToNearestTrack( aStart, aBoard, aNet, nullptr );
    aEnd = snapToNearestTrack( aEnd, aBoard, aNet, nullptr );

    VECTOR2I startSnapPoint, endSnapPoint;

    PNS::LINKED_ITEM* startItem = pickSegment( aRouter, aStart, aPNSLayer, startSnapPoint );
    PNS::LINKED_ITEM* endItem = pickSegment( aRouter, aEnd, aPNSLayer, endSnapPoint );

    wxASSERT( startItem );
    wxASSERT( endItem );

    if( !startItem || !endItem )
        return false;

    PNS::LINE               line = world->AssembleLine( startItem );
    const SHAPE_LINE_CHAIN& chain = line.CLine();

    wxASSERT( line.ContainsLink( endItem ) );

    wxASSERT( chain.PointOnEdge( startSnapPoint, 40000 ) );
    wxASSERT( chain.PointOnEdge( endSnapPoint, 40000 ) );

    SHAPE_LINE_CHAIN pre;
    SHAPE_LINE_CHAIN mid;
    SHAPE_LINE_CHAIN post;

    chain.Split( startSnapPoint, endSnapPoint, pre, mid, post );

    aBaseLine = mid;

    return true;
}


bool PCB_TUNING_PATTERN::initBaseLines( PNS::ROUTER* aRouter, int aPNSLayer, BOARD* aBoard )
{
    m_baseLineCoupled.reset();

    PCB_TRACK* track = nullptr;

    m_origin = snapToNearestTrack( m_origin, aBoard, nullptr, &track );
    wxCHECK( track, false );

    NETINFO_ITEM* net = track->GetNet();

    if( !initBaseLine( aRouter, aPNSLayer, aBoard, m_origin, m_end, net, m_baseLine ) )
        return false;

    // Generate both baselines even if we're skewing.  We need the coupled baseline to run the
    // DRC rules against.
    if( m_tuningMode == DIFF_PAIR || m_tuningMode == DIFF_PAIR_SKEW )
    {
        if( NETINFO_ITEM* coupledNet = aBoard->DpCoupledNet( net ) )
        {
            VECTOR2I coupledStart = snapToNearestTrack( m_origin, aBoard, coupledNet, nullptr );
            VECTOR2I coupledEnd = snapToNearestTrack( m_end, aBoard, coupledNet, nullptr );

            return initBaseLine( aRouter, aPNSLayer, aBoard, coupledStart, coupledEnd, coupledNet,
                                 m_baseLineCoupled );
        }

        return false;
    }

    return true;
}


class UNLOCKER
{
public:
    UNLOCKER( PCB_TUNING_PATTERN* aPattern ) :
            m_pattern( aPattern ),
            m_wasLocked( aPattern->IsLocked() )
    {
        m_pattern->SetLocked( false );
    }

    ~UNLOCKER()
    {
        if( m_wasLocked )
            m_pattern->SetLocked( true );
    }

private:
    PCB_TUNING_PATTERN*  m_pattern;
    bool                 m_wasLocked;
};


bool PCB_TUNING_PATTERN::removeToBaseline( PNS::ROUTER* aRouter, int aPNSLayer, SHAPE_LINE_CHAIN& aBaseLine )
{
    VECTOR2I startSnapPoint, endSnapPoint;

    std::optional<PNS::LINE> pnsLine = getPNSLine( aBaseLine.CPoint( 0 ), aBaseLine.CLastPoint(), aRouter,
                                                   aPNSLayer, startSnapPoint, endSnapPoint );

    wxCHECK( pnsLine, false );

    SHAPE_LINE_CHAIN pre;
    SHAPE_LINE_CHAIN mid;
    SHAPE_LINE_CHAIN post;
    pnsLine->CLine().Split( startSnapPoint, endSnapPoint, pre, mid, post );

    for( PNS::LINKED_ITEM* li : pnsLine->Links() )
        aRouter->GetInterface()->RemoveItem( li );

    aRouter->GetWorld()->Remove( *pnsLine );

    SHAPE_LINE_CHAIN straightChain;
    straightChain.Append( pre );
    straightChain.Append( aBaseLine );
    straightChain.Append( post );
    straightChain.Simplify();

    PNS::LINE straightLine( *pnsLine, straightChain );

    aRouter->GetWorld()->Add( straightLine, false );

    for( PNS::LINKED_ITEM* li : straightLine.Links() )
        aRouter->GetInterface()->AddItem( li );

    return true;
}


void PCB_TUNING_PATTERN::Remove( GENERATOR_TOOL* aTool, BOARD* aBoard, BOARD_COMMIT* aCommit )
{
    UNLOCKER raiiUnlocker( this );
    SetFlags( IN_EDIT );

    aTool->Router()->SyncWorld();

    PNS::ROUTER* router = aTool->Router();
    PNS_KICAD_IFACE* iface = aTool->GetInterface();

    aCommit->Remove( this );

    aTool->ClearRouterChanges();

    // PNS layers and PCB layers have different coding. so convert PCB layer to PNS layer
    int pnslayer = iface->GetPNSLayerFromBoardLayer( GetLayer() );

    if( baselineValid() )
    {
        bool success = true;

        success &= removeToBaseline( router, pnslayer, *m_baseLine );

        if( m_tuningMode == DIFF_PAIR )
            success &= removeToBaseline( router, pnslayer, *m_baseLineCoupled );

        if( !success )
            recoverBaseline( router, pnslayer );
    }

    const std::vector<GENERATOR_PNS_CHANGES>& allPnsChanges = aTool->GetRouterChanges();

    for( const GENERATOR_PNS_CHANGES& pnsChanges : allPnsChanges )
    {
        const std::set<BOARD_ITEM*> routerRemovedItems = pnsChanges.removedItems;
        const std::set<BOARD_ITEM*> routerAddedItems = pnsChanges.addedItems;

        /*std::cout << "Push commits << " << allPnsChanges.size() << " routerRemovedItems "
                  << routerRemovedItems.size() << " routerAddedItems " << routerAddedItems.size()
                  << " m_removedItems " << m_removedItems.size() << std::endl;*/

        for( BOARD_ITEM* item : routerRemovedItems )
        {
            item->ClearSelected();
            aCommit->Remove( item );
        }

        for( BOARD_ITEM* item : routerAddedItems )
            aCommit->Add( item );
    }
}


bool PCB_TUNING_PATTERN::recoverBaseline( PNS::ROUTER* aRouter, int aPNSLayer )
{
    PNS::SOLID queryItem;

    SHAPE_LINE_CHAIN* chain = static_cast<SHAPE_LINE_CHAIN*>( getOutline().Clone() );
    queryItem.SetShape( chain );        // PNS::SOLID takes ownership
    queryItem.SetLayer( aPNSLayer );

    int lineWidth = 0;

    PNS::NODE::OBSTACLES          obstacles;
    PNS::COLLISION_SEARCH_OPTIONS opts;
    opts.m_useClearanceEpsilon = false;

    PNS::NODE* world = aRouter->GetWorld();
    PNS::NODE* branch = world->Branch();

    branch->QueryColliding( &queryItem, obstacles, opts );

    for( const PNS::OBSTACLE& obs : obstacles )
    {
        PNS::ITEM* item = obs.m_item;

        if( !item->OfKind( PNS::ITEM::SEGMENT_T | PNS::ITEM::ARC_T ) )
            continue;

        if( PNS::LINKED_ITEM* li = dynamic_cast<PNS::LINKED_ITEM*>( item ) )
        {
            if( lineWidth == 0 || li->Width() < lineWidth )
                lineWidth = li->Width();
        }

        if( chain->PointInside( item->Anchor( 0 ), 10 )
            && chain->PointInside( item->Anchor( 1 ), 10 ) )
        {
            branch->Remove( item );
        }
    }

    if( lineWidth == 0 )
        lineWidth = pcbIUScale.mmToIU( 0.1 ); // Fallback

    if( baselineValid() )
    {
        NETINFO_ITEM* recoverNet = GetBoard()->FindNet( m_lastNetName );
        PNS::LINE     recoverLine;

        recoverLine.SetLayer( aPNSLayer );
        recoverLine.SetWidth( lineWidth );
        recoverLine.Line() = *m_baseLine;
        recoverLine.SetNet( recoverNet );
        branch->Add( recoverLine, false );

        if( m_tuningMode == DIFF_PAIR || m_tuningMode == DIFF_PAIR_SKEW )
        {
            NETINFO_ITEM* recoverCoupledNet = GetBoard()->DpCoupledNet( recoverNet );
            PNS::LINE recoverLineCoupled;

            recoverLineCoupled.SetLayer( aPNSLayer );
            recoverLineCoupled.SetWidth( lineWidth );
            recoverLineCoupled.Line() = *m_baseLineCoupled;
            recoverLineCoupled.SetNet( recoverCoupledNet );
            branch->Add( recoverLineCoupled, false );
        }
    }

    aRouter->CommitRouting( branch );

    //wxLogWarning( "PNS baseline recovered" );

    return true;
}


bool PCB_TUNING_PATTERN::resetToBaseline( GENERATOR_TOOL* aTool, int aPNSLayer, SHAPE_LINE_CHAIN& aBaseLine,
                                          bool aPrimary )
{
    PNS_KICAD_IFACE* iface = aTool->GetInterface();
    PNS::ROUTER*     router = aTool->Router();
    PNS::NODE*       world = router->GetWorld();
    VECTOR2I         startSnapPoint, endSnapPoint;

    std::optional<PNS::LINE> pnsLine = getPNSLine( aBaseLine.CPoint( 0 ), aBaseLine.CLastPoint(), router,
                                                   aPNSLayer, startSnapPoint, endSnapPoint );

    if( !pnsLine )
    {
        // TODO
        //recoverBaseline( aRouter );
        return true;
    }

    PNS::NODE* branch = world->Branch();

    SHAPE_LINE_CHAIN straightChain;
    {
        SHAPE_LINE_CHAIN pre, mid, post;
        pnsLine->CLine().Split( startSnapPoint, endSnapPoint, pre, mid, post );

        straightChain.Append( pre );
        straightChain.Append( aBaseLine );
        straightChain.Append( post );
        straightChain.Simplify();
    }

    branch->Remove( *pnsLine );

    SHAPE_LINE_CHAIN newLineChain;

    if( aPrimary )
    {
        m_origin = straightChain.NearestPoint( m_origin );
        m_end = straightChain.NearestPoint( m_end );

        // Don't allow points too close
        if( ( m_end - m_origin ).EuclideanNorm() < pcbIUScale.mmToIU( 0.1 ) )
        {
            m_origin = startSnapPoint;
            m_end = endSnapPoint;
        }

        {
            SHAPE_LINE_CHAIN pre, mid, post;
            straightChain.Split( m_origin, m_end, pre, mid, post );

            newLineChain.Append( pre );
            newLineChain.Append( mid );
            newLineChain.Append( post );

            m_baseLine = mid;
        }
    }
    else
    {
        VECTOR2I start = straightChain.NearestPoint( m_origin );
        VECTOR2I end = straightChain.NearestPoint( m_end );

        {
            SHAPE_LINE_CHAIN pre, mid, post;
            straightChain.Split( start, end, pre, mid, post );

            newLineChain.Append( pre );
            newLineChain.Append( mid );
            newLineChain.Append( post );

            m_baseLineCoupled = mid;
        }
    }

    PNS::LINE newLine( *pnsLine, newLineChain );

    branch->Add( newLine, false );
    router->CommitRouting( branch );

    int clearance = router->GetRuleResolver()->Clearance( &newLine, nullptr );

    iface->DisplayItem( &newLine, clearance, true, PNS_COLLISION );

    return true;
}


bool PCB_TUNING_PATTERN::Update( GENERATOR_TOOL* aTool, BOARD* aBoard, BOARD_COMMIT* aCommit )
{
    if( !( GetFlags() & IN_EDIT ) )
        return false;

    UNLOCKER raiiUnlocker( this );

    KIGFX::VIEW*     view = aTool->GetManager()->GetView();
    PNS::ROUTER*     router = aTool->Router();
    PNS_KICAD_IFACE* iface = aTool->GetInterface();
    PCB_LAYER_ID     pcblayer = GetLayer();

    auto hideRemovedItems = [&]( bool aHide )
    {
        if( view )
        {
            for( const GENERATOR_PNS_CHANGES& pnsCommit : aTool->GetRouterChanges() )
            {
                for( BOARD_ITEM* item : pnsCommit.removedItems )
                {
                    if( view )
                        view->Hide( item, aHide, aHide );
                }
            }
        }
    };

    iface->SetStartLayerFromPCBNew( pcblayer );

    if( router->RoutingInProgress() )
    {
        router->StopRouting();
    }

    // PNS layers and PCB layers have different coding. so convert PCB layer to PNS layer
    int pnslayer = iface->GetPNSLayerFromBoardLayer( pcblayer );

    if( !baselineValid() )
    {
        initBaseLines( router, pnslayer, aBoard );
    }
    else
    {
        if( resetToBaseline( aTool, pnslayer, *m_baseLine, true ) )
        {
            m_origin = m_baseLine->CPoint( 0 );
            m_end = m_baseLine->CLastPoint();
        }
        else
        {
            //initBaseLines( router, layer, aBoard );
            return false;
        }

        if( m_tuningMode == DIFF_PAIR )
        {
            if( !resetToBaseline( aTool, pnslayer, *m_baseLineCoupled, false ) )
            {
                initBaseLines( router, pnslayer, aBoard );
                return false;
            }
        }
    }

    hideRemovedItems( true );
    // Snap points
    VECTOR2I startSnapPoint, endSnapPoint;

    wxCHECK( m_baseLine, false );

    PNS::LINKED_ITEM* startItem = pickSegment( router, m_origin, pnslayer, startSnapPoint, *m_baseLine);
    PNS::LINKED_ITEM* endItem = pickSegment( router, m_end, pnslayer, endSnapPoint, *m_baseLine );

    wxASSERT( startItem );
    wxASSERT( endItem );

    if( !startItem || !endItem )
        return false;

    router->SetMode( GetPNSMode() );

    if( !router->StartRouting( startSnapPoint, startItem, pnslayer ) )
    {
        //recoverBaseline( router );
        return false;
    }

    PNS::MEANDER_PLACER_BASE* placer = static_cast<PNS::MEANDER_PLACER_BASE*>( router->Placer() );

    m_settings.m_keepEndpoints = true; // Required for re-grouping
    placer->UpdateSettings( m_settings );

    router->Move( m_end, nullptr );

    if( PNS::DP_MEANDER_PLACER* dpPlacer = dynamic_cast<PNS::DP_MEANDER_PLACER*>( placer ) )
    {
        m_trackWidth = dpPlacer->GetOriginPair().Width();
        m_diffPairGap = dpPlacer->GetOriginPair().Gap();
    }
    else
    {
        m_trackWidth = startItem->Width();
        m_diffPairGap = router->Sizes().DiffPairGap();
    }

    m_settings = placer->MeanderSettings();
    m_lastNetName = iface->GetNetName( startItem->Net() );
    m_tuningStatus = placer->TuningStatus();
    m_tuningLength = placer->TuningLengthResult();

    wxString statusMessage;

    switch( m_tuningStatus )
    {
    case PNS::MEANDER_PLACER_BASE::TOO_LONG:  statusMessage = _( "too long" );  break;
    case PNS::MEANDER_PLACER_BASE::TOO_SHORT: statusMessage = _( "too short" ); break;
    case PNS::MEANDER_PLACER_BASE::TUNED:     statusMessage = _( "tuned" );     break;
    default:                                  statusMessage = _( "unknown" );   break;
    }

    wxString  result;
    EDA_UNITS userUnits = EDA_UNITS::MM;

    if( aTool->GetManager()->GetSettings() )
        userUnits = static_cast<EDA_UNITS>( aTool->GetManager()->GetSettings()->m_System.units );

    if( m_settings.m_isTimeDomain )
    {
        result = EDA_UNIT_UTILS::UI::MessageTextFromValue( pcbIUScale, EDA_UNITS::PS,
                                                           (double) m_tuningLength );
    }
    else
    {
        result = EDA_UNIT_UTILS::UI::MessageTextFromValue( pcbIUScale, userUnits,
                                                           (double) m_tuningLength );
    }

    m_tuningInfo.Printf( wxS( "%s (%s)" ), result, statusMessage );

    return true;
}


void PCB_TUNING_PATTERN::EditFinish( GENERATOR_TOOL* aTool, BOARD* aBoard, BOARD_COMMIT* aCommit  )
{
    if( !( GetFlags() & IN_EDIT ) )
        return;

    ClearFlags( IN_EDIT );

    KIGFX::VIEW*      view = aTool->GetManager()->GetView();
    PNS::ROUTER*      router = aTool->Router();
    PNS_KICAD_IFACE*  iface = aTool->GetInterface();
    SHAPE_LINE_CHAIN  bounds = getOutline();
    int               epsilon = aBoard->GetDesignSettings().GetDRCEpsilon();

    iface->EraseView();

    if( router->RoutingInProgress() )
    {
        bool forceFinish = true;
        bool forceCommit = false;

        router->FixRoute( m_end, nullptr, forceFinish, forceCommit );
        router->StopRouting();
    }

    const std::vector<GENERATOR_PNS_CHANGES>& pnsCommits = aTool->GetRouterChanges();

    for( const GENERATOR_PNS_CHANGES& pnsCommit : pnsCommits )
    {
        const std::set<BOARD_ITEM*> routerRemovedItems = pnsCommit.removedItems;
        const std::set<BOARD_ITEM*> routerAddedItems = pnsCommit.addedItems;

        //std::cout << "Push commits << " << allPnsChanges.size() << " routerRemovedItems "
        //          << routerRemovedItems.size() << " routerAddedItems " << routerAddedItems.size()
        //          << " m_removedItems " << m_removedItems.size() << std::endl;

        for( BOARD_ITEM* item : routerRemovedItems )
        {
            if( view )
                view->Hide( item, false );

            aCommit->Remove( item );
        }

        for( BOARD_ITEM* item : routerAddedItems )
        {
            aCommit->Add( item );

            if( PCB_TRACK* track = dynamic_cast<PCB_TRACK*>( item ) )
            {
                if( bounds.PointInside( track->GetStart(), epsilon )
                    && bounds.PointInside( track->GetEnd(), epsilon ) )
                {
                    AddItem( item );
                }
            }
        }
    }
}


void PCB_TUNING_PATTERN::EditCancel( GENERATOR_TOOL* aTool, BOARD* aBoard, BOARD_COMMIT* aCommit )
{
    if( !( GetFlags() & IN_EDIT ) )
        return;

    ClearFlags( IN_EDIT );

    PNS_KICAD_IFACE* iface = aTool->GetInterface();

    iface->EraseView();

    if( KIGFX::VIEW* view = aTool->GetManager()->GetView() )
    {
        for( const GENERATOR_PNS_CHANGES& pnsCommit : aTool->GetRouterChanges() )
        {
            for( BOARD_ITEM* item : pnsCommit.removedItems )
                view->Hide( item, false );
        }
    }

    aTool->Router()->StopRouting();
}


bool PCB_TUNING_PATTERN::MakeEditPoints( EDIT_POINTS& aPoints ) const
{
    VECTOR2I centerlineOffset;
    VECTOR2I centerlineOffsetEnd;

    if( m_tuningMode == DIFF_PAIR && m_baseLineCoupled && m_baseLineCoupled->SegmentCount() > 0 )
    {
        centerlineOffset = ( m_baseLineCoupled->CPoint( 0 ) - m_origin ) / 2;
        centerlineOffsetEnd = ( m_baseLineCoupled->CLastPoint() - m_end ) / 2;
    }

    aPoints.AddPoint( m_origin + centerlineOffset );
    aPoints.AddPoint( m_end + centerlineOffsetEnd );

    SEG base = m_baseLine && m_baseLine->SegmentCount() > 0 ? m_baseLine->CSegment( 0 )
                                                            : SEG( m_origin, m_end );

    base.A += centerlineOffset;
    base.B += centerlineOffset;

    int amplitude = m_settings.m_maxAmplitude + KiROUND( m_trackWidth / 2.0 );

    if( m_tuningMode == DIFF_PAIR )
        amplitude += m_trackWidth + m_diffPairGap;

    if( m_settings.m_initialSide == -1 )
        amplitude *= -1;

    VECTOR2I widthHandleOffset = ( base.B - base.A ).Perpendicular().Resize( amplitude );

    aPoints.AddPoint( base.A + widthHandleOffset );
    aPoints.Point( 2 ).SetGridConstraint( IGNORE_GRID );

    VECTOR2I spacingHandleOffset =
            widthHandleOffset + ( base.B - base.A ).Resize( KiROUND( m_settings.m_spacing * 1.5 ) );

    aPoints.AddPoint( base.A + spacingHandleOffset );
    aPoints.Point( 3 ).SetGridConstraint( IGNORE_GRID );

    return true;
}


bool PCB_TUNING_PATTERN::UpdateFromEditPoints( EDIT_POINTS& aEditPoints )
{
    VECTOR2I centerlineOffset;
    VECTOR2I centerlineOffsetEnd;

    if( m_tuningMode == DIFF_PAIR && m_baseLineCoupled && m_baseLineCoupled->SegmentCount() > 0 )
    {
        centerlineOffset = ( m_baseLineCoupled->CPoint( 0 ) - m_origin ) / 2;
        centerlineOffsetEnd = ( m_baseLineCoupled->CLastPoint() - m_end ) / 2;
    }

    SEG base = m_baseLine && m_baseLine->SegmentCount() > 0 ? m_baseLine->CSegment( 0 )
                                                            : SEG( m_origin, m_end );

    base.A += centerlineOffset;
    base.B += centerlineOffset;

    m_origin = aEditPoints.Point( 0 ).GetPosition() - centerlineOffset;
    m_end = aEditPoints.Point( 1 ).GetPosition() - centerlineOffsetEnd;

    if( aEditPoints.Point( 2 ).IsActive() )
    {
        VECTOR2I wHandle = aEditPoints.Point( 2 ).GetPosition();

        int value = base.LineDistance( wHandle );

        value -= KiROUND( m_trackWidth / 2.0 );

        if( m_tuningMode == DIFF_PAIR )
            value -= m_trackWidth + m_diffPairGap;

        SetMaxAmplitude( KiROUND( value / pcbIUScale.mmToIU( 0.01 ) ) * pcbIUScale.mmToIU( 0.01 ) );

        int side = base.Side( wHandle );

        if( side < 0 )
            m_settings.m_initialSide = PNS::MEANDER_SIDE_LEFT;
        else
            m_settings.m_initialSide = PNS::MEANDER_SIDE_RIGHT;
    }

    if( aEditPoints.Point( 3 ).IsActive() )
    {
        VECTOR2I wHandle = aEditPoints.Point( 2 ).GetPosition();
        VECTOR2I sHandle = aEditPoints.Point( 3 ).GetPosition();

        int value = KiROUND( SEG( base.A, wHandle ).LineDistance( sHandle ) / 1.5 );

        SetSpacing( KiROUND( value / pcbIUScale.mmToIU( 0.01 ) ) * pcbIUScale.mmToIU( 0.01 ) );
    }

    return true;
}


bool PCB_TUNING_PATTERN::UpdateEditPoints( EDIT_POINTS& aEditPoints )
{
    VECTOR2I centerlineOffset;
    VECTOR2I centerlineOffsetEnd;

    if( m_tuningMode == DIFF_PAIR && m_baseLineCoupled && m_baseLineCoupled->SegmentCount() > 0 )
    {
        centerlineOffset = ( m_baseLineCoupled->CPoint( 0 ) - m_origin ) / 2;
        centerlineOffsetEnd = ( m_baseLineCoupled->CLastPoint() - m_end ) / 2;
    }

    SEG base = m_baseLine && m_baseLine->SegmentCount() > 0 ? m_baseLine->CSegment( 0 )
                                                            : SEG( m_origin, m_end );

    base.A += centerlineOffset;
    base.B += centerlineOffset;

    int amplitude = m_settings.m_maxAmplitude + KiROUND( m_trackWidth / 2.0 );

    if( m_tuningMode == DIFF_PAIR )
        amplitude += m_trackWidth + m_diffPairGap;

    if( m_settings.m_initialSide == -1 )
        amplitude *= -1;

    VECTOR2I widthHandleOffset = ( base.B - base.A ).Perpendicular().Resize( amplitude );

    aEditPoints.Point( 0 ).SetPosition( m_origin + centerlineOffset );
    aEditPoints.Point( 1 ).SetPosition( m_end + centerlineOffsetEnd );

    aEditPoints.Point( 2 ).SetPosition( base.A + widthHandleOffset );

    VECTOR2I spacingHandleOffset =
            widthHandleOffset + ( base.B - base.A ).Resize( KiROUND( m_settings.m_spacing * 1.5 ) );

    aEditPoints.Point( 3 ).SetPosition( base.A + spacingHandleOffset );

    return true;
}


SHAPE_LINE_CHAIN PCB_TUNING_PATTERN::getOutline() const
{
    if( m_baseLine )
    {
        int clampedMaxAmplitude = m_settings.m_maxAmplitude;
        int minAllowedAmplitude = 0;
        int baselineOffset = m_tuningMode == DIFF_PAIR ? ( m_diffPairGap + m_trackWidth ) / 2 : 0;

        if( m_settings.m_cornerStyle == PNS::MEANDER_STYLE::MEANDER_STYLE_ROUND )
        {
            minAllowedAmplitude = baselineOffset + m_trackWidth;
        }
        else
        {
            int correction = m_trackWidth * tan( 1 - tan( DEG2RAD( 22.5 ) ) );
            minAllowedAmplitude = baselineOffset + correction;
        }

        clampedMaxAmplitude = std::max( clampedMaxAmplitude, minAllowedAmplitude );

        if( m_settings.m_singleSided )
        {
            SHAPE_LINE_CHAIN clBase = *m_baseLine;
            SHAPE_LINE_CHAIN left, right;

            if( m_tuningMode != DIFF_PAIR )
            {
                int amplitude = clampedMaxAmplitude + KiROUND( m_trackWidth / 2.0 );

                SHAPE_LINE_CHAIN chain;

                if( clBase.OffsetLine( amplitude, CORNER_STRATEGY::ROUND_ALL_CORNERS, ARC_LOW_DEF, left, right,
                                       true ) )
                {
                    chain.Append( m_settings.m_initialSide >= 0 ? right : left );
                    chain.Append( clBase.Reverse() );
                    chain.SetClosed( true );

                    return chain;
                }
            }
            else if( m_tuningMode == DIFF_PAIR && m_baseLineCoupled )
            {
                int amplitude = clampedMaxAmplitude + m_trackWidth + KiROUND( m_diffPairGap / 2.0 );

                SHAPE_LINE_CHAIN clCoupled = *m_baseLineCoupled;
                SHAPE_LINE_CHAIN chain1, chain2;

                if( clBase.OffsetLine( amplitude, CORNER_STRATEGY::ROUND_ALL_CORNERS, ARC_LOW_DEF, left, right,
                                       true ) )
                {
                    if( m_settings.m_initialSide >= 0 )
                        chain1.Append( right );
                    else
                        chain1.Append( left );

                    if( clBase.OffsetLine( KiROUND( m_trackWidth / 2.0 ), CORNER_STRATEGY::ROUND_ALL_CORNERS,
                                           ARC_LOW_DEF, left, right, true ) )
                    {
                        if( m_settings.m_initialSide >= 0 )
                            chain1.Append( left.Reverse() );
                        else
                            chain1.Append( right.Reverse() );
                    }

                    chain1.SetClosed( true );
                }

                if( clCoupled.OffsetLine( amplitude, CORNER_STRATEGY::ROUND_ALL_CORNERS, ARC_LOW_DEF, left, right,
                                          true ) )
                {
                    if( m_settings.m_initialSide >= 0 )
                        chain2.Append( right );
                    else
                        chain2.Append( left );

                    if( clCoupled.OffsetLine( KiROUND( m_trackWidth / 2.0 ), CORNER_STRATEGY::ROUND_ALL_CORNERS,
                                              ARC_LOW_DEF, left, right, true ) )
                    {
                        if( m_settings.m_initialSide >= 0 )
                            chain2.Append( left.Reverse() );
                        else
                            chain2.Append( right.Reverse() );
                    }

                    chain2.SetClosed( true );
                }

                SHAPE_POLY_SET merged;
                merged.BooleanAdd( chain1, chain2 );

                if( merged.OutlineCount() > 0 )
                    return merged.Outline( 0 );
            }
        }

        // Not single-sided / fallback
        SHAPE_POLY_SET   poly;
        SHAPE_LINE_CHAIN cl = *m_baseLine;

        int amplitude = 0;

        if( m_tuningMode == DIFF_PAIR )
            amplitude = clampedMaxAmplitude + m_diffPairGap / 2 + KiROUND( m_trackWidth );
        else
            amplitude = clampedMaxAmplitude + KiROUND( m_trackWidth / 2.0 );

        poly.OffsetLineChain( *m_baseLine, amplitude, CORNER_STRATEGY::ROUND_ALL_CORNERS, ARC_LOW_DEF, false );

        if( m_tuningMode == DIFF_PAIR && m_baseLineCoupled )
        {
            SHAPE_POLY_SET polyCoupled;
            polyCoupled.OffsetLineChain( *m_baseLineCoupled, amplitude, CORNER_STRATEGY::ROUND_ALL_CORNERS,
                                         ARC_LOW_DEF, false );

            poly.ClearArcs();
            polyCoupled.ClearArcs();

            SHAPE_POLY_SET merged;
            merged.BooleanAdd( poly, polyCoupled );

            if( merged.OutlineCount() > 0 )
                return merged.Outline( 0 );
        }

        if( poly.OutlineCount() > 0 )
            return poly.Outline( 0 );
    }

    return SHAPE_LINE_CHAIN();
}


void PCB_TUNING_PATTERN::ViewDraw( int aLayer, KIGFX::VIEW* aView ) const
{
    if( !IsSelected() && !IsNew() )
        return;

    KIGFX::PREVIEW::DRAW_CONTEXT ctx( *aView );

    int size = KiROUND( aView->ToWorld( EDIT_POINT::POINT_SIZE ) * 0.8 );
    size = std::max( size, pcbIUScale.mmToIU( 0.05 ) );

    if( !HasFlag( IN_EDIT ) )
    {
        if( m_baseLine )
        {
            for( int i = 0; i < m_baseLine->SegmentCount(); i++ )
            {
                SEG seg = m_baseLine->CSegment( i );
                ctx.DrawLineDashed( seg.A, seg.B, size, size / 6, true );
            }
        }
        else
        {
            ctx.DrawLineDashed( m_origin, m_end, size, size / 6, false );
        }

        if( m_tuningMode == DIFF_PAIR && m_baseLineCoupled )
        {
            for( int i = 0; i < m_baseLineCoupled->SegmentCount(); i++ )
            {
                SEG seg = m_baseLineCoupled->CSegment( i );
                ctx.DrawLineDashed( seg.A, seg.B, size, size / 6, true );
            }
        }
    }

    SHAPE_LINE_CHAIN chain = getOutline();

    for( int i = 0; i < chain.SegmentCount(); i++ )
    {
        SEG seg = chain.Segment( i );
        ctx.DrawLineDashed( seg.A, seg.B, size, size / 2, false );
    }
}


const STRING_ANY_MAP PCB_TUNING_PATTERN::GetProperties() const
{
    STRING_ANY_MAP props = PCB_GENERATOR::GetProperties();

    props.set( "tuning_mode", tuningToString( m_tuningMode ) );
    props.set( "initial_side", sideToString( m_settings.m_initialSide ) );
    props.set( "last_status", statusToString( m_tuningStatus ) );
    props.set( "is_time_domain", m_settings.m_isTimeDomain );

    props.set( "end", m_end );
    props.set( "corner_radius_percent", m_settings.m_cornerRadiusPercentage );
    props.set( "single_sided", m_settings.m_singleSided );
    props.set( "rounded", m_settings.m_cornerStyle == PNS::MEANDER_STYLE_ROUND );
    props.set( "sawtooth", m_settings.m_cornerStyle == PNS::MEANDER_STYLE_SAWTOOTH );

    props.set_iu( "max_amplitude", m_settings.m_maxAmplitude );
    props.set_iu( "min_amplitude", m_settings.m_minAmplitude );
    props.set_iu( "min_spacing", m_settings.m_spacing );
    props.set_iu( "target_length_min", m_settings.m_targetLength.Min() );
    props.set_iu( "target_length", m_settings.m_targetLength.Opt() );
    props.set_iu( "target_length_max", m_settings.m_targetLength.Max() );
    props.set_iu( "target_delay_min", m_settings.m_targetLengthDelay.Min() );
    props.set_iu( "target_delay", m_settings.m_targetLengthDelay.Opt() );
    props.set_iu( "target_delay_max", m_settings.m_targetLengthDelay.Max() );
    props.set_iu( "target_skew_min", m_settings.m_targetSkew.Min() );
    props.set_iu( "target_skew", m_settings.m_targetSkew.Opt() );
    props.set_iu( "target_skew_max", m_settings.m_targetSkew.Max() );
    props.set_iu( "last_track_width", m_trackWidth );
    props.set_iu( "last_diff_pair_gap", m_diffPairGap );
    props.set_iu( "last_tuning_length", m_tuningLength );

    props.set( "last_netname", m_lastNetName );
    props.set( "override_custom_rules", m_settings.m_overrideCustomRules );

    if( m_baseLine )
        props.set( "base_line", wxAny( *m_baseLine ) );

    if( m_baseLineCoupled )
        props.set( "base_line_coupled", wxAny( *m_baseLineCoupled ) );

    return props;
}


void PCB_TUNING_PATTERN::SetProperties( const STRING_ANY_MAP& aProps )
{
    PCB_GENERATOR::SetProperties( aProps );

    wxString tuningMode;
    aProps.get_to( "tuning_mode", tuningMode );
    m_tuningMode = tuningFromString( tuningMode.utf8_string() );

    wxString side;
    aProps.get_to( "initial_side", side );
    m_settings.m_initialSide = sideFromString( side.utf8_string() );

    wxString status;
    aProps.get_to( "last_status", status );
    m_tuningStatus = statusFromString( status.utf8_string() );

    aProps.get_to( "is_time_domain", m_settings.m_isTimeDomain );

    aProps.get_to( "end", m_end );
    aProps.get_to( "corner_radius_percent", m_settings.m_cornerRadiusPercentage );
    aProps.get_to( "single_sided", m_settings.m_singleSided );
    aProps.get_to( "side", m_settings.m_initialSide );

    bool rounded = false;
    bool sawtooth = false;
    aProps.get_to( "rounded", rounded );
    aProps.get_to( "sawtooth", sawtooth );
    if( sawtooth )
        m_settings.m_cornerStyle = PNS::MEANDER_STYLE_SAWTOOTH;
    else
        m_settings.m_cornerStyle = rounded ? PNS::MEANDER_STYLE_ROUND : PNS::MEANDER_STYLE_CHAMFER;

    long long int val;

    aProps.get_to_iu( "target_length", val );
    m_settings.SetTargetLength( val );

    if( aProps.get_to_iu( "target_length_min", val ) )
        m_settings.m_targetLength.SetMin( val );

    if( aProps.get_to_iu( "target_length_max", val ) )
        m_settings.m_targetLength.SetMax( val );

    aProps.get_to_iu( "target_delay", val );
    m_settings.SetTargetLengthDelay( val );

    if( aProps.get_to_iu( "target_delay_min", val ) )
        m_settings.m_targetLengthDelay.SetMin( val );

    if( aProps.get_to_iu( "target_delay_max", val ) )
        m_settings.m_targetLengthDelay.SetMax( val );

    int int_val;

    aProps.get_to_iu( "target_skew", int_val );
    m_settings.SetTargetSkew( int_val );

    if( aProps.get_to_iu( "target_skew_min", int_val ) )
        m_settings.m_targetSkew.SetMin( int_val );

    if( aProps.get_to_iu( "target_skew_max", int_val ) )
        m_settings.m_targetSkew.SetMax( int_val );

    aProps.get_to_iu( "max_amplitude", m_settings.m_maxAmplitude );
    aProps.get_to_iu( "min_amplitude", m_settings.m_minAmplitude );
    aProps.get_to_iu( "min_spacing", m_settings.m_spacing );
    aProps.get_to_iu( "last_track_width", m_trackWidth );
    aProps.get_to_iu( "last_diff_pair_gap", m_diffPairGap );
    aProps.get_to_iu( "last_tuning_length", m_tuningLength );
    aProps.get_to( "override_custom_rules", m_settings.m_overrideCustomRules );

    aProps.get_to( "last_netname", m_lastNetName );

    if( auto baseLine = aProps.get_opt<SHAPE_LINE_CHAIN>( "base_line" ) )
        m_baseLine = *baseLine;

    if( auto baseLineCoupled = aProps.get_opt<SHAPE_LINE_CHAIN>( "base_line_coupled" ) )
        m_baseLineCoupled = *baseLineCoupled;

    // Reconstruct m_tuningInfo from loaded length and status
    if( m_tuningLength != 0 )
    {
        wxString statusMessage;

        switch( m_tuningStatus )
        {
        case PNS::MEANDER_PLACER_BASE::TOO_LONG:  statusMessage = _( "too long" );  break;
        case PNS::MEANDER_PLACER_BASE::TOO_SHORT: statusMessage = _( "too short" ); break;
        case PNS::MEANDER_PLACER_BASE::TUNED:     statusMessage = _( "tuned" );     break;
        default:                                  statusMessage = _( "unknown" );   break;
        }

        EDA_UNITS units = m_settings.m_isTimeDomain ? EDA_UNITS::PS : EDA_UNITS::MM;
        wxString  lengthStr = EDA_UNIT_UTILS::UI::MessageTextFromValue( pcbIUScale, units,
                                                                        (double) m_tuningLength );

        m_tuningInfo.Printf( wxS( "%s (%s)" ), lengthStr, statusMessage );
    }
}


void PCB_TUNING_PATTERN::ShowPropertiesDialog( PCB_BASE_EDIT_FRAME* aEditFrame )
{
    PNS::MEANDER_SETTINGS settings = m_settings;
    DRC_CONSTRAINT        constraint;

    if( !m_items.empty() )
    {
        BOARD_ITEM*                  startItem = static_cast<BOARD_ITEM*>( *m_items.begin() );
        std::shared_ptr<DRC_ENGINE>& drcEngine = GetBoard()->GetDesignSettings().m_DRCEngine;

        if( m_tuningMode == DIFF_PAIR_SKEW )
        {
            constraint = drcEngine->EvalRules( SKEW_CONSTRAINT, startItem, nullptr, GetLayer() );

            if( !constraint.IsNull() && !settings.m_overrideCustomRules )
            {
                if( constraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN ) )
                {
                    settings.SetTargetLengthDelay( constraint.GetValue() );
                    settings.SetTargetLength( MINOPTMAX<int>() );
                    settings.m_isTimeDomain = true;
                }
                else
                {
                    settings.SetTargetLengthDelay( MINOPTMAX<int>() );
                    settings.SetTargetLength( constraint.GetValue() );
                    settings.m_isTimeDomain = false;
                }
            }
        }
        else
        {
            constraint = drcEngine->EvalRules( LENGTH_CONSTRAINT, startItem, nullptr, GetLayer() );

            if( !constraint.IsNull() && !settings.m_overrideCustomRules )
            {
                if( constraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN ) )
                {
                    settings.SetTargetLengthDelay( constraint.GetValue() );
                    settings.SetTargetLength( MINOPTMAX<int>() );
                    settings.m_isTimeDomain = true;
                }
                else
                {
                    settings.SetTargetLengthDelay( MINOPTMAX<int>() );
                    settings.SetTargetLength( constraint.GetValue() );
                    settings.m_isTimeDomain = false;
                }
            }
        }
    }

    DIALOG_TUNING_PATTERN_PROPERTIES dlg( aEditFrame, settings, GetPNSMode(), constraint );

    if( dlg.ShowModal() == wxID_OK )
    {
        BOARD_COMMIT commit( aEditFrame );
        commit.Modify( this );
        m_settings = settings;

        GENERATOR_TOOL* generatorTool = aEditFrame->GetToolManager()->GetTool<GENERATOR_TOOL>();
        EditStart( generatorTool, GetBoard(), &commit );
        Update( generatorTool, GetBoard(), &commit );
        EditFinish( generatorTool, GetBoard(), &commit );

        commit.Push( _( "Edit Tuning Pattern" ) );
    }
}


namespace
{

static std::string WxToUtf8Tuning( const wxString& aStr )
{
    const wxScopedCharBuffer u = aStr.ToUTF8();
    return ( u && u.length() > 0 ) ? std::string( u.data(), u.length() ) : std::string();
}

static bool LoadBoardXSignalGroupsWithFallback( BOARD* aBoard, PCB_BASE_EDIT_FRAME* aFrame,
                                                std::vector<lixteen::pcb::XSignalGroupSpec>& aOutGroups )
{
    aOutGroups.clear();
    if( aBoard && !aBoard->GetFileName().IsEmpty() )
    {
        const std::filesystem::path bp( aBoard->GetFileName().ToStdWstring() );
        const std::filesystem::path xsPath = lixteen::pcb::XSignalsPathForBoardOrProject( bp );
        std::error_code ec;
        if( !xsPath.empty() && std::filesystem::exists( xsPath, ec ) )
            return lixteen::pcb::LoadXSignalGroupsJson( xsPath, aOutGroups );
    }

    if( aFrame && !aFrame->Prj().IsNullProject() && !aFrame->Prj().GetProjectFullName().IsEmpty() )
    {
        const std::filesystem::path pp( aFrame->Prj().GetProjectFullName().ToStdWstring() );
        const std::filesystem::path legacyPath = lixteen::pcb::XSignalsPathForBoardOrProject( pp );
        std::error_code ec;
        if( !legacyPath.empty() && std::filesystem::exists( legacyPath, ec ) )
            return lixteen::pcb::LoadXSignalGroupsJson( legacyPath, aOutGroups );
    }

    return false;
}

static std::map<PCB_LAYER_ID, double> BuildBoardLayerZMapMm( BOARD* aBoard )
{
    std::map<PCB_LAYER_ID, double> layerZMm;
    if( !aBoard )
        return layerZMm;

    lixteen::pcb::StackupSnapshot snap;
    if( !LixteenGetLiveDialogStackup( snap ) || snap.copper_layers.empty() )
        snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( aBoard );

    const int  nCu     = std::max( 2, aBoard->GetCopperLayerCount() );
    const auto cuStack = LSET::AllCuMask( nCu ).CuStack();

    if( snap.copper_layers.size() >= cuStack.size() )
    {
        double zAccum = 0.0;
        for( size_t i = 0; i < cuStack.size(); ++i )
        {
            layerZMm[cuStack[i]] = zAccum;
            if( i < snap.copper_layers.size() )
                zAccum += snap.copper_layers[i].thickness_mm;
            if( i < snap.dielectrics.size() )
                zAccum += snap.dielectrics[i].thickness_mm;
        }
        return layerZMm;
    }

    const BOARD_STACKUP& stackup = aBoard->GetDesignSettings().GetStackupDescriptor();
    double               zMm     = 0.0;
    for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        if( !item )
            continue;
        const PCB_LAYER_ID lid = item->GetBrdLayerId();
        if( IsCopperLayer( lid ) )
            layerZMm[lid] = zMm;
        zMm += pcbIUScale.IUTomm( item->GetThickness() );
    }

    if( layerZMm.size() < cuStack.size() )
    {
        const double boardThickMm = std::max(
                0.4, pcbIUScale.IUTomm( aBoard->GetDesignSettings().GetBoardThickness() ) );
        const double step = ( cuStack.size() > 1 )
                            ? ( boardThickMm / static_cast<double>( cuStack.size() - 1 ) )
                            : boardThickMm;
        for( size_t i = 0; i < cuStack.size(); ++i )
            layerZMm[cuStack[i]] = step * static_cast<double>( i );
    }

    return layerZMm;
}

static bool IsTuningPowerOrGroundNet( const wxString& aNetName )
{
    wxString u = aNetName.Upper().Trim( true ).Trim( false );
    if( u.IsEmpty() || u.StartsWith( wxS( "UNCONNECTED-" ) ) )
        return true;
    const int slash = u.Find( wxS( '/' ), true );
    if( slash != wxNOT_FOUND )
        u = u.Mid( slash + 1 );
    if( u == wxS( "GND" ) || u == wxS( "AGND" ) || u == wxS( "DGND" ) || u == wxS( "PGND" )
        || u == wxS( "VSS" ) || u == wxS( "VCC" ) || u == wxS( "VDD" ) || u == wxS( "VBUS" )
        || u == wxS( "VBAT" ) || u == wxS( "5V" ) || u == wxS( "3V3" ) || u == wxS( "3.3V" )
        || u == wxS( "1V8" ) || u == wxS( "1V2" ) || u == wxS( "1V5" ) || u == wxS( "0V9" )
        || u == wxS( "2V5" ) || u == wxS( "12V" ) || u == wxS( "24V" ) )
        return true;
    if( u.StartsWith( wxS( "GND" ) ) || u.StartsWith( wxS( "VSS" ) )
        || u.StartsWith( wxS( "VCC" ) ) || u.StartsWith( wxS( "VDD" ) )
        || u.StartsWith( wxS( "+3V" ) ) || u.StartsWith( wxS( "+5V" ) )
        || u.StartsWith( wxS( "+1V" ) ) || u.StartsWith( wxS( "+12V" ) ) )
        return true;
    return false;
}

static bool IsTuningTwoPinSeriesPassive( const FOOTPRINT* aFp )
{
    if( !aFp || aFp->Pads().size() != 2 )
        return false;
    const wxString ref = aFp->GetReferenceAsString().Upper();
    if( ref.IsEmpty() )
        return false;
    const bool passivePrefix = ref.StartsWith( wxS( "R" ) ) || ref.StartsWith( wxS( "C" ) )
                            || ref.StartsWith( wxS( "L" ) ) || ref.StartsWith( wxS( "FB" ) )
                            || ref.StartsWith( wxS( "B" ) ) || ref.StartsWith( wxS( "F" ) );
    if( !passivePrefix )
        return false;
    const PAD* p0 = aFp->Pads()[0];
    const PAD* p1 = aFp->Pads()[1];
    if( !p0 || !p1 || p0->GetNetCode() <= 0 || p1->GetNetCode() <= 0 || p0->GetNetCode() == p1->GetNetCode() )
        return false;
    if( IsTuningPowerOrGroundNet( p0->GetNetname() ) || IsTuningPowerOrGroundNet( p1->GetNetname() ) )
        return false;
    return true;
}

static const PAD* FindTuningPad( const BOARD* aBoard, const wxString& aRef, const wxString& aPadNum )
{
    if( !aBoard || aRef.IsEmpty() || aPadNum.IsEmpty() )
        return nullptr;
    for( const FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( fp && fp->GetReferenceAsString().IsSameAs( aRef, false ) )
        {
            for( const PAD* p : fp->Pads() )
            {
                if( p && p->GetNumber().IsSameAs( aPadNum, false ) )
                    return p;
            }
        }
    }
    return nullptr;
}

struct TuningHop3Way
{
    double copperMm = 0.0;
    double viaZMm   = 0.0;
    bool   routed   = false;
};

static TuningHop3Way MeasureHopBetweenPads3Way( const BOARD* aBoard,
                                                const std::map<PCB_LAYER_ID, double>& aLayerZMm,
                                                int aNetCode, const PAD* aPadA, const PAD* aPadB,
                                                bool aIncludeViaZ )
{
    TuningHop3Way out;
    if( !aBoard || aNetCode <= 0 || !aPadA || !aPadB )
        return out;

    auto layerZ = [&]( PCB_LAYER_ID aLid ) -> double
    {
        auto it = aLayerZMm.find( aLid );
        return ( it != aLayerZMm.end() ) ? it->second : 0.0;
    };

    struct Node
    {
        VECTOR2I     pos;
        PCB_LAYER_ID layer;
    };
    struct Edge
    {
        int    to;
        double lenMm;
        double viaZMm;
    };

    std::vector<Node>              nodes;
    std::vector<std::vector<Edge>> adj;

    auto addNode = [&]( const VECTOR2I& pos, PCB_LAYER_ID lid ) -> int
    {
        constexpr double kMergeIu = 60000.0; // 0.06 mm, identical to Setup Table & DRC
        for( size_t i = 0; i < nodes.size(); ++i )
        {
            if( nodes[i].layer == lid )
            {
                const double dx = static_cast<double>( nodes[i].pos.x - pos.x );
                const double dy = static_cast<double>( nodes[i].pos.y - pos.y );
                if( dx * dx + dy * dy <= kMergeIu * kMergeIu )
                    return static_cast<int>( i );
            }
        }
        const int idx = static_cast<int>( nodes.size() );
        nodes.push_back( Node{ pos, lid } );
        adj.emplace_back();
        return idx;
    };

    auto addEdge = [&]( int u, int v, double lenMm, double viaZMm )
    {
        if( u == v )
            return;
        adj[u].push_back( Edge{ v, lenMm, viaZMm } );
        adj[v].push_back( Edge{ u, lenMm, viaZMm } );
    };

    std::vector<const PCB_VIA*> netVias;
    for( const PCB_TRACK* tr : aBoard->Tracks() )
    {
        if( !tr || tr->GetNetCode() != aNetCode )
            continue;
        if( tr->Type() == PCB_VIA_T )
        {
            netVias.push_back( static_cast<const PCB_VIA*>( tr ) );
        }
        else
        {
            const PCB_LAYER_ID lid = tr->GetLayer();
            const int          u   = addNode( tr->GetStart(), lid );
            const int          v   = addNode( tr->GetEnd(), lid );
            addEdge( u, v, pcbIUScale.IUTomm( tr->GetLength() ), 0.0 );
        }
    }

    for( const PCB_VIA* via : netVias )
    {
        const VECTOR2I vp   = via->GetPosition();
        const double   hitR = std::max( static_cast<double>( via->GetWidth() ) * 0.65, 120000.0 );
        const double   r2   = hitR * hitR;
        std::vector<int> touching;
        for( size_t i = 0; i < nodes.size(); ++i )
        {
            if( !via->IsOnLayer( nodes[i].layer ) )
                continue;
            const double dx = static_cast<double>( nodes[i].pos.x - vp.x );
            const double dy = static_cast<double>( nodes[i].pos.y - vp.y );
            if( dx * dx + dy * dy <= r2 )
                touching.push_back( static_cast<int>( i ) );
        }
        for( size_t a = 0; a < touching.size(); ++a )
        {
            for( size_t b = a + 1; b < touching.size(); ++b )
            {
                const int u = touching[a];
                const int v = touching[b];
                if( nodes[u].layer == nodes[v].layer )
                {
                    addEdge( u, v, 0.0, 0.0 );
                }
                else
                {
                    const double zSpan = std::abs( layerZ( nodes[u].layer ) - layerZ( nodes[v].layer ) );
                    const double zMm   = aIncludeViaZ ? std::max( 0.05, zSpan ) : 0.0;
                    addEdge( u, v, 0.0, zMm );
                }
            }
        }
    }

    const int srcId = static_cast<int>( nodes.size() );
    nodes.push_back( Node{ aPadA->GetPosition(), UNDEFINED_LAYER } );
    adj.emplace_back();
    const int dstId = static_cast<int>( nodes.size() );
    nodes.push_back( Node{ aPadB->GetPosition(), UNDEFINED_LAYER } );
    adj.emplace_back();

    auto connectPad = [&]( int padNodeIdx, const PAD* pad )
    {
        const VECTOR2I pp   = pad->GetPosition();
        const VECTOR2I psz  = pad->GetSize( pad->IsOnLayer( F_Cu ) ? F_Cu : B_Cu );
        const double   padR = std::max( static_cast<double>( std::max( psz.x, psz.y ) ) * 0.75, 250000.0 );
        const double   r2   = padR * padR;
        const LSET     pset = pad->GetLayerSet();
        for( int i = 0; i < srcId; ++i )
        {
            if( !pset[nodes[i].layer] )
                continue;
            const double dx = static_cast<double>( nodes[i].pos.x - pp.x );
            const double dy = static_cast<double>( nodes[i].pos.y - pp.y );
            if( dx * dx + dy * dy <= r2 )
                addEdge( padNodeIdx, i, pcbIUScale.IUTomm( std::hypot( dx, dy ) ), 0.0 );
        }
    };

    connectPad( srcId, aPadA );
    connectPad( dstId, aPadB );

    const int           N = static_cast<int>( nodes.size() );
    std::vector<double> dist( N, std::numeric_limits<double>::infinity() );
    std::vector<double> bestViaZ( N, 0.0 );
    using PQItem = std::pair<double, int>;
    std::priority_queue<PQItem, std::vector<PQItem>, std::greater<PQItem>> pq;
    dist[srcId] = 0.0;
    pq.push( { 0.0, srcId } );

    while( !pq.empty() )
    {
        const auto [d, u] = pq.top();
        pq.pop();
        if( d > dist[u] + 1e-9 )
            continue;
        if( u == dstId )
            break;
        for( const Edge& e : adj[u] )
        {
            const double nd = d + e.lenMm + e.viaZMm;
            if( nd < dist[e.to] - 1e-9 )
            {
                dist[e.to]     = nd;
                bestViaZ[e.to] = bestViaZ[u] + e.viaZMm;
                pq.push( { nd, e.to } );
            }
        }
    }

    if( std::isfinite( dist[dstId] ) )
    {
        out.copperMm = std::max( 0.0, dist[dstId] - bestViaZ[dstId] );
        out.viaZMm   = bestViaZ[dstId];
        out.routed   = true;
    }
    return out;
}

static void MeasureNetCopperAndViaZRawMm( const BOARD* aBoard,
                                          const std::map<PCB_LAYER_ID, double>& aLayerZMm,
                                          int aNetCode, double& aOutCopperMm, double& aOutViaZMm )
{
    aOutCopperMm = 0.0;
    aOutViaZMm   = 0.0;
    if( !aBoard || aNetCode <= 0 )
        return;

    auto layerZ = [&]( PCB_LAYER_ID aLid ) -> double
    {
        auto it = aLayerZMm.find( aLid );
        return ( it != aLayerZMm.end() ) ? it->second : 0.0;
    };

    for( const PCB_TRACK* tr : aBoard->Tracks() )
    {
        if( !tr || tr->GetNetCode() != aNetCode )
            continue;
        if( tr->Type() == PCB_VIA_T )
        {
            const auto*  via  = static_cast<const PCB_VIA*>( tr );
            PCB_LAYER_ID topL = F_Cu;
            PCB_LAYER_ID botL = B_Cu;
            via->LayerPair( &topL, &botL );

            // Prefer actual connected track layers touching this via so through-vias connecting F.Cu <-> In1.Cu
            // measure the real signal Z-transition rather than full board thickness!
            const VECTOR2I vp   = via->GetPosition();
            const double   hitR = std::max( static_cast<double>( via->GetWidth() ) * 0.65, 120000.0 );
            const double   r2   = hitR * hitR;
            double         minZ = std::numeric_limits<double>::infinity();
            double         maxZ = -std::numeric_limits<double>::infinity();
            int            hitLayers = 0;
            for( const PCB_TRACK* seg : aBoard->Tracks() )
            {
                if( !seg || seg->Type() == PCB_VIA_T || seg->GetNetCode() != aNetCode )
                    continue;
                if( !via->IsOnLayer( seg->GetLayer() ) )
                    continue;
                const VECTOR2I s = seg->GetStart();
                const VECTOR2I e = seg->GetEnd();
                const double ds2 = static_cast<double>( s.x - vp.x ) * ( s.x - vp.x )
                                 + static_cast<double>( s.y - vp.y ) * ( s.y - vp.y );
                const double de2 = static_cast<double>( e.x - vp.x ) * ( e.x - vp.x )
                                 + static_cast<double>( e.y - vp.y ) * ( e.y - vp.y );
                if( ds2 <= r2 || de2 <= r2 )
                {
                    const double z = layerZ( seg->GetLayer() );
                    minZ = std::min( minZ, z );
                    maxZ = std::max( maxZ, z );
                    ++hitLayers;
                }
            }
            const double zSpan = ( hitLayers >= 2 && maxZ > minZ )
                                 ? ( maxZ - minZ )
                                 : std::abs( layerZ( topL ) - layerZ( botL ) );
            aOutViaZMm += std::max( 0.05, zSpan );
        }
        else
        {
            aOutCopperMm += pcbIUScale.IUTomm( tr->GetLength() );
        }
    }
}

// Measure full 3-way net length (Track + Via Z + Series 2-pin passive body & chained net when unambiguous 2-pad hop)
static double MeasureStandaloneNet3WayMm( const BOARD* aBoard,
                                          const std::map<PCB_LAYER_ID, double>& aLayerZMm,
                                          int aStartNetCode,
                                          double* aOutViaZOnStartNetMm = nullptr,
                                          double* aOutPassiveAndChainedMm = nullptr )
{
    if( aOutViaZOnStartNetMm )
        *aOutViaZOnStartNetMm = 0.0;
    if( aOutPassiveAndChainedMm )
        *aOutPassiveAndChainedMm = 0.0;
    if( !aBoard || aStartNetCode <= 0 )
        return 0.0;

    double startCuMm   = 0.0;
    double startViaZMm = 0.0;
    MeasureNetCopperAndViaZRawMm( aBoard, aLayerZMm, aStartNetCode, startCuMm, startViaZMm );
    if( aOutViaZOnStartNetMm )
        *aOutViaZOnStartNetMm = startViaZMm;

    // Detect unambiguous 2-pin series passive attached to a 2-pad point-to-point signal net
    std::unordered_map<int, int> netPadCounts;
    for( const FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( !fp )
            continue;
        for( const PAD* p : fp->Pads() )
        {
            if( p && p->GetNetCode() > 0 )
                netPadCounts[p->GetNetCode()]++;
        }
    }

    double passiveAndChainedMm = 0.0;
    if( netPadCounts[aStartNetCode] == 2 )
    {
        std::unordered_set<int> visitedNets = { aStartNetCode };
        int curNet = aStartNetCode;
        for( int hop = 0; hop < 2; ++hop )
        {
            const FOOTPRINT* matchedPassive = nullptr;
            const PAD*       entryPad       = nullptr;
            const PAD*       exitPad        = nullptr;
            for( const FOOTPRINT* fp : aBoard->Footprints() )
            {
                if( !IsTuningTwoPinSeriesPassive( fp ) )
                    continue;
                const PAD* p0 = fp->Pads()[0];
                const PAD* p1 = fp->Pads()[1];
                if( p0->GetNetCode() == curNet && visitedNets.count( p1->GetNetCode() ) == 0
                    && netPadCounts[p1->GetNetCode()] == 2 )
                {
                    matchedPassive = fp;
                    entryPad       = p0;
                    exitPad        = p1;
                    break;
                }
                if( p1->GetNetCode() == curNet && visitedNets.count( p0->GetNetCode() ) == 0
                    && netPadCounts[p0->GetNetCode()] == 2 )
                {
                    matchedPassive = fp;
                    entryPad       = p1;
                    exitPad        = p0;
                    break;
                }
            }
            if( !matchedPassive || !entryPad || !exitPad )
                break;

            const VECTOR2I bodyD  = exitPad->GetPosition() - entryPad->GetPosition();
            const double   bodyMm = pcbIUScale.IUTomm(
                    std::hypot( static_cast<double>( bodyD.x ), static_cast<double>( bodyD.y ) ) );
            double nextCuMm   = 0.0;
            double nextViaZMm = 0.0;
            MeasureNetCopperAndViaZRawMm( aBoard, aLayerZMm, exitPad->GetNetCode(), nextCuMm, nextViaZMm );
            passiveAndChainedMm += bodyMm + nextCuMm + nextViaZMm;
            visitedNets.insert( exitPad->GetNetCode() );
            curNet = exitPad->GetNetCode();
        }
    }

    if( aOutPassiveAndChainedMm )
        *aOutPassiveAndChainedMm = passiveAndChainedMm;

    return startCuMm + startViaZMm + passiveAndChainedMm;
}

struct XSignalMember3WayBreakdown
{
    double                                  totalMm = 0.0;
    bool                                    routed  = false;
    std::unordered_map<std::string, double> hopCopperMm;
    std::unordered_map<std::string, double> hopViaZMm;
    double                                  passiveBodyMm = 0.0;
};

static XSignalMember3WayBreakdown MeasureXSignalMember3Way(
        const BOARD* aBoard, const std::map<PCB_LAYER_ID, double>& aLayerZMm,
        const lixteen::pcb::XSignalGroupSpec& aGroup, const lixteen::pcb::XSignalMemberSpec& aMember )
{
    XSignalMember3WayBreakdown res;
    if( !aBoard )
        return res;

    const PAD* curPad = FindTuningPad( aBoard, wxString::FromUTF8( aMember.src_ref ),
                                       wxString::FromUTF8( aMember.src_pad ) );
    const PAD* dstPad = FindTuningPad( aBoard, wxString::FromUTF8( aMember.dst_ref ),
                                       wxString::FromUTF8( aMember.dst_pad ) );

    if( curPad && dstPad )
    {
        bool   allRouted = true;
        double sumCu     = 0.0;
        double sumViaZ   = 0.0;
        double sumBody   = 0.0;

        for( const std::string& passRefUtf8 : aMember.series_passives )
        {
            const wxString   passRef = wxString::FromUTF8( passRefUtf8 );
            const FOOTPRINT* pFp     = nullptr;
            for( const FOOTPRINT* fp : aBoard->Footprints() )
            {
                if( fp && fp->GetReferenceAsString().IsSameAs( passRef, false ) )
                {
                    pFp = fp;
                    break;
                }
            }
            if( !pFp || pFp->Pads().size() != 2 )
            {
                allRouted = false;
                break;
            }
            const PAD* p0       = pFp->Pads()[0];
            const PAD* p1       = pFp->Pads()[1];
            const PAD* entryPad = ( p0->GetNetCode() == curPad->GetNetCode() ) ? p0 : p1;
            const PAD* exitPad  = ( entryPad == p0 ) ? p1 : p0;

            const TuningHop3Way hop = MeasureHopBetweenPads3Way(
                    aBoard, aLayerZMm, curPad->GetNetCode(), curPad, entryPad, aGroup.include_via_z );
            const std::string hopNet = WxToUtf8Tuning( curPad->GetNetname() );
            res.hopCopperMm[hopNet] += hop.copperMm;
            res.hopViaZMm[hopNet]   += hop.viaZMm;
            sumCu   += hop.copperMm;
            sumViaZ += hop.viaZMm;
            if( !hop.routed )
                allRouted = false;

            if( aGroup.bridge_passive )
            {
                const VECTOR2I bodyD = exitPad->GetPosition() - entryPad->GetPosition();
                sumBody += pcbIUScale.IUTomm(
                        std::hypot( static_cast<double>( bodyD.x ), static_cast<double>( bodyD.y ) ) );
            }
            curPad = exitPad;
        }

        const TuningHop3Way lastHop = MeasureHopBetweenPads3Way(
                aBoard, aLayerZMm, curPad->GetNetCode(), curPad, dstPad, aGroup.include_via_z );
        const std::string lastNet = WxToUtf8Tuning( curPad->GetNetname() );
        res.hopCopperMm[lastNet] += lastHop.copperMm;
        res.hopViaZMm[lastNet]   += lastHop.viaZMm;
        sumCu   += lastHop.copperMm;
        sumViaZ += lastHop.viaZMm;
        if( !lastHop.routed )
            allRouted = false;

        if( allRouted && ( sumCu + sumViaZ + sumBody ) > 1e-6 )
        {
            res.passiveBodyMm = sumBody;
            res.totalMm       = sumCu + sumViaZ + sumBody;
            res.routed        = true;
            return res;
        }
    }

    // Fallback when pads are partially unrouted or net-only member spec: sum per-net copper + via Z + passive bodies
    double total = 0.0;
    for( const std::string& netUtf8 : aMember.net_chain )
    {
        NETINFO_ITEM* ni = aBoard->FindNet( wxString::FromUTF8( netUtf8 ) );
        if( !ni || ni->GetNetCode() <= 0 )
            continue;
        double cuMm   = 0.0;
        double viaZMm = 0.0;
        MeasureNetCopperAndViaZRawMm( aBoard, aLayerZMm, ni->GetNetCode(), cuMm, viaZMm );
        const double effViaZ = aGroup.include_via_z ? viaZMm : 0.0;
        res.hopCopperMm[netUtf8] += cuMm;
        res.hopViaZMm[netUtf8]   += effViaZ;
        total += cuMm + effViaZ;
    }
    if( aGroup.bridge_passive )
    {
        for( const std::string& passRefUtf8 : aMember.series_passives )
        {
            const wxString passRef = wxString::FromUTF8( passRefUtf8 );
            for( const FOOTPRINT* fp : aBoard->Footprints() )
            {
                if( fp && fp->GetReferenceAsString().IsSameAs( passRef, false ) && fp->Pads().size() == 2 )
                {
                    const VECTOR2I bodyD = fp->Pads()[1]->GetPosition() - fp->Pads()[0]->GetPosition();
                    const double bodyMm  = pcbIUScale.IUTomm(
                            std::hypot( static_cast<double>( bodyD.x ), static_cast<double>( bodyD.y ) ) );
                    res.passiveBodyMm += bodyMm;
                    total += bodyMm;
                    break;
                }
            }
        }
    }
    res.totalMm = total;
    res.routed  = ( total > 1e-6 );
    return res;
}

struct LiveTuning3WayAdjustment
{
    bool   hasXSignalGroup   = false;
    double refTotalMm        = 0.0;
    double toleranceMm       = 0.50;
    double extraOverPlacerMm = 0.0; // Added to placer->TuningLengthResult() so HUD == Setup Table == DRC!
};

static LiveTuning3WayAdjustment ResolveLive3WayAdjustmentForNet(
        BOARD* aBoard, const std::map<PCB_LAYER_ID, double>& aLayerZMm,
        const std::vector<lixteen::pcb::XSignalGroupSpec>& aGroups,
        const NETINFO_ITEM* aNet )
{
    LiveTuning3WayAdjustment adj;
    if( !aBoard || !aNet || aNet->GetNetCode() <= 0 )
        return adj;

    const std::string netUtf8             = WxToUtf8Tuning( aNet->GetNetname() );
    const bool        placerCountsViaZ    = aBoard->GetDesignSettings().m_UseHeightForLengthCalcs;

    for( const auto& g : aGroups )
    {
        int matchedIdx = -1;
        for( size_t mi = 0; mi < g.members.size(); ++mi )
        {
            for( const std::string& n : g.members[mi].net_chain )
            {
                if( n == netUtf8 )
                {
                    matchedIdx = static_cast<int>( mi );
                    break;
                }
            }
            if( matchedIdx >= 0 )
                break;
        }
        if( matchedIdx < 0 )
            continue;

        std::vector<XSignalMember3WayBreakdown> measured( g.members.size() );
        for( size_t mi = 0; mi < g.members.size(); ++mi )
            measured[mi] = MeasureXSignalMember3Way( aBoard, aLayerZMm, g, g.members[mi] );

        int refIdx = g.ref_index;
        if( refIdx < 0 || static_cast<size_t>( refIdx ) >= g.members.size() )
        {
            double maxLen = -1.0;
            for( size_t mi = 0; mi < g.members.size(); ++mi )
            {
                if( measured[mi].routed && measured[mi].totalMm > maxLen )
                {
                    maxLen = measured[mi].totalMm;
                    refIdx = static_cast<int>( mi );
                }
            }
            if( refIdx < 0 && !g.members.empty() )
                refIdx = 0;
        }

        const double refTotalMm = ( refIdx >= 0 && static_cast<size_t>( refIdx ) < measured.size() )
                                  ? measured[static_cast<size_t>( refIdx )].totalMm
                                  : 0.0;
        const auto&  myBreak    = measured[static_cast<size_t>( matchedIdx )];

        // Compute what PNS::MEANDER_PLACER natively measures on `netUtf8` before meandering,
        // so `placerLive + extraOverPlacerMm` equals the exact 3-way xSignal member total!
        double rawNetCuMm   = 0.0;
        double rawNetViaZMm = 0.0;
        MeasureNetCopperAndViaZRawMm( aBoard, aLayerZMm, aNet->GetNetCode(), rawNetCuMm, rawNetViaZMm );
        const double hopCuIt = ( myBreak.hopCopperMm.count( netUtf8 ) > 0 )
                               ? myBreak.hopCopperMm.at( netUtf8 )
                               : rawNetCuMm;
        const double placerBaseMm = ( rawNetCuMm > 1e-6 ? rawNetCuMm : hopCuIt )
                                  + ( placerCountsViaZ ? rawNetViaZMm : 0.0 );

        adj.hasXSignalGroup   = ( refTotalMm > 0.01 );
        adj.refTotalMm        = refTotalMm;
        adj.toleranceMm       = std::max( 0.01, g.tolerance_mm );
        adj.extraOverPlacerMm = myBreak.totalMm - placerBaseMm;
        return adj;
    }

    // Even without an explicit xSignal group, include Via-Z barrel (when placer didn't) + series 2-pin passive body!
    double startViaZMm         = 0.0;
    double passiveAndChainedMm = 0.0;
    (void)MeasureStandaloneNet3WayMm( aBoard, aLayerZMm, aNet->GetNetCode(),
                                      &startViaZMm, &passiveAndChainedMm );
    adj.extraOverPlacerMm = ( placerCountsViaZ ? 0.0 : startViaZMm ) + passiveAndChainedMm;
    return adj;
}

} // namespace


std::vector<EDA_ITEM*> PCB_TUNING_PATTERN::GetPreviewItems( GENERATOR_TOOL* aTool,
                                                            PCB_BASE_EDIT_FRAME* aFrame,
                                                            bool aStatusItemsOnly )
{
    std::vector<EDA_ITEM*> previewItems;
    KIGFX::VIEW*           view = aFrame->GetCanvas()->GetView();

    if( auto* placer = dynamic_cast<PNS::MEANDER_PLACER_BASE*>( aTool->Router()->Placer() ) )
    {
        if( !aStatusItemsOnly )
        {
            PNS::ITEM_SET items = placer->TunedPath();

            for( PNS::ITEM* item : items )
                previewItems.push_back( new ROUTER_PREVIEW_ITEM( item,
                                                                  aTool->Router()->GetInterface(),
                                                                  view, PNS_HOVER_ITEM ) );
        }

        TUNING_STATUS_VIEW_ITEM* statusItem = new TUNING_STATUS_VIEW_ITEM( aFrame );

        if( m_tuningMode == DIFF_PAIR_SKEW )
        {
            if( m_settings.m_isTimeDomain )
                statusItem->SetMinMax( m_settings.m_targetSkewDelay.Min(), m_settings.m_targetSkewDelay.Max() );
            else
                statusItem->SetMinMax( m_settings.m_targetSkew.Min(), m_settings.m_targetSkew.Max() );
        }
        else
        {
            if( m_settings.m_isTimeDomain )
            {
                if( m_settings.m_targetLengthDelay.Opt() == PNS::MEANDER_SETTINGS::DELAY_UNCONSTRAINED )
                {
                    statusItem->ClearMinMax();
                }
                else
                {
                    statusItem->SetMinMax( static_cast<double>( m_settings.m_targetLengthDelay.Min() ),
                                           static_cast<double>( m_settings.m_targetLengthDelay.Max() ) );
                }
            }
            else
            {
                if( m_settings.m_targetLength.Opt() == PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED )
                {
                    statusItem->ClearMinMax();
                }
                else
                {
                    statusItem->SetMinMax( static_cast<double>( m_settings.m_targetLength.Min() ),
                                           static_cast<double>( m_settings.m_targetLength.Max() ) );
                }
            }
        }

        statusItem->SetIsTimeDomain( m_settings.m_isTimeDomain );

        if( m_tuningMode == DIFF_PAIR_SKEW )
        {
            if( m_settings.m_isTimeDomain )
                statusItem->SetCurrent( static_cast<double>( placer->TuningDelayResult() ), _( "current skew" ) );
            else
                statusItem->SetCurrent( static_cast<double>( placer->TuningLengthResult() ), _( "current skew" ) );
        }
        else
        {
            if( m_settings.m_isTimeDomain )
                statusItem->SetCurrent( static_cast<double>( placer->TuningDelayResult() ), _( "current delay" ) );
            else
                statusItem->SetCurrent( static_cast<double>( placer->TuningLengthResult() ), _( "current length" ) );
        }

        statusItem->SetPosition( aFrame->GetToolManager()->GetMousePosition() );

        // M9.2 + P0-6 Populate real 3-way (Track + Via Z + Series Passive Body) stackup mil / ps + intra-pair skew floating HUD data
        if( BOARD* brd = aFrame->GetBoard() )
        {
            const lixteen::pcb::StackupSnapshot snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( brd );
            const std::map<PCB_LAYER_ID, double> layerZMm = BuildBoardLayerZMapMm( brd );
            std::vector<lixteen::pcb::XSignalGroupSpec> liveXSignalGroups;
            LoadBoardXSignalGroupsWithFallback( brd, aFrame, liveXSignalGroups );

            const PCB_LAYER_ID pcbLayer = aTool->Router()->GetInterface()->GetBoardLayerFromPNSLayer( placer->CurrentLayer() );
            const wxString layerWx = brd->GetLayerName( pcbLayer );
            const std::string layerUtf8 = WxToUtf8Tuning( layerWx ).empty() ? std::string( "F.Cu" ) : WxToUtf8Tuning( layerWx );
            const int cuIdx = lixteen::pcb::ResolveCopperLayerIndexByName( snap, layerUtf8 );

            lixteen::pcb::ImpedanceGeometryParams gp;
            gp.copper_layer_index = cuIdx;
            gp.is_differential    = ( m_tuningMode != SINGLE );
            gp.width_mm           = ( m_trackWidth > 0 ) ? std::max( 0.025, pcbIUScale.IUTomm( m_trackWidth ) ) : 0.20;
            gp.diff_gap_mm        = ( m_diffPairGap > 0 ) ? std::max( 0.025, pcbIUScale.IUTomm( m_diffPairGap ) ) : 0.15;
            const auto impRes = lixteen::pcb::AnalyzeTraceImpedance( snap, gp );

            lixteen::cad::DiffPairTuningHudInput hudIn;
            hudIn.delay_ps_per_mm = ( impRes.valid && impRes.delay_ps_per_mm > 1.0 ) ? impRes.delay_ps_per_mm : 6.10;
            hudIn.layer_name      = layerUtf8;
            hudIn.mode            = ( m_tuningMode == DIFF_PAIR )
                                            ? lixteen::cad::TuningHudMode::DiffPairLength
                                            : ( m_tuningMode == DIFF_PAIR_SKEW
                                                        ? lixteen::cad::TuningHudMode::DiffPairSkew
                                                        : lixteen::cad::TuningHudMode::SingleLength );

            const auto nets = placer->CurrentNets();
            NETINFO_ITEM* primaryNetItem = nullptr;
            if( !nets.empty() )
            {
                primaryNetItem = static_cast<NETINFO_ITEM*>( nets[0] );
                if( primaryNetItem )
                    hudIn.net_label = WxToUtf8Tuning( primaryNetItem->GetShortNetname() );
                if( nets.size() >= 2 )
                {
                    if( NETINFO_ITEM* n1 = static_cast<NETINFO_ITEM*>( nets[1] ) )
                        hudIn.net_label += " / " + WxToUtf8Tuning( n1->GetShortNetname() );
                }
            }

            if( m_tuningMode == DIFF_PAIR_SKEW )
            {
                const double skMm = pcbIUScale.IUTomm( placer->TuningLengthResult() );
                hudIn.current_len_mm   = std::abs( skMm );
                hudIn.has_skew         = true;
                hudIn.skew_mm          = skMm;
                hudIn.has_target_range = true;
                hudIn.target_min_mm    = pcbIUScale.IUTomm( m_settings.m_targetSkew.Min() );
                hudIn.target_max_mm    = pcbIUScale.IUTomm( m_settings.m_targetSkew.Max() );
                hudIn.max_skew_tol_mm  = std::max( 0.05, std::abs( hudIn.target_max_mm ) );
            }
            else
            {
                const LiveTuning3WayAdjustment adj3Way =
                        ( !m_settings.m_overrideCustomRules && primaryNetItem )
                        ? ResolveLive3WayAdjustmentForNet( brd, layerZMm, liveXSignalGroups, primaryNetItem )
                        : LiveTuning3WayAdjustment{};

                hudIn.current_len_mm = std::max(
                        0.0, pcbIUScale.IUTomm( placer->TuningLengthResult() ) + adj3Way.extraOverPlacerMm );

                if( adj3Way.hasXSignalGroup && !m_settings.m_isTimeDomain )
                {
                    hudIn.has_target_range = true;
                    hudIn.target_min_mm    = std::max( 0.0, adj3Way.refTotalMm - adj3Way.toleranceMm );
                    hudIn.target_max_mm    = adj3Way.refTotalMm + adj3Way.toleranceMm;
                    statusItem->SetMinMax( static_cast<double>( pcbIUScale.mmToIU( hudIn.target_min_mm ) ),
                                           static_cast<double>( pcbIUScale.mmToIU( hudIn.target_max_mm ) ) );
                    statusItem->SetCurrent( static_cast<double>( pcbIUScale.mmToIU( hudIn.current_len_mm ) ),
                                            _( "current length" ) );
                }
                else
                {
                    if( m_settings.m_targetLength.Opt() != PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED )
                    {
                        hudIn.has_target_range = true;
                        hudIn.target_min_mm    = pcbIUScale.IUTomm( m_settings.m_targetLength.Min() )
                                               + adj3Way.extraOverPlacerMm;
                        hudIn.target_max_mm    = pcbIUScale.IUTomm( m_settings.m_targetLength.Max() )
                                               + adj3Way.extraOverPlacerMm;
                    }
                    if( !m_settings.m_isTimeDomain && std::abs( adj3Way.extraOverPlacerMm ) > 1e-6 )
                    {
                        statusItem->SetCurrent( static_cast<double>( pcbIUScale.mmToIU( hudIn.current_len_mm ) ),
                                                _( "current length" ) );
                    }
                }

                if( auto* dpPlacer = dynamic_cast<PNS::DP_MEANDER_PLACER*>( placer ) )
                {
                    // Measure full-board 3-way net lengths (Track + Via Z + Series Passive Body) for P & N
                    // so intra-pair skew reflects all layers, vias, and AC-coupling series passives.
                    const auto dpNets = dpPlacer->CurrentNets();
                    if( dpNets.size() >= 2 && brd )
                    {
                        auto* niP = static_cast<NETINFO_ITEM*>( dpNets[0] );
                        auto* niN = static_cast<NETINFO_ITEM*>( dpNets[1] );
                        if( niP && niN )
                        {
                            const double lenP = MeasureStandaloneNet3WayMm( brd, layerZMm, niP->GetNetCode() );
                            const double lenN = MeasureStandaloneNet3WayMm( brd, layerZMm, niN->GetNetCode() );
                            hudIn.has_skew    = true;
                            hudIn.skew_mm     = lenP - lenN;
                        }
                    }
                    else
                    {
                        auto pair = dpPlacer->GetOriginPair();
                        const double lenP = pcbIUScale.IUTomm( pair.PLine().CLine().Length() );
                        const double lenN = pcbIUScale.IUTomm( pair.NLine().CLine().Length() );
                        hudIn.has_skew    = true;
                        hudIn.skew_mm     = lenP - lenN;
                    }
                }
            }

            const auto hudOut = lixteen::cad::ComputeDiffPairTuningHudMetrics( hudIn );
            statusItem->SetLixteenHudData( hudOut.headline, hudOut.length_line, hudOut.skew_delay_line,
                                           static_cast<int>( hudOut.status ), hudOut.progress_0_to_1 );
        }

        previewItems.push_back( statusItem );
    }

    return previewItems;
}


void PCB_TUNING_PATTERN::GetMsgPanelInfo( EDA_DRAW_FRAME* aFrame,
                                          std::vector<MSG_PANEL_ITEM>& aList )
{
    wxString      msg;
    NETINFO_ITEM* primaryNet = nullptr;
    NETINFO_ITEM* coupledNet = nullptr;
    PCB_TRACK*    primaryItem = nullptr;
    PCB_TRACK*    coupledItem = nullptr;
    NETCLASS*     netclass = nullptr;
    int           width = 0;
    bool          mixedWidth = false;

    EDA_DATA_TYPE unitType = m_settings.m_isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;

    aList.emplace_back( _( "Type" ), GetFriendlyName() );

    for( EDA_ITEM* member : GetItems() )
    {
        if( PCB_TRACK* track = dynamic_cast<PCB_TRACK*>( member ) )
        {
            if( !primaryNet )
            {
                primaryItem = track;
                primaryNet = track->GetNet();
            }
            else if( !coupledNet && track->GetNet() != primaryNet )
            {
                coupledItem = track;
                coupledNet = track->GetNet();
            }

            if( !netclass )
                netclass = track->GetEffectiveNetClass();

            if( !width )
                width = track->GetWidth();
            else if( width != track->GetWidth() )
                mixedWidth = true;
        }
    }

    if( coupledNet )
    {
        aList.emplace_back( _( "Nets" ), UnescapeString( primaryNet->GetNetname() )
                                         + wxS( ", " )
                                         + UnescapeString( coupledNet->GetNetname() ) );
    }
    else if( primaryNet )
    {
        aList.emplace_back( _( "Net" ), UnescapeString( primaryNet->GetNetname() ) );
    }

    if( netclass )
        aList.emplace_back( _( "Resolved Netclass" ),
                            UnescapeString( netclass->GetHumanReadableName() ) );

    aList.emplace_back( _( "Layer" ), LayerMaskDescribe() );

    if( width && !mixedWidth )
        aList.emplace_back( _( "Width" ), aFrame->MessageTextFromValue( width ) );

    BOARD*                       board = GetBoard();
    std::shared_ptr<DRC_ENGINE>& drcEngine = board->GetDesignSettings().m_DRCEngine;
    DRC_CONSTRAINT               constraint;

    // Display full track length (in Pcbnew)
    if( board && primaryItem && primaryItem->GetNetCode() > 0 )
    {
        int    count = 0;
        double trackLen = 0.0;
        double lenPadToDie = 0.0;
        double trackDelay = 0.0;
        double delayPadToDie = 0.0;

        std::tie( count, trackLen, lenPadToDie, trackDelay, delayPadToDie ) = board->GetTrackLength( *primaryItem );

        if( coupledItem && coupledItem->GetNetCode() > 0 )
        {
            double coupledLen = 0.0;
            double coupledLenPadToDie = 0.0;
            double coupledTrackDelay = 0.0;
            double doubledDelayPadToDie = 0.0;

            std::tie( count, coupledLen, coupledLenPadToDie, coupledTrackDelay, doubledDelayPadToDie ) =
                    board->GetTrackLength( *coupledItem );

            if( trackDelay == 0.0 || coupledTrackDelay == 0.0 )
            {
                aList.emplace_back( _( "Routed Lengths" ), aFrame->MessageTextFromValue( trackLen ) + wxS( ", " )
                                                                   + aFrame->MessageTextFromValue( coupledLen ) );
            }
            else
            {
                aList.emplace_back(
                        _( "Routed Delays" ),
                        aFrame->MessageTextFromValue( trackDelay, true, EDA_DATA_TYPE::TIME ) + wxS( ", " )
                                + aFrame->MessageTextFromValue( coupledTrackDelay, true, EDA_DATA_TYPE::TIME ) );
            }
        }
        else
        {
            if( trackDelay == 0.0 )
            {
                aList.emplace_back( _( "Routed Length" ), aFrame->MessageTextFromValue( trackLen ) );
            }
            else
            {
                aList.emplace_back( _( "Routed Delay" ),
                                    aFrame->MessageTextFromValue( trackDelay, true, EDA_DATA_TYPE::TIME ) );
            }
        }

        if( lenPadToDie != 0 && delayPadToDie == 0.0 )
        {
            msg = aFrame->MessageTextFromValue( lenPadToDie );
            aList.emplace_back( _( "Pad To Die Length" ), msg );

            msg = aFrame->MessageTextFromValue( trackLen + lenPadToDie );
            aList.emplace_back( _( "Full Length" ), msg );
        }
        else if( delayPadToDie > 0.0 )
        {
            msg = aFrame->MessageTextFromValue( delayPadToDie, true, EDA_DATA_TYPE::TIME );
            aList.emplace_back( _( "Pad To Die Delay" ), msg );

            msg = aFrame->MessageTextFromValue( trackDelay + delayPadToDie, true, EDA_DATA_TYPE::TIME );
            aList.emplace_back( _( "Full Delay" ), msg );
        }
    }

    if( m_tuningMode == DIFF_PAIR_SKEW )
    {
        constraint = drcEngine->EvalRules( SKEW_CONSTRAINT, primaryItem, coupledItem, GetLayer() );

        if( constraint.IsNull() || m_settings.m_overrideCustomRules )
        {
            msg = aFrame->MessageTextFromValue( m_settings.m_targetSkew.Opt() );

            aList.emplace_back( wxString::Format( _( "Target Skew: %s" ), msg ),
                                wxString::Format( _( "(from tuning pattern properties)" ) ) );
        }
        else
        {
            msg = aFrame->MessageTextFromMinOptMax( constraint.GetValue() );

            if( !msg.IsEmpty() )
            {
                aList.emplace_back( wxString::Format( _( "Skew Constraints: %s" ), msg ),
                                    wxString::Format( _( "(from %s)" ), constraint.GetName() ) );
            }
        }
    }
    else
    {
        constraint = drcEngine->EvalRules( LENGTH_CONSTRAINT, primaryItem, coupledItem, GetLayer() );

        if( constraint.IsNull() || m_settings.m_overrideCustomRules )
        {
            wxString caption;

            if( m_settings.m_isTimeDomain )
            {
                caption = _( "Target Delay: %s" );
                msg = aFrame->MessageTextFromValue( static_cast<double>( m_settings.m_targetLengthDelay.Opt() ), true,
                                                    EDA_DATA_TYPE::TIME );
            }
            else
            {
                caption = _( "Target Length: %s" );
                msg = aFrame->MessageTextFromValue( static_cast<double>( m_settings.m_targetLength.Opt() ) );
            }

            aList.emplace_back( wxString::Format( caption, msg ),
                                wxString::Format( _( "(from tuning pattern properties)" ) ) );
        }
        else
        {
            msg = aFrame->MessageTextFromMinOptMax( constraint.GetValue(), unitType );

            wxString caption = m_settings.m_isTimeDomain ? _( "Delay Constraints: %s" ) : _( "Length Constraints: %s" );

            if( !msg.IsEmpty() )
            {
                aList.emplace_back( wxString::Format( caption, msg ),
                                    wxString::Format( _( "(from %s)" ), constraint.GetName() ) );
            }
        }
    }
}


const wxString PCB_TUNING_PATTERN::DISPLAY_NAME = _HKI( "Tuning Pattern" );
const wxString PCB_TUNING_PATTERN::GENERATOR_TYPE = wxS( "tuning_pattern" );


using SCOPED_DRAW_MODE = SCOPED_SET_RESET<DRAWING_TOOL::MODE>;


#define HITTEST_THRESHOLD_PIXELS 5


int DRAWING_TOOL::PlaceTuningPattern( const TOOL_EVENT& aEvent )
{
    if( m_isFootprintEditor )
        return 0;

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    m_frame->PushTool( aEvent );
    Activate();

    BOARD*                       board = m_frame->GetBoard();
    BOARD_DESIGN_SETTINGS&       bds = board->GetDesignSettings();
    std::shared_ptr<DRC_ENGINE>& drcEngine = bds.m_DRCEngine;
    GENERATOR_TOOL*              generatorTool = m_toolMgr->GetTool<GENERATOR_TOOL>();
    PNS::ROUTER*                 router = generatorTool->Router();
    PNS::ROUTER_MODE             routerMode = aEvent.Parameter<PNS::ROUTER_MODE>();
    LENGTH_TUNING_MODE           mode = fromPNSMode( routerMode );
    m_lixteenTuningMode = static_cast<int>( mode );
    PNS::MEANDER_SETTINGS&       meanderSettings =
        ( mode == DIFF_PAIR )      ? bds.m_DiffPairMeanderSettings
      : ( mode == DIFF_PAIR_SKEW ) ? bds.m_SkewMeanderSettings
                                   : bds.m_SingleTrackMeanderSettings;

    KIGFX::VIEW_CONTROLS*    controls = getViewControls();
    PCB_SELECTION_TOOL*      selectionTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    GENERAL_COLLECTORS_GUIDE guide = m_frame->GetCollectorsGuide();
    SCOPED_DRAW_MODE         scopedDrawMode( m_mode, MODE::TUNING );

    m_pickerItem = nullptr;
    m_tuningPattern = nullptr;

    // Add a VIEW_GROUP that serves as a preview for the new item
    m_preview.Clear();
    m_view->Add( &m_preview );

    // Load Lixteen xSignals / Match Groups sidecar (.kicad_pcb stem with .kicad_pro legacy fallback)
    // once per tuning session so 7/8/9 auto-resolve 3-way (Track + Via Z + Series Passive Body) targets!
    std::vector<lixteen::pcb::XSignalGroupSpec> xsignalGroups;
    std::map<PCB_LAYER_ID, double>              boardLayerZMm;
    auto refreshBoardNetLengths = [&]()
    {
        boardLayerZMm = BuildBoardLayerZMapMm( board );
    };
    if( board )
    {
        refreshBoardNetLengths();
        LoadBoardXSignalGroupsWithFallback( board, m_frame, xsignalGroups );
    }

    auto applyCommonSettings =
            [&]( PCB_TUNING_PATTERN* aPattern, BOARD_CONNECTED_ITEM* aRefItem = nullptr )
            {
                const auto& origTargetLength = aPattern->GetSettings().m_targetLength;
                const auto& origTargetSkew   = aPattern->GetSettings().m_targetSkew;

                aPattern->GetSettings() = meanderSettings;

                if( meanderSettings.m_targetLength.IsNull() )
                    aPattern->GetSettings().m_targetLength = origTargetLength;

                if( meanderSettings.m_targetSkew.IsNull() )
                    aPattern->GetSettings().m_targetSkew = origTargetSkew;

                // Auto-resolve 3-way xSignals Match Group target (subtracting Via-Z & Series Passive Body
                // not natively tracked by PNS::MEANDER_PLACER so HUD Δ = 0.00 mm == Setup Table == DRC!).
                if( mode != DIFF_PAIR_SKEW && !meanderSettings.m_overrideCustomRules &&
                    !xsignalGroups.empty() && aRefItem && aRefItem->GetNet() )
                {
                    const LiveTuning3WayAdjustment adj = ResolveLive3WayAdjustmentForNet(
                            board, boardLayerZMm, xsignalGroups, aRefItem->GetNet() );
                    if( adj.hasXSignalGroup && adj.refTotalMm > 0.1 )
                    {
                        const double placerOptMm = std::max( 0.2, adj.refTotalMm - adj.extraOverPlacerMm );
                        const double placerMinMm = std::max( 0.0, placerOptMm - adj.toleranceMm );
                        const double placerMaxMm = placerOptMm + adj.toleranceMm;
                        aPattern->GetSettings().m_isTimeDomain = false;
                        aPattern->GetSettings().m_targetLength.SetMin( pcbIUScale.mmToIU( placerMinMm ) );
                        aPattern->GetSettings().m_targetLength.SetOpt( pcbIUScale.mmToIU( placerOptMm ) );
                        aPattern->GetSettings().m_targetLength.SetMax( pcbIUScale.mmToIU( placerMaxMm ) );
                    }
                }
            };

    auto updateHoverStatus =
            [&]()
            {
                std::unique_ptr<PCB_TUNING_PATTERN> dummyPattern;

                if( m_pickerItem )
                {
                    dummyPattern.reset( PCB_TUNING_PATTERN::CreateNew( generatorTool, m_frame,
                                                                       m_pickerItem, mode ) );
                    dummyPattern->SetPosition( m_pickerItem->GetFocusPosition() );
                    dummyPattern->SetEnd( m_pickerItem->GetFocusPosition() );
                }

                if( dummyPattern )
                {
                    applyCommonSettings( dummyPattern.get(), m_pickerItem );

                    dummyPattern->EditStart( generatorTool, m_board, nullptr );
                    dummyPattern->Update( generatorTool, m_board, nullptr );

                    m_preview.FreeItems();

                    for( EDA_ITEM* item : dummyPattern->GetPreviewItems( generatorTool, m_frame ) )
                        m_preview.Add( item );

                    generatorTool->Router()->StopRouting();

                    m_view->Update( &m_preview );
                }
                else
                {

                    m_preview.FreeItems();
                    m_view->Update( &m_preview );
                }
            };

    auto updateTuningPattern =
            [&]()
            {
                if( m_tuningPattern && m_tuningPattern->GetPosition() != m_tuningPattern->GetEnd() )
                {
                    applyCommonSettings( m_tuningPattern, m_pickerItem );
                    m_tuningPattern->EditStart( generatorTool, m_board, nullptr );
                    m_tuningPattern->Update( generatorTool, m_board, nullptr );

                    m_preview.FreeItems();

                    for( EDA_ITEM* item : m_tuningPattern->GetPreviewItems( generatorTool, m_frame, true ) )
                        m_preview.Add( item );

                    m_view->Update( &m_preview );
                }
            };

    while( TOOL_EVENT* evt = Wait() )
    {
        VECTOR2D cursorPos = controls->GetMousePosition();

        if( evt->IsCancelInteractive() || evt->IsActivate()
            || ( m_tuningPattern && evt->IsAction( &ACTIONS::undo ) ) )
        {
            if( m_tuningPattern )
            {
                // First click already made; clean up tuning pattern preview
                m_tuningPattern->EditCancel( generatorTool, m_board, nullptr );

                delete m_tuningPattern;
                m_tuningPattern = nullptr;
            }
            else
            {
                break;
            }
        }
        else if( evt->IsMotion() )
        {
            if( !m_tuningPattern )
            {
                // First click not yet made; we're in highlight-net-under-cursor mode

                GENERAL_COLLECTOR collector;
                collector.m_Threshold = KiROUND( getView()->ToWorld( HITTEST_THRESHOLD_PIXELS ) );

                if( m_frame->GetDisplayOptions().m_ContrastModeDisplay != HIGH_CONTRAST_MODE::NORMAL )
                    guide.SetIncludeSecondary( false );
                else
                    guide.SetIncludeSecondary( true );

                guide.SetPreferredLayer( m_frame->GetActiveLayer() );

                collector.Collect( board, { PCB_TRACE_T, PCB_ARC_T }, cursorPos, guide );

                if( collector.GetCount() > 1 )
                    selectionTool->GuessSelectionCandidates( collector, cursorPos );

                m_pickerItem = nullptr;

                if( collector.GetCount() > 0 )
                {
                    double min_dist_sq = std::numeric_limits<double>::max();

                    for( EDA_ITEM* candidate : collector )
                    {
                        VECTOR2I candidatePos;

                        if( candidate->Type() == PCB_TRACE_T )
                        {
                            candidatePos = static_cast<PCB_TRACK*>( candidate )->GetCenter();
                        }
                        else if( candidate->Type() == PCB_ARC_T )
                        {
                            candidatePos = static_cast<PCB_ARC*>( candidate )->GetMid();
                        }

                        double dist_sq = ( cursorPos - candidatePos ).SquaredEuclideanNorm();

                        if( dist_sq < min_dist_sq )
                        {
                            min_dist_sq = dist_sq;
                            m_pickerItem = static_cast<BOARD_CONNECTED_ITEM*>( candidate );
                        }
                    }
                }

                updateHoverStatus();
            }
            else
            {
                // First click already made; we're in preview-tuning-pattern mode

                m_tuningPattern->SetEnd( cursorPos );
                m_tuningPattern->UpdateSideFromEnd();

                updateTuningPattern();
            }
        }
        else if( evt->IsClick( BUT_LEFT ) )
        {
            if( m_pickerItem && !m_tuningPattern )
            {
                // First click; create a tuning pattern

                if( dynamic_cast<PCB_TUNING_PATTERN*>( m_pickerItem->GetParentGroup() ) )
                {
                    m_frame->ShowInfoBarWarning( _( "Unable to tune segments inside other "
                                                    "tuning patterns." ) );
                }
                else
                {
                    m_preview.FreeItems();

                    m_frame->SetActiveLayer( m_pickerItem->GetLayer() );
                    m_tuningPattern = PCB_TUNING_PATTERN::CreateNew( generatorTool, m_frame,
                                                                     m_pickerItem, mode );

                    applyCommonSettings( m_tuningPattern, m_pickerItem );

                    int      dummyDist;
                    int      dummyClearance = std::numeric_limits<int>::max() / 2;
                    VECTOR2I closestPt;

                    // With an artificially-large clearance this can't *not* collide, but the
                    // if stmt keeps Coverity happy....
                    if( m_pickerItem->GetEffectiveShape()->Collide( cursorPos, dummyClearance,
                                                                    &dummyDist, &closestPt ) )
                    {
                        m_tuningPattern->SetPosition( closestPt );
                        m_tuningPattern->SetEnd( closestPt );
                    }

                    m_preview.Add( m_tuningPattern->Clone() );
                }
            }
            else if( m_pickerItem && m_tuningPattern )
            {
                // Second click; we're done
                BOARD_COMMIT commit( m_frame );

                m_tuningPattern->EditStart( generatorTool, m_board, &commit );
                m_tuningPattern->Update( generatorTool, m_board, &commit );
                m_tuningPattern->EditFinish( generatorTool, m_board, &commit );

                commit.Push( _( "Tune" ) );
                refreshBoardNetLengths();

                m_tuningPattern = nullptr;
                m_pickerItem = nullptr;
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            PCB_SELECTION dummy;
            m_menu->ShowContextMenu( dummy );
        }
        else if( evt->IsAction( &PCB_ACTIONS::spacingIncrease )
                 || evt->IsAction( &PCB_ACTIONS::spacingDecrease ) )
        {
            const int dir = evt->IsAction( &PCB_ACTIONS::spacingIncrease ) ? 1 : -1;
            if( m_tuningPattern )
            {
                auto* placer = static_cast<PNS::MEANDER_PLACER_BASE*>( router->Placer() );

                if( placer )
                {
                    placer->SpacingStep( dir );
                    m_tuningPattern->SetSpacing( placer->MeanderSettings().m_spacing );
                    meanderSettings.m_spacing = placer->MeanderSettings().m_spacing;

                    updateTuningPattern();
                }
            }
            else
            {
                meanderSettings.m_spacing = std::max( pcbIUScale.mmToIU( 0.1 ),
                                                      meanderSettings.m_spacing + dir * meanderSettings.m_step );
                updateHoverStatus();
            }
        }
        else if( evt->IsAction( &PCB_ACTIONS::amplIncrease )
                 || evt->IsAction( &PCB_ACTIONS::amplDecrease ) )
        {
            const int dir = evt->IsAction( &PCB_ACTIONS::amplIncrease ) ? 1 : -1;
            if( m_tuningPattern )
            {
                auto* placer = static_cast<PNS::MEANDER_PLACER_BASE*>( router->Placer() );

                if( placer )
                {
                    placer->AmplitudeStep( dir );
                    m_tuningPattern->SetMaxAmplitude( placer->MeanderSettings().m_maxAmplitude );
                    meanderSettings.m_maxAmplitude = placer->MeanderSettings().m_maxAmplitude;

                    updateTuningPattern();
                }
            }
            else
            {
                meanderSettings.m_maxAmplitude = std::max( meanderSettings.m_minAmplitude,
                                                           meanderSettings.m_maxAmplitude + dir * meanderSettings.m_step );
                updateHoverStatus();
            }
        }
        else if( evt->IsKeyPressed() && !evt->Modifier( MD_CTRL ) && !evt->Modifier( MD_ALT ) &&
                 evt->KeyCode() == WXK_SPACE )
        {
            // AD habit: Space cycles meander style (Fillet -> Chamfer -> Sawtooth)
            if( meanderSettings.m_cornerStyle == PNS::MEANDER_STYLE_ROUND )
                meanderSettings.m_cornerStyle = PNS::MEANDER_STYLE_CHAMFER;
            else if( meanderSettings.m_cornerStyle == PNS::MEANDER_STYLE_CHAMFER )
                meanderSettings.m_cornerStyle = PNS::MEANDER_STYLE_SAWTOOTH;
            else
                meanderSettings.m_cornerStyle = PNS::MEANDER_STYLE_ROUND;

            if( m_tuningPattern )
            {
                applyCommonSettings( m_tuningPattern, m_pickerItem );
                updateTuningPattern();
            }
            else
            {
                updateHoverStatus();
            }
            const wxString styleLbl = ( meanderSettings.m_cornerStyle == PNS::MEANDER_STYLE_ROUND )
                                          ? _( "圆弧 (Fillet)" )
                                          : ( meanderSettings.m_cornerStyle == PNS::MEANDER_STYLE_SAWTOOTH
                                                  ? _( "锯齿 (Sawtooth)" )
                                                  : _( "45° 折角 (Chamfer)" ) );
            m_frame->ShowInfoBarMsg( wxString::Format( _( "等长绕线样式切换为：%s" ), styleLbl ) );
        }
        else if( evt->IsKeyPressed() && !evt->Modifier( MD_CTRL ) && !evt->Modifier( MD_ALT ) &&
                 ( evt->KeyCode() == 'S' || evt->KeyCode() == 's' ) )
        {
            // Toggle single-sided vs double-sided meander live
            meanderSettings.m_singleSided = !meanderSettings.m_singleSided;
            if( m_tuningPattern )
            {
                applyCommonSettings( m_tuningPattern, m_pickerItem );
                updateTuningPattern();
            }
            else
            {
                updateHoverStatus();
            }
            m_frame->ShowInfoBarMsg( meanderSettings.m_singleSided
                                         ? _( "已切换为：单边蛇形绕线" )
                                         : _( "已切换为：双边对称蛇形绕线" ) );
        }
        else if( evt->IsKeyPressed() && !evt->Modifier( MD_CTRL ) && !evt->Modifier( MD_ALT ) &&
                 ( evt->KeyCode() == 'R' || evt->KeyCode() == 'r' ) && !m_tuningPattern &&
                 mode != DIFF_PAIR_SKEW )
        {
            // AD "Target = From Net": press R while hovering any trace to pick its length as target!
            if( m_pickerItem && m_pickerItem->GetNet() )
            {
                refreshBoardNetLengths();
                const wxString wn    = m_pickerItem->GetNetname();
                const double   refMm = MeasureStandaloneNet3WayMm( board, boardLayerZMm, m_pickerItem->GetNetCode() );
                if( refMm > 0.05 )
                {
                    meanderSettings.m_isTimeDomain        = false;
                    meanderSettings.m_overrideCustomRules = true;
                    meanderSettings.SetTargetLength( pcbIUScale.mmToIU( refMm ) );
                    updateHoverStatus();
                    m_frame->ShowInfoBarMsg( wxString::Format(
                            _( "已吸取参考网络 [%s] 全链路长度：%.2f mm 作为当前等长目标" ), wn, refMm ) );
                }
            }
        }
        else if( evt->IsAction( &PCB_ACTIONS::properties )
                 || evt->IsAction( &PCB_ACTIONS::lengthTunerSettings )
                 || ( evt->IsKeyPressed() && evt->KeyCode() == WXK_TAB ) )
        {
            DRC_CONSTRAINT constraint;

            BOARD_ITEM* ruleSeed = nullptr;
            if( m_tuningPattern && !m_tuningPattern->GetItems().empty() )
                ruleSeed = *m_tuningPattern->GetBoardItems().begin();
            else if( m_pickerItem )
                ruleSeed = m_pickerItem;

            if( ruleSeed )
            {
                constraint = drcEngine->EvalRules( LENGTH_CONSTRAINT, ruleSeed, nullptr,
                                                   ruleSeed->GetLayer() );
            }

            DIALOG_TUNING_PATTERN_PROPERTIES dlg( m_frame, meanderSettings, routerMode, constraint );

            if( dlg.ShowModal() == wxID_OK )
            {
                if( m_tuningPattern )
                    applyCommonSettings( m_tuningPattern, m_pickerItem );

                updateTuningPattern();
            }
        }
        // TODO: It'd be nice to be able to say "don't allow any non-trivial editing actions",
        // but we don't at present have that, so we just knock out some of the egregious ones.
        else if( ZONE_FILLER_TOOL::IsZoneFillAction( evt ) )
        {
            wxBell();
        }
        else
        {
            evt->SetPassEvent();
        }

        controls->CaptureCursor( m_tuningPattern != nullptr );
        controls->SetAutoPan( m_tuningPattern != nullptr );
    }

    controls->CaptureCursor( false );
    controls->SetAutoPan( false );
    controls->ForceCursorPosition( false );
    controls->ShowCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );

    m_preview.FreeItems();
    m_view->Remove( &m_preview );

    m_frame->GetCanvas()->Refresh();

    if( m_tuningPattern )
        selectionTool->AddItemToSel( m_tuningPattern );

    m_frame->PopTool( aEvent );
    return 0;
}


static struct PCB_TUNING_PATTERN_DESC
{
    PCB_TUNING_PATTERN_DESC()
    {
        ENUM_MAP<LENGTH_TUNING_MODE>::Instance()
                .Map( LENGTH_TUNING_MODE::SINGLE, _HKI( "Single track" ) )
                .Map( LENGTH_TUNING_MODE::DIFF_PAIR, _HKI( "Differential pair" ) )
                .Map( LENGTH_TUNING_MODE::DIFF_PAIR_SKEW, _HKI( "Diff pair skew" ) );

        ENUM_MAP<PNS::MEANDER_SIDE>::Instance()
                .Map( PNS::MEANDER_SIDE_LEFT, _HKI( "Left" ) )
                .Map( PNS::MEANDER_SIDE_RIGHT, _HKI( "Right" ) )
                .Map( PNS::MEANDER_SIDE_DEFAULT, _HKI( "Default" ) );

        PROPERTY_MANAGER& propMgr = PROPERTY_MANAGER::Instance();
        REGISTER_TYPE( PCB_TUNING_PATTERN );
        propMgr.AddTypeCast( new TYPE_CAST<PCB_TUNING_PATTERN, PCB_GENERATOR> );
        propMgr.AddTypeCast( new TYPE_CAST<PCB_TUNING_PATTERN, BOARD_ITEM> );
        propMgr.InheritsAfter( TYPE_HASH( PCB_TUNING_PATTERN ), TYPE_HASH( PCB_GENERATOR ) );
        propMgr.InheritsAfter( TYPE_HASH( PCB_TUNING_PATTERN ), TYPE_HASH( BOARD_ITEM ) );

        ENUM_MAP<PCB_LAYER_ID>& layerEnum = ENUM_MAP<PCB_LAYER_ID>::Instance();

        if( layerEnum.Choices().GetCount() == 0 )
        {
            layerEnum.Undefined( UNDEFINED_LAYER );

            for( PCB_LAYER_ID layer : LSET::AllLayersMask() )
                layerEnum.Map( layer, LSET::Name( layer ) );
        }

        auto layer = new PROPERTY_ENUM<PCB_TUNING_PATTERN, PCB_LAYER_ID>(
                _HKI( "Layer" ), &PCB_TUNING_PATTERN::SetLayer, &PCB_TUNING_PATTERN::GetLayer );
        layer->SetChoices( layerEnum.Choices() );
        propMgr.ReplaceProperty( TYPE_HASH( BOARD_ITEM ), _HKI( "Layer" ), layer );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "Width" ),
                                     &PCB_TUNING_PATTERN::SetWidth, &PCB_TUNING_PATTERN::GetWidth,
                                     PROPERTY_DISPLAY::PT_SIZE ) );

        propMgr.AddProperty( new PROPERTY_ENUM<PCB_TUNING_PATTERN, int>( _HKI( "Net" ),
                                     &PCB_TUNING_PATTERN::SetNetCode, &PCB_TUNING_PATTERN::GetNetCode, PT_NET ) );

        const wxString groupTechLayers = _HKI( "Technical Layers" );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, bool>( _HKI( "Soldermask" ),
                                     &PCB_TUNING_PATTERN::SetHasSolderMask, &PCB_TUNING_PATTERN::HasSolderMask ),
                             groupTechLayers );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, std::optional<int>>( _HKI( "Soldermask Margin Override" ),
                                     &PCB_TUNING_PATTERN::SetLocalSolderMaskMargin,
                                     &PCB_TUNING_PATTERN::GetLocalSolderMaskMargin,
                                     PROPERTY_DISPLAY::PT_SIZE ),
                             groupTechLayers );

        const wxString groupTab = _HKI( "Pattern Properties" );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "End X" ),
                                     &PCB_TUNING_PATTERN::SetEndX, &PCB_TUNING_PATTERN::GetEndX,
                                     PROPERTY_DISPLAY::PT_SIZE, ORIGIN_TRANSFORMS::ABS_X_COORD ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "End Y" ),
                                     &PCB_TUNING_PATTERN::SetEndY, &PCB_TUNING_PATTERN::GetEndY,
                                     PROPERTY_DISPLAY::PT_SIZE, ORIGIN_TRANSFORMS::ABS_Y_COORD ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY_ENUM<PCB_TUNING_PATTERN, LENGTH_TUNING_MODE>( _HKI( "Tuning Mode" ),
                                     NO_SETTER( PCB_TUNING_PATTERN, LENGTH_TUNING_MODE ),
                                     &PCB_TUNING_PATTERN::GetTuningMode ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "Min Amplitude" ),
                                     &PCB_TUNING_PATTERN::SetMinAmplitude, &PCB_TUNING_PATTERN::GetMinAmplitude,
                                     PROPERTY_DISPLAY::PT_SIZE, ORIGIN_TRANSFORMS::ABS_X_COORD ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "Max Amplitude" ),
                                     &PCB_TUNING_PATTERN::SetMaxAmplitude, &PCB_TUNING_PATTERN::GetMaxAmplitude,
                                     PROPERTY_DISPLAY::PT_SIZE, ORIGIN_TRANSFORMS::ABS_X_COORD ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY_ENUM<PCB_TUNING_PATTERN, PNS::MEANDER_SIDE>( _HKI( "Initial Side" ),
                                     &PCB_TUNING_PATTERN::SetInitialSide, &PCB_TUNING_PATTERN::GetInitialSide ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "Min Spacing" ),
                                     &PCB_TUNING_PATTERN::SetSpacing, &PCB_TUNING_PATTERN::GetSpacing,
                                     PROPERTY_DISPLAY::PT_SIZE, ORIGIN_TRANSFORMS::ABS_X_COORD ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "Corner Radius %" ),
                                     &PCB_TUNING_PATTERN::SetCornerRadiusPercentage,
                                     &PCB_TUNING_PATTERN::GetCornerRadiusPercentage,
                                     PROPERTY_DISPLAY::PT_DEFAULT, ORIGIN_TRANSFORMS::NOT_A_COORD ),
                             groupTab );

        auto isSkew =
                []( INSPECTABLE* aItem ) -> bool
                {
                    if( PCB_TUNING_PATTERN* pattern = dynamic_cast<PCB_TUNING_PATTERN*>( aItem ) )
                        return pattern->GetTuningMode() == DIFF_PAIR_SKEW;

                    return false;
                };

        auto isTimeDomain = []( INSPECTABLE* aItem ) -> bool
        {
            if( PCB_TUNING_PATTERN* pattern = dynamic_cast<PCB_TUNING_PATTERN*>( aItem ) )
                return pattern->GetSettings().m_isTimeDomain;

            return false;
        };

        auto isLengthIsSpaceDomain = [&]( INSPECTABLE* aItem ) -> bool
        {
            return !isSkew( aItem ) && !isTimeDomain( aItem );
        };

        auto isLengthIsTimeDomain = [&]( INSPECTABLE* aItem ) -> bool
        {
            return !isSkew( aItem ) && isTimeDomain( aItem );
        };

        auto isSkewIsSpaceDomain = [&]( INSPECTABLE* aItem ) -> bool
        {
            return isSkew( aItem ) && !isTimeDomain( aItem );
        };

        auto isSkewIsTimeDomain = [&]( INSPECTABLE* aItem ) -> bool
        {
            return isSkew( aItem ) && isTimeDomain( aItem );
        };

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, std::optional<int>>( _HKI( "Target Length" ),
                                     &PCB_TUNING_PATTERN::SetTargetLength, &PCB_TUNING_PATTERN::GetTargetLength,
                                     PROPERTY_DISPLAY::PT_SIZE, ORIGIN_TRANSFORMS::ABS_X_COORD ),
                             groupTab )
                .SetAvailableFunc( isLengthIsSpaceDomain );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, std::optional<int>>( _HKI( "Target Delay" ),
                                     &PCB_TUNING_PATTERN::SetTargetDelay, &PCB_TUNING_PATTERN::GetTargetDelay,
                                     PROPERTY_DISPLAY::PT_TIME, ORIGIN_TRANSFORMS::NOT_A_COORD ),
                             groupTab )
                .SetAvailableFunc( isLengthIsTimeDomain );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "Target Skew" ),
                                     &PCB_TUNING_PATTERN::SetTargetSkew, &PCB_TUNING_PATTERN::GetTargetSkew,
                                     PROPERTY_DISPLAY::PT_SIZE, ORIGIN_TRANSFORMS::ABS_X_COORD ),
                             groupTab )
                .SetAvailableFunc( isSkewIsSpaceDomain );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, int>( _HKI( "Target Skew Delay" ),
                                     &PCB_TUNING_PATTERN::SetTargetSkewDelay, &PCB_TUNING_PATTERN::GetTargetSkewDelay,
                                     PROPERTY_DISPLAY::PT_TIME, ORIGIN_TRANSFORMS::NOT_A_COORD ),
                             groupTab )
                .SetAvailableFunc( isSkewIsTimeDomain );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, bool>( _HKI( "Override Custom Rules" ),
                                     &PCB_TUNING_PATTERN::SetOverrideCustomRules,
                                     &PCB_TUNING_PATTERN::GetOverrideCustomRules ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, bool>( _HKI( "Single-sided" ),
                                     &PCB_TUNING_PATTERN::SetSingleSided, &PCB_TUNING_PATTERN::IsSingleSided ),
                             groupTab );

        propMgr.AddProperty( new PROPERTY<PCB_TUNING_PATTERN, bool>( _HKI( "Rounded" ),
                                     &PCB_TUNING_PATTERN::SetRounded, &PCB_TUNING_PATTERN::IsRounded ),
                             groupTab );
    }
} _PCB_TUNING_PATTERN_DESC;

ENUM_TO_WXANY( LENGTH_TUNING_MODE )
ENUM_TO_WXANY( PNS::MEANDER_SIDE )

static GENERATORS_MGR::REGISTER<PCB_TUNING_PATTERN> registerMe;

// Also register under the 7.99 name
template <typename T>
struct REGISTER_LEGACY_TUNING_PATTERN
{
    REGISTER_LEGACY_TUNING_PATTERN()
    {
        GENERATORS_MGR::Instance().Register( wxS( "meanders" ), T::DISPLAY_NAME,
                                             []()
                                             {
                                                 return new T;
                                             } );
    }
};

static REGISTER_LEGACY_TUNING_PATTERN<PCB_TUNING_PATTERN> registerMeToo;
