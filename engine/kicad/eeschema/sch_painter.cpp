/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2014 CERN
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * @author Tomasz Wlostowski <tomasz.wlostowski@cern.ch>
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


#include <trigo.h>
#include <chrono>
#include <bitmap_base.h>
#include <connection_graph.h>
#include <gal/graphics_abstraction_layer.h>
#include <callback_gal.h>
#include <geometry/shape_segment.h>
#include <geometry/shape_rect.h>
#include <geometry/roundrect.h>
#include <geometry/shape_poly_set.h>
#include <geometry/shape_utils.h>
#include <gr_text.h>
#include <font/outline_font.h>
#include <sch_pin.h>
#include <math/util.h>
#include <pin_layout_cache.h>
#include <pgm_base.h>
#include <sch_bitmap.h>
#include <sch_bus_entry.h>
#include <lixteen/pcb/component_dnp_policy.h>
#include <sch_symbol.h>
#include <sch_edit_frame.h>
#include <sch_field.h>
#include <sch_group.h>
#include <sch_junction.h>
#include <sch_line.h>
#include <sch_shape.h>
#include <sch_marker.h>
#include <sch_no_connect.h>
#include <sch_sheet.h>
#include <sch_sheet_pin.h>
#include <lixteen/sch_module_repeat_actions.h>
#include <sch_text.h>
#include <sch_textbox.h>
#include <sch_table.h>
#include <schematic.h>
#include <settings/color_settings.h>
#include <trace_helpers.h>
#include <view/view.h>
#include <kiface_base.h>
#include <default_values.h>
#include <advanced_config.h>
#include <settings/settings_manager.h>
#include <stroke_params.h>
#include <string_utils.h>
#include "sch_painter.h"
#include "common.h"

#include "symb_transforms_utils.h"

namespace KIGFX
{

EESCHEMA_SETTINGS* eeconfig()
{
    return dynamic_cast<EESCHEMA_SETTINGS*>( Kiface().KifaceSettings() );
}


std::vector<KICAD_T> SCH_PAINTER::g_ScaledSelectionTypes = {
    SCH_MARKER_T,
    SCH_JUNCTION_T,
    SCH_NO_CONNECT_T,
    SCH_BUS_WIRE_ENTRY_T,
    SCH_BUS_BUS_ENTRY_T,
    SCH_LINE_T,
    SCH_SHAPE_T,
    SCH_RULE_AREA_T,
    SCH_BITMAP_T,
    SCH_TEXT_T,
    SCH_GLOBAL_LABEL_T,
    SCH_DIRECTIVE_LABEL_T,
    SCH_FIELD_T,
    SCH_HIER_LABEL_T,
    SCH_SHEET_PIN_T,
    LIB_SYMBOL_T, SCH_SYMBOL_T,
    SCH_SHEET_T,
    SCH_PIN_T
};


SCH_PAINTER::SCH_PAINTER( GAL* aGal ) :
        KIGFX::PAINTER( aGal ),
        m_schematic( nullptr )
{ }


bool SCH_PAINTER::Draw( const VIEW_ITEM* aItem, int aLayer )
{
    const EDA_ITEM* item = dynamic_cast<const EDA_ITEM*>( aItem );

    if( !item )
        return false;

    draw( item, aLayer, false );

    return false;
}


void SCH_PAINTER::draw( const EDA_ITEM* aItem, int aLayer, bool aDimmed )
{

#ifdef CONNECTIVITY_DEBUG

    auto sch_item = dynamic_cast<const SCH_ITEM*>( aItem );
    auto conn = sch_item ? sch_item->Connection( *g_CurrentSheet ) : nullptr;

    if( conn )
    {
        auto pos = aItem->GetBoundingBox().Centre();
        auto label = conn->Name( true );

        m_canvas->SetHorizontalJustify( GR_TEXT_H_ALIGN_CENTER );
        m_canvas->SetVerticalJustify( GR_TEXT_V_ALIGN_CENTER );
        m_canvas->SetStrokeColor( COLOR4D( LIGHTRED ) );
        m_canvas->SetLineWidth( Mils2ui( 2 ) );
        m_canvas->SetGlyphSize( VECTOR2D( Mils2ui( 20 ), Mils2ui( 20 ) ) );
        m_canvas->StrokeText( *m_canvas, conn->Name( true ), pos, 0.0, 0 );
    }

#endif

    // Enable draw bounding box on request. Some bboxes are handled locally.
    bool drawBoundingBox = m_schSettings.GetDrawBoundingBoxes();

    switch( aItem->Type() )
    {
    case LIB_SYMBOL_T:
        draw( static_cast<const LIB_SYMBOL*>( aItem ), aLayer );
        break;
    case SCH_PIN_T:
        drawBoundingBox = false;
        draw( static_cast<const SCH_PIN*>( aItem ), aLayer, aDimmed  );
        break;
    case SCH_SYMBOL_T:
        draw( static_cast<const SCH_SYMBOL*>( aItem ), aLayer );
        break;
    case SCH_JUNCTION_T:
        draw( static_cast<const SCH_JUNCTION*>( aItem ), aLayer );
        break;
    case SCH_LINE_T:
        draw( static_cast<const SCH_LINE*>( aItem ), aLayer );
        break;
    case SCH_SHAPE_T:
        draw( static_cast<const SCH_SHAPE*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_RULE_AREA_T:
        draw( static_cast<const SCH_SHAPE*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_TEXT_T:
        draw( static_cast<const SCH_TEXT*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_TEXTBOX_T:
        draw( static_cast<const SCH_TEXTBOX*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_TABLE_T:
        draw( static_cast<const SCH_TABLE*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_LABEL_T:
        draw( static_cast<const SCH_LABEL*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_DIRECTIVE_LABEL_T:
        draw( static_cast<const SCH_DIRECTIVE_LABEL*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_FIELD_T:
        draw( static_cast<const SCH_FIELD*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_HIER_LABEL_T:
        draw( static_cast<const SCH_HIERLABEL*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_GLOBAL_LABEL_T:
        draw( static_cast<const SCH_GLOBALLABEL*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_SHEET_T:
        draw( static_cast<const SCH_SHEET*>( aItem ), aLayer );
        break;
    case SCH_SHEET_PIN_T:
        draw( static_cast<const SCH_HIERLABEL*>( aItem ), aLayer, aDimmed );
        break;
    case SCH_NO_CONNECT_T:
        draw( static_cast<const SCH_NO_CONNECT*>( aItem ), aLayer );
        break;
    case SCH_BUS_WIRE_ENTRY_T:
        draw( static_cast<const SCH_BUS_ENTRY_BASE*>( aItem ), aLayer );
        break;
    case SCH_BUS_BUS_ENTRY_T:
        draw( static_cast<const SCH_BUS_ENTRY_BASE*>( aItem ), aLayer );
        break;
    case SCH_BITMAP_T:
        draw( static_cast<const SCH_BITMAP*>( aItem ), aLayer );
        break;
    case SCH_MARKER_T:
        draw( static_cast<const SCH_MARKER*>( aItem ), aLayer );
        break;
    case SCH_GROUP_T:
        draw( static_cast<const SCH_GROUP*>( aItem ), aLayer );
        break;
    default:
        return;
    }

    if( drawBoundingBox )
        drawItemBoundingBox( aItem );
}


void SCH_PAINTER::drawItemBoundingBox( const EDA_ITEM* aItem )
{
    if( const SCH_ITEM* item = dynamic_cast<const SCH_ITEM*>( aItem ) )
    {
        if( item->IsPrivate() && !m_schSettings.m_IsSymbolEditor )
            return;
    }

    BOX2I box = aItem->GetBoundingBox();

    if( aItem->Type() == SCH_SYMBOL_T )
        box = static_cast<const SCH_SYMBOL*>( aItem )->GetBodyBoundingBox();

    m_gal->SetIsFill( false );
    m_gal->SetIsStroke( true );
    m_gal->SetStrokeColor( aItem->IsSelected() ? COLOR4D( 1.0, 0.2, 0.2, 1 )
                                              : COLOR4D( 0.2, 0.2, 0.2, 1 ) );
    m_gal->SetLineWidth( schIUScale.MilsToIU( 3 ) );
    m_gal->DrawRectangle( box.GetOrigin(), box.GetEnd() );
}


bool SCH_PAINTER::nonCached( const EDA_ITEM* aItem )
{
    // TODO: it would be nice to have a more definitive test for this, but we've currently got
    // no access to the VIEW_GROUP to see if it's cached or not.
    return aItem->IsSelected();
}


bool SCH_PAINTER::isUnitAndConversionShown( const SCH_ITEM* aItem ) const
{
    if( m_schSettings.m_ShowUnit            // showing a specific unit
            && aItem->GetUnit()             // item is unit-specific
            && aItem->GetUnit() != m_schSettings.m_ShowUnit )
    {
        return false;
    }

    if( m_schSettings.m_ShowBodyStyle       // showing a specific body style
            && aItem->GetBodyStyle()        // item is body-style-specific
            && aItem->GetBodyStyle() != m_schSettings.m_ShowBodyStyle )
    {
        return false;
    }

    return true;
}


KIFONT::FONT* SCH_PAINTER::getFont( const EDA_TEXT* aItem ) const
{
    if( KIFONT::FONT* font = aItem->GetDrawFont( &m_schSettings ) )
        return font;

    return KIFONT::FONT::GetFont( m_schSettings.GetDefaultFont(), aItem->IsBold(), aItem->IsItalic() );
}


float SCH_PAINTER::getShadowWidth( bool aForHighlight ) const
{
    const MATRIX3x3D& matrix = m_gal->GetScreenWorldMatrix();

    int milsWidth = aForHighlight ? eeconfig()->m_Selection.highlight_thickness
                                  : eeconfig()->m_Selection.selection_thickness;

    // For best visuals the selection width must be a cross between the zoom level and the
    // default line width.
    return (float) std::fabs( matrix.GetScale().x * milsWidth ) + schIUScale.MilsToIU( milsWidth );
}


COLOR4D SCH_PAINTER::getRenderColor( const SCH_ITEM* aItem, int aLayer, bool aDrawingShadows,
                                     bool aDimmed, bool aIgnoreNets ) const
{
    auto isBackgroundLayer =
            []( int layer )
            {
                return layer == LAYER_DEVICE_BACKGROUND || layer == LAYER_NOTES_BACKGROUND
                    || layer == LAYER_SHAPES_BACKGROUND || layer == LAYER_SHEET_BACKGROUND;
            };

    COLOR4D color = m_schSettings.GetLayerColor( aLayer );

    // Graphic items of a SYMBOL frequently use the LAYER_DEVICE layer color
    // (i.e. when no specific color is set)
    bool isSymbolChild = aItem->GetParentSymbol() != nullptr;

    if( !m_schSettings.m_OverrideItemColors )
    {
        if( aItem->Type() == SCH_LINE_T )
        {
            color = static_cast<const SCH_LINE*>( aItem )->GetLineColor();
        }
        else if( aItem->Type() == SCH_BUS_WIRE_ENTRY_T )
        {
            color = static_cast<const SCH_BUS_WIRE_ENTRY*>( aItem )->GetBusEntryColor();
        }
        else if( aItem->Type() == SCH_JUNCTION_T )
        {
            color = static_cast<const SCH_JUNCTION*>( aItem )->GetJunctionColor();
        }
        else if( aItem->Type() == SCH_SHEET_T )
        {
            const SCH_SHEET* sheet = static_cast<const SCH_SHEET*>( aItem );

            if( isBackgroundLayer( aLayer ) )
                color = sheet->GetBackgroundColor();
            else
                color = sheet->GetBorderColor();
        }
        else if( aItem->Type() == SCH_SHAPE_T || aItem->Type() == SCH_RULE_AREA_T )
        {
            const SCH_SHAPE* shape = static_cast<const SCH_SHAPE*>( aItem );

            if( isBackgroundLayer( aLayer ) )
            {
                switch( shape->GetFillMode() )
                {
                case FILL_T::NO_FILL:
                    break;

                case FILL_T::FILLED_SHAPE:
                    color = shape->GetStroke().GetColor();
                    break;

                case FILL_T::HATCH:
                case FILL_T::REVERSE_HATCH:
                case FILL_T::CROSS_HATCH:
                case FILL_T::FILLED_WITH_COLOR:
                    color = shape->GetFillColor();
                    break;

                case FILL_T::FILLED_WITH_BG_BODYCOLOR:
                    color = m_schSettings.GetLayerColor( LAYER_DEVICE_BACKGROUND );
                    break;

                default:
                    wxFAIL_MSG( wxT( "Unsupported fill type" ) );
                }

                // A filled shape means filled; if they didn't specify a fill colour then use
                // the border colour.
                if( shape->GetFillMode() != FILL_T::NO_FILL && color == COLOR4D::UNSPECIFIED )
                {
                    if( aItem->Type() == SCH_RULE_AREA_T )
                        color = m_schSettings.GetLayerColor( LAYER_RULE_AREAS );
                    else if( isSymbolChild )
                        color = m_schSettings.GetLayerColor( LAYER_DEVICE );
                    else
                        color = m_schSettings.GetLayerColor( LAYER_NOTES );
                }
            }
            else
            {
                color = shape->GetStroke().GetColor();
            }
        }
        else if( aItem->IsType( { SCH_LABEL_LOCATE_ANY_T } ) )
        {
            const SCH_LABEL_BASE* label = static_cast<const SCH_LABEL_BASE*>( aItem );

            if( label->GetTextColor() != COLOR4D::UNSPECIFIED )
                color = label->GetTextColor();                      // override color
            else if( aIgnoreNets )
                color = m_schSettings.GetLayerColor( aLayer );      // layer color
            else
                color = label->GetLabelColor();                     // net/netclass color
        }
        else if( aItem->Type() == SCH_FIELD_T )
        {
            color = static_cast<const SCH_FIELD*>( aItem )->GetFieldColor();
        }
        else if( aItem->Type() == SCH_TEXTBOX_T || aItem->Type() == SCH_TABLECELL_T )
        {
            const SCH_TEXTBOX* textBox = static_cast<const SCH_TEXTBOX*>( aItem );

            if( isBackgroundLayer( aLayer ) )
                color = textBox->GetFillColor();
            else if( !isSymbolChild || textBox->GetTextColor() != COLOR4D::UNSPECIFIED )
                color = textBox->GetTextColor();
        }
        else if( const EDA_TEXT* otherTextItem = dynamic_cast<const EDA_TEXT*>( aItem ) )
        {
            if( !isSymbolChild || otherTextItem->GetTextColor() != COLOR4D::UNSPECIFIED )
                color = otherTextItem->GetTextColor();
        }

        if( color.m_text && m_schematic )
            color = COLOR4D( aItem->ResolveText( *color.m_text, &m_schematic->CurrentSheet() ) );
    }
    else  /* overrideItemColors */
    {
        // If we ARE overriding the item colors, what do we do with non-item-color fills?
        // There are two theories: we should leave them untouched, or we should drop them entirely.
        // We currently implment the first.
        if( isBackgroundLayer( aLayer) )
        {
            if( aItem->Type() == SCH_SHAPE_T || aItem->Type() == SCH_RULE_AREA_T )
            {
                const SCH_SHAPE* shape = static_cast<const SCH_SHAPE*>( aItem );

                if( shape->GetFillMode() == FILL_T::FILLED_WITH_COLOR )
                    color = shape->GetFillColor();
            }
            else if( aItem->Type() == SCH_SHEET_T )
            {
                const SCH_SHEET* sheet = static_cast<const SCH_SHEET*>( aItem );

                color = sheet->GetBackgroundColor();
            }
        }
    }

    if( color == COLOR4D::UNSPECIFIED )
        color = m_schSettings.GetLayerColor( aLayer );

    if( m_isPowerStemShape && aLayer == LAYER_DEVICE )
    {
        color = m_schSettings.GetLayerColor( LAYER_WIRE );
    }
    else if( m_symbolSemanticRole != SEM_DEFAULT
        && ( aLayer == LAYER_DEVICE || aLayer == LAYER_DEVICE_BACKGROUND ) )
    {
        const COLOR4D sheetBg = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
        const bool    isDark  = ( sheetBg.r * 0.299 + sheetBg.g * 0.587 + sheetBg.b * 0.114 ) < 0.35;
        const bool    isEye   = !isDark && ( sheetBg.g > sheetBg.r ) && ( sheetBg.r < 0.96 );

        if( m_symbolSemanticRole == SEM_PASSIVE_BLUE && aLayer == LAYER_DEVICE )
        {
            color = isDark ? COLOR4D( 0.38, 0.65, 0.98, 1.0 )
                           : ( isEye ? COLOR4D( 0.11, 0.26, 0.68, 1.0 )
                                     : COLOR4D( 0.10, 0.25, 0.72, 1.0 ) );
        }
        else if( m_symbolSemanticRole == SEM_CONNECTOR_AMBER )
        {
            if( aLayer == LAYER_DEVICE )
            {
                color = isDark ? COLOR4D( 0.95, 0.62, 0.32, 1.0 )
                               : ( isEye ? COLOR4D( 0.68, 0.34, 0.12, 1.0 )
                                         : COLOR4D( 0.76, 0.34, 0.11, 1.0 ) );
            }
            else if( aLayer == LAYER_DEVICE_BACKGROUND )
            {
                color = isDark ? COLOR4D( 0.145, 0.125, 0.115, 1.0 )
                               : ( isEye ? COLOR4D( 0.95, 0.96, 0.92, 1.0 )
                                         : COLOR4D( 1.0, 0.968, 0.925, 1.0 ) );
            }
        }
    }

    if( aItem->IsBrightened() ) // Selection disambiguation, net highlighting, etc.
    {
        color = m_schSettings.GetLayerColor( LAYER_BRIGHTENED );

        if( aDrawingShadows )
        {
            if( aItem->IsSelected() )
                color = m_schSettings.GetLayerColor( LAYER_SELECTION_SHADOWS );
            else
                color = color.WithAlpha( 0.38 );
        }
        else if( isBackgroundLayer( aLayer ) )
        {
            color = color.WithAlpha( 0.2 );
        }
    }
    else if( aItem->IsSelected() && aDrawingShadows )
    {
        const COLOR4D sheetBg = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
        const bool    isDark  = ( sheetBg.r * 0.299 + sheetBg.g * 0.587 + sheetBg.b * 0.114 ) < 0.35;
        // Soft sky-blue outer halo for selected symbol outlines, pins, and wires
        color = isDark ? COLOR4D( 0.22, 0.74, 0.97, 0.54 )
                       : COLOR4D( 0.35, 0.67, 0.96, 0.54 );
    }
    else if( aItem->IsSelected() && isBackgroundLayer( aLayer ) )
    {
        // Keep selected symbol interior fill crisp and readable (avoid murky wash)
        color = color.WithAlpha( 0.88 );
    }

    if( m_schSettings.m_ShowDisabled
            || ( m_schSettings.m_ShowGraphicsDisabled && aItem->Type() != SCH_FIELD_T ) )
    {
        color = color.Darken( 0.5f );
    }

    const bool netSpotlightActive = m_schSettings.IsHighlightEnabled() && !m_schSettings.IsPrinting()
                                    && !m_schSettings.m_IsSymbolEditor
                                    && !isBackgroundLayer( aLayer )
                                    && aLayer != LAYER_DRAWINGSHEET && aLayer != LAYER_PAGE_LIMITS;
    const bool spotlightDimItem = netSpotlightActive && !aDrawingShadows && !aItem->IsBrightened()
                                  && !aItem->IsSelected();

    if( ( aDimmed || spotlightDimItem ) && !( aItem->IsSelected() && aDrawingShadows ) )
    {
        COLOR4D sheetColour = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );

        if( aDimmed )
            color.Desaturate();

        color = color.Mix( sheetColour, aDimmed ? 0.5f : 0.45f );
    }

    if( aItem->GetForcedTransparency() > 0.0 )
        color = color.WithAlpha( color.a * ( 1.0 - aItem->GetForcedTransparency() ) );

    return color;
}


float SCH_PAINTER::getLineWidth( const SCH_ITEM* aItem, bool aDrawingShadows,
                                 bool aDrawingWireColorHighlights ) const
{
    wxCHECK( aItem, static_cast<float>( schIUScale.MilsToIU( DEFAULT_LINE_WIDTH_MILS ) ) );

    int   pen = aItem->GetEffectivePenWidth( &m_schSettings );
    float width = pen;

    if( aItem->Type() == SCH_LINE_T && static_cast<const SCH_LINE*>( aItem )->IsWire() )
        width = std::max( width, static_cast<float>( schIUScale.mmToIU( 0.20 ) ) );
    else if( aItem->Type() == SCH_PIN_T )
        width = static_cast<float>( schIUScale.mmToIU( 0.20 ) );
    else if( aItem->Type() == SCH_NO_CONNECT_T )
        width = static_cast<float>( schIUScale.mmToIU( 0.17 ) );
    else if( aItem->Type() == SCH_SHAPE_T && aItem->GetParentSymbol() != nullptr && width > 0.0f )
    {
        const double targetMm = ( aItem->GetParentSymbol()->IsPower()
                                  || m_symbolSemanticRole == SEM_PASSIVE_BLUE )
                                        ? 0.20
                                        : 0.22;
        width = static_cast<float>( schIUScale.mmToIU( targetMm ) );
    }

    if( aItem->IsBrightened() || aItem->IsSelected() )
    {
        if( aDrawingShadows && aItem->IsType( g_ScaledSelectionTypes ) )
        {
            width += getShadowWidth( aItem->IsBrightened() );

            if( aItem->IsBrightened() )
                width += 0.45f * getShadowWidth( true );
        }
        else if( aItem->IsBrightened() && !aDrawingShadows && !m_schSettings.IsPrinting() )
        {
            switch( aItem->Type() )
            {
            case SCH_LINE_T:
            case SCH_PIN_T:
            case SCH_BUS_WIRE_ENTRY_T:
            case SCH_BUS_BUS_ENTRY_T:
            case SCH_GLOBAL_LABEL_T:
            case SCH_HIER_LABEL_T:
            case SCH_SHEET_PIN_T:
            case SCH_LABEL_T:
                width = std::max( width * 1.65f, static_cast<float>( schIUScale.MilsToIU( 14.0 ) ) );
                break;

            default:
                break;
            }
        }
    }

    if( aDrawingWireColorHighlights )
    {
        float              colorHighlightWidth = schIUScale.MilsToIU( 15.0 );
        EESCHEMA_SETTINGS* eeschemaCfg = eeconfig();

        if( eeschemaCfg )
            colorHighlightWidth = schIUScale.MilsToIU( eeschemaCfg->m_Selection.highlight_netclass_colors_thickness );

        width += colorHighlightWidth;
    }

    return width;
}


float SCH_PAINTER::getTextThickness( const SCH_ITEM* aItem ) const
{
    int pen = m_schSettings.GetDefaultPenWidth();

    switch( aItem->Type() )
    {
    case SCH_FIELD_T:
        pen = static_cast<const SCH_FIELD*>( aItem )->GetEffectiveTextPenWidth( pen );
        break;

    case SCH_TEXT_T:
        pen = static_cast<const SCH_TEXT*>( aItem )->GetEffectiveTextPenWidth( pen );
        break;

    case SCH_LABEL_T:
    case SCH_DIRECTIVE_LABEL_T:
    case SCH_GLOBAL_LABEL_T:
    case SCH_HIER_LABEL_T:
    case SCH_SHEET_PIN_T:
        pen = static_cast<const SCH_LABEL_BASE*>( aItem )->GetEffectiveTextPenWidth( pen );
        break;

    case SCH_TEXTBOX_T:
    case SCH_TABLECELL_T:
        pen = static_cast<const SCH_TEXTBOX*>( aItem )->GetEffectiveTextPenWidth( pen );
        break;

    default:
        UNIMPLEMENTED_FOR( aItem->GetClass() );
    }

    return (float) pen;
}


int SCH_PAINTER::getOperatingPointTextSize() const
{
    int docTextSize = schIUScale.MilsToIU( 50 );
    int screenTextSize = std::abs( (int) m_gal->GetScreenWorldMatrix().GetScale().y * 7 );

    // 66% zoom-relative
    return KiROUND( ( docTextSize + screenTextSize * 2 ) / 3.0 );
}


static bool isFieldsLayer( int aLayer )
{
    return aLayer == LAYER_REFERENCEPART
        || aLayer == LAYER_VALUEPART
        || aLayer == LAYER_INTERSHEET_REFS
        || aLayer == LAYER_NETCLASS_REFS
        || aLayer == LAYER_FIELDS
        || aLayer == LAYER_SHEETNAME
        || aLayer == LAYER_SHEETFILENAME
        || aLayer == LAYER_SHEETFIELDS;
}


static BOX2I GetTextExtents( const wxString& aText, const VECTOR2D& aPosition, KIFONT::FONT& aFont,
                             const TEXT_ATTRIBUTES& aAttrs, const KIFONT::METRICS& aFontMetrics )
{
    const VECTOR2I extents = aFont.StringBoundaryLimits( aText, aAttrs.m_Size, aAttrs.m_StrokeWidth,
                                                         aAttrs.m_Bold, aAttrs.m_Italic, aFontMetrics );
    BOX2I box( aPosition, VECTOR2I( extents.x, aAttrs.m_Size.y ) );

    switch( aAttrs.m_Halign )
    {
    case GR_TEXT_H_ALIGN_LEFT:                                                        break;
    case GR_TEXT_H_ALIGN_CENTER:        box.SetX( box.GetX() - box.GetWidth() / 2 );  break;
    case GR_TEXT_H_ALIGN_RIGHT:         box.SetX( box.GetX() - box.GetWidth() );      break;
    case GR_TEXT_H_ALIGN_INDETERMINATE: wxFAIL_MSG( wxT( "Legal only in dialogs" ) ); break;
    }

    switch( aAttrs.m_Valign )
    {
    case GR_TEXT_V_ALIGN_TOP:                                                         break;
    case GR_TEXT_V_ALIGN_CENTER:        box.SetY( box.GetY() - box.GetHeight() / 2 ); break;
    case GR_TEXT_V_ALIGN_BOTTOM:        box.SetY( box.GetY() - box.GetHeight() );     break;
    case GR_TEXT_V_ALIGN_INDETERMINATE: wxFAIL_MSG( wxT( "Legal only in dialogs" ) ); break;
    }

    box.Normalize(); // Make h and v sizes always >= 0
    box = box.GetBoundingBoxRotated( aPosition, aAttrs.m_Angle );

    return box;
}


static void strokeText( KIGFX::GAL& aGal, const wxString& aText, const VECTOR2D& aPosition,
                        const TEXT_ATTRIBUTES& aAttrs, const KIFONT::METRICS& aFontMetrics,
                        std::optional<VECTOR2I> aMousePos = std::nullopt, wxString* aActiveUrl = nullptr )
{
    KIFONT::FONT* font = aAttrs.m_Font;

    if( !font )
    {
        const wxString defName = ( eeconfig() && !eeconfig()->m_Appearance.default_font.IsEmpty() )
                                     ? eeconfig()->m_Appearance.default_font
                                     : KIFONT::FONT::GetPreferredDefaultFontName();
        font = KIFONT::FONT::GetFont( defName, aAttrs.m_Bold, aAttrs.m_Italic );
    }

    aGal.SetIsFill( font->IsOutline() );
    aGal.SetIsStroke( font->IsStroke() );

    font->Draw( &aGal, aText, aPosition, aAttrs, aFontMetrics, aMousePos, aActiveUrl );
}


static void bitmapText( KIGFX::GAL& aGal, const wxString& aText, const VECTOR2D& aPosition,
                        const TEXT_ATTRIBUTES& aAttrs )
{
    // Bitmap font has different metrics from the stroke font so we compensate a bit before
    // stroking
    aGal.SetGlyphSize( VECTOR2I( aAttrs.m_Size.x, KiROUND( aAttrs.m_Size.y * 1.05 ) ) );
    aGal.SetLineWidth( (float) aAttrs.m_StrokeWidth * 1.35f );

    aGal.SetHorizontalJustify( aAttrs.m_Halign );
    aGal.SetVerticalJustify( aAttrs.m_Valign );

    aGal.BitmapText( aText, aPosition, aAttrs.m_Angle );
}


static void knockoutText( KIGFX::GAL& aGal, const wxString& aText, const VECTOR2D& aPosition,
                          const TEXT_ATTRIBUTES& aAttrs, const KIFONT::METRICS& aFontMetrics )
{
    TEXT_ATTRIBUTES attrs( aAttrs );
    KIFONT::FONT*   font = aAttrs.m_Font;

    if( !font )
    {
        const wxString defName = ( eeconfig() && !eeconfig()->m_Appearance.default_font.IsEmpty() )
                                     ? eeconfig()->m_Appearance.default_font
                                     : KIFONT::FONT::GetPreferredDefaultFontName();
        font = KIFONT::FONT::GetFont( defName, attrs.m_Bold, attrs.m_Italic );
    }

    KIGFX::GAL_DISPLAY_OPTIONS empty_opts;
    SHAPE_POLY_SET             knockouts;

    CALLBACK_GAL callback_gal( empty_opts,
            // Polygon callback
            [&]( const SHAPE_LINE_CHAIN& aPoly )
            {
                knockouts.AddOutline( aPoly );
            } );

    callback_gal.SetIsFill( false );
    callback_gal.SetIsStroke( true );
    callback_gal.SetLineWidth( (float) attrs.m_StrokeWidth );
    font->Draw( &callback_gal, aText, aPosition, attrs, aFontMetrics );

    BOX2I          bbox = knockouts.BBox( attrs.m_StrokeWidth * 2 );
    SHAPE_POLY_SET finalPoly;

    finalPoly.NewOutline();
    finalPoly.Append( bbox.GetLeft(),  bbox.GetTop() );
    finalPoly.Append( bbox.GetRight(), bbox.GetTop() );
    finalPoly.Append( bbox.GetRight(), bbox.GetBottom() );
    finalPoly.Append( bbox.GetLeft(),  bbox.GetBottom() );

    finalPoly.BooleanSubtract( knockouts );
    finalPoly.Fracture();

    aGal.SetIsStroke( false );
    aGal.SetIsFill( true );
    aGal.SetFillColor( attrs.m_Color );
    aGal.DrawPolygon( finalPoly );
}


static void boxText( KIGFX::GAL& aGal, const wxString& aText, const VECTOR2D& aPosition,
                     const TEXT_ATTRIBUTES& aAttrs, const KIFONT::METRICS& aFontMetrics )
{
    KIFONT::FONT* font = aAttrs.m_Font;

    if( !font )
    {
        const wxString defName = ( eeconfig() && !eeconfig()->m_Appearance.default_font.IsEmpty() )
                                     ? eeconfig()->m_Appearance.default_font
                                     : KIFONT::FONT::GetPreferredDefaultFontName();
        font = KIFONT::FONT::GetFont( defName, aAttrs.m_Bold, aAttrs.m_Italic );
    }

    BOX2I box;
    bool  hasGlyphBox = false;
    if( font && font->IsOutline() && !aText.IsEmpty() )
    {
        std::vector<std::unique_ptr<KIFONT::GLYPH>> glyphs;
        static_cast<const KIFONT::OUTLINE_FONT*>( font )->GetLinesAsGlyphs(
                &glyphs, aText, VECTOR2I( KiROUND( aPosition.x ), KiROUND( aPosition.y ) ),
                aAttrs, aFontMetrics );
        for( const auto& g : glyphs )
        {
            if( !g )
                continue;
            const BOX2D gb = g->BoundingBox();
            if( gb.GetWidth() <= 0.0 && gb.GetHeight() <= 0.0 )
                continue;
            const BOX2I gbi( VECTOR2I( KiROUND( gb.GetX() ), KiROUND( gb.GetY() ) ),
                             VECTOR2I( KiROUND( gb.GetWidth() ), KiROUND( gb.GetHeight() ) ) );
            if( !hasGlyphBox )
            {
                box         = gbi;
                hasGlyphBox = true;
            }
            else
            {
                box.Merge( gbi );
            }
        }
    }

    if( !hasGlyphBox )
        box = GetTextExtents( aText, aPosition, *font, aAttrs, aFontMetrics );

    // Tight, exact glyph-aligned selection box matching unified schematic highlight language
    box.Inflate( schIUScale.mmToIU( 0.22 ), schIUScale.mmToIU( 0.18 ) );

    const VECTOR2I tl = box.GetOrigin();
    const VECTOR2I br = box.GetEnd();
    const VECTOR2I tr( br.x, tl.y );
    const VECTOR2I bl( tl.x, br.y );
    const COLOR4D  orangeCol( 0.95, 0.58, 0.08, 0.96 );

    {
        GAL_SCOPED_ATTRS scoped( aGal, GAL_SCOPED_ATTRS::ALL_ATTRS );
        aGal.SetIsFill( true );
        aGal.SetIsStroke( false );
        aGal.SetFillColor( COLOR4D( 0.35, 0.67, 0.96, 0.15 ) );
        aGal.DrawRectangle( tl, br );
        aGal.AdvanceDepth();
        aGal.SetIsFill( false );
        aGal.SetIsStroke( true );
        aGal.SetStrokeColor( orangeCol );
        aGal.SetLineWidth( static_cast<float>( schIUScale.MilsToIU( 6.0 ) ) );
        aGal.DrawRectangle( tl, br );
        aGal.AdvanceDepth();
        aGal.SetIsFill( true );
        aGal.SetIsStroke( false );
        aGal.SetFillColor( orangeCol );
        const int h = schIUScale.MilsToIU( 6 );
        for( const VECTOR2I& c : { tl, tr, br, bl } )
        {
            aGal.DrawRectangle( VECTOR2I( c.x - h, c.y - h ), VECTOR2I( c.x + h, c.y + h ) );
        }
    }
}


void SCH_PAINTER::triLine( const VECTOR2D& a, const VECTOR2D& b, const VECTOR2D& c )
{
    m_gal->DrawLine( a, b );
    m_gal->DrawLine( b, c );
}


void SCH_PAINTER::draw( const LIB_SYMBOL* aSymbol, int aLayer, bool aDrawFields, int aUnit,
                        int aBodyStyle, bool aDimmed )
{
    if( !aUnit )
        aUnit = m_schSettings.m_ShowUnit;

    if( !aBodyStyle )
        aBodyStyle = m_schSettings.m_ShowBodyStyle;

    std::unique_ptr< LIB_SYMBOL > tmpSymbol;
    const LIB_SYMBOL* drawnSymbol = aSymbol;

    if( aSymbol->IsDerived() )
    {
        tmpSymbol = aSymbol->Flatten();
        drawnSymbol = tmpSymbol.get();
    }

    // The parent must exist on the union of all its children's draw layers.  But that doesn't
    // mean we want to draw each child on the union.
    auto childOnLayer =
            []( const SCH_ITEM& item, int layer )
            {
                return alg::contains( item.ViewGetLayers(), layer );
            };

    std::optional<VECTOR2I> pwrPinPos;
    if( drawnSymbol->IsPower() )
    {
        for( const SCH_ITEM& it : drawnSymbol->GetDrawItems() )
        {
            if( it.Type() == SCH_PIN_T )
            {
                pwrPinPos = static_cast<const SCH_PIN*>( &it )->GetPosition();
                break;
            }
        }
    }

    auto isPowerStem = [&]( const SCH_ITEM& it ) -> bool
    {
        if( !pwrPinPos.has_value() || it.Type() != SCH_SHAPE_T )
            return false;
        const SCH_SHAPE* sh = static_cast<const SCH_SHAPE*>( &it );
        const int        tol = schIUScale.mmToIU( 0.08 );
        auto             nearPin = [&]( const VECTOR2I& p ) -> bool
        {
            return std::abs( p.x - pwrPinPos->x ) <= tol && std::abs( p.y - pwrPinPos->y ) <= tol;
        };
        if( sh->GetShape() == SHAPE_T::SEGMENT )
            return nearPin( sh->GetStart() ) || nearPin( sh->GetEnd() );
        if( sh->GetShape() == SHAPE_T::POLY )
        {
            const SHAPE_POLY_SET& poly = sh->GetPolyShape();
            if( poly.OutlineCount() == 1 && poly.COutline( 0 ).PointCount() == 2 )
            {
                const SHAPE_LINE_CHAIN& ch = poly.COutline( 0 );
                return nearPin( ch.CPoint( 0 ) ) || nearPin( ch.CPoint( 1 ) );
            }
        }
        return false;
    };

    for( const SCH_ITEM& item : drawnSymbol->GetDrawItems() )
    {
        if( !aDrawFields && item.Type() == SCH_FIELD_T )
            continue;

        if( !childOnLayer( item, aLayer ) )
            continue;

        if( aUnit && item.GetUnit() && aUnit != item.GetUnit() )
            continue;

        if( aBodyStyle && item.GetBodyStyle() && aBodyStyle != item.GetBodyStyle() )
            continue;

        const bool prevStem = m_isPowerStemShape;
        m_isPowerStemShape  = isPowerStem( item );
        draw( &item, aLayer, aDimmed );
        m_isPowerStemShape  = prevStem;
    }
}


int SCH_PAINTER::internalPinDecoSize( const SCH_PIN &aPin )
{
    if( m_schSettings.m_PinSymbolSize > 0 )
        return m_schSettings.m_PinSymbolSize;

    return aPin.GetNameTextSize() != 0 ? aPin.GetNameTextSize() / 2 : aPin.GetNumberTextSize() / 2;
}


// Utility for getting the size of the 'external' pin decorators (as a radius)
// i.e. the negation circle, the polarity 'slopes' and the nonlogic marker
int SCH_PAINTER::externalPinDecoSize( const SCH_PIN &aPin )
{
    if( m_schSettings.m_PinSymbolSize > 0 )
        return m_schSettings.m_PinSymbolSize;

    return aPin.GetNumberTextSize() / 2;
}


// Draw the target (an open circle) for a pin which has no connection or is being moved.
void SCH_PAINTER::drawPinDanglingIndicator( const SCH_PIN& aPin, const COLOR4D& aColor,
                                            bool aDrawingShadows, bool aBrightened )
{
    // AD+ aesthetic: keep schematic pin endpoints clean without open circle clutter
    // (preserve dangling targets inside Symbol Editor and during active highlights).
    if( !m_schSettings.m_IsSymbolEditor && !aDrawingShadows && !aBrightened )
        return;

    const PIN_LAYOUT_CACHE& plc = aPin.GetLayoutCache();
    const CIRCLE            c = plc.GetDanglingIndicator();

    float lineWidth = aDrawingShadows ? getShadowWidth( aBrightened )
                                      : m_schSettings.GetDanglingIndicatorThickness();

    // Dangling symbols must be drawn in a slightly different colour so they can be seen when
    // they overlap with a junction dot.
    m_gal->SetStrokeColor( aColor.Brightened( 0.3 ) );

    m_gal->SetIsFill( false );
    m_gal->SetIsStroke( true );
    m_gal->SetLineWidth( lineWidth );
    m_gal->DrawCircle( c.Center, c.Radius );
}


/**
 * Draw an local power pin indicator icon.
 */
void SCH_PAINTER::drawLocalPowerIcon( const VECTOR2D& aPos, double aSize, bool aRotate,
                                      const COLOR4D& aColor, bool aDrawingShadows,
                                      bool aBrightened )
{
    double lineWidth = aSize / 10.0;

    if( aDrawingShadows )
        lineWidth += getShadowWidth( aBrightened );

    std::vector<SCH_SHAPE> shapeList;
    SCH_SYMBOL::BuildLocalPowerIconShape( shapeList, aPos, aSize, lineWidth, aRotate );

    m_gal->SetLineWidth( lineWidth );
    m_gal->SetIsStroke( true );
    m_gal->SetStrokeColor( aColor );
    m_gal->SetFillColor( aColor );

    for( const SCH_SHAPE& shape : shapeList )
    {
        // Currently there are only 2 shapes: BEZIER and CIRCLE
        m_gal->SetIsFill( shape.GetFillMode() != FILL_T::NO_FILL );

        if( shape.GetShape() == SHAPE_T::BEZIER )
            m_gal->DrawCurve( shape.GetStart(), shape.GetBezierC1(), shape.GetBezierC2(), shape.GetEnd() );
        else if( shape.GetShape() == SHAPE_T::CIRCLE )
            m_gal->DrawCircle( shape.getCenter(), shape.GetRadius() );
    }
}


/**
 * Draw an alternate pin mode indicator icon.
 */
static void drawAltPinModesIcon( GAL& aGal, const VECTOR2D& aPos, double aSize, bool aBaseSelected,
                                 bool aRotate, int aExtraLineWidth, const COLOR4D& aColor )
{
    aGal.Save();

    aGal.Translate( aPos );

    if( aRotate )
    {
        aGal.Rotate( ANGLE_270.AsRadians() );
    }

    aGal.SetIsFill( false );
    aGal.SetIsStroke( true );
    aGal.SetLineWidth( aSize / 10.0 + aExtraLineWidth );
    aGal.SetStrokeColor( aColor );

    /*
     *  ----------->
     *      + <--center
     *     \------->
     *
     * or
     *
     *  -----  ---->
     *     \
     *      \------>
     */

    const double lineYOffset = aSize / 4;
    const double arrowHead = aSize / 8;

    const VECTOR2D topLineREnd = VECTOR2D{ aSize / 2, -lineYOffset };
    const VECTOR2D btmLineREnd = VECTOR2D{ aSize / 2, lineYOffset };

    // Top line and arrowhead
    if( aBaseSelected )
    {
        // Full top line
        aGal.DrawLine( topLineREnd, topLineREnd - VECTOR2D{ aSize, 0 } );
    }
    else
    {
        // Line with a gap
        aGal.DrawLine( topLineREnd, topLineREnd - VECTOR2D{ aSize / 2, 0 } );
        aGal.DrawLine( topLineREnd - VECTOR2D{ aSize, 0 },
                       topLineREnd - VECTOR2D{ aSize * 0.7, 0 } );
    }

    aGal.DrawLine( topLineREnd, topLineREnd - VECTOR2D{ arrowHead * 1.2, arrowHead } );
    aGal.DrawLine( topLineREnd, topLineREnd - VECTOR2D{ arrowHead * 1.2, -arrowHead } );

    // Bottom line and arrowhead
    aGal.DrawLine( btmLineREnd, btmLineREnd - VECTOR2D{ aSize / 2, 0 } );
    aGal.DrawLine( btmLineREnd, btmLineREnd - VECTOR2D{ arrowHead * 1.2, arrowHead } );
    aGal.DrawLine( btmLineREnd, btmLineREnd - VECTOR2D{ arrowHead * 1.2, -arrowHead } );

    // Top and bottom 'S' arcs
    if( !aBaseSelected )
    {
        aGal.DrawArc( topLineREnd - VECTOR2D{ aSize, -lineYOffset },
                      lineYOffset, ANGLE_0, -ANGLE_90 );
    }

    aGal.DrawArc( topLineREnd - VECTOR2D{ aSize - lineYOffset * 2, -lineYOffset },
                  lineYOffset, ANGLE_180, -ANGLE_90 );

    aGal.Restore();
};


void SCH_PAINTER::draw( const SCH_PIN* aPin, int aLayer, bool aDimmed )
{
    // Don't draw pins from a selection view-group.  Pins in a schematic must always be drawn
    // from their parent symbol's m_part.
    if( dynamic_cast<const SCH_SYMBOL*>( aPin->GetParentSymbol() ) )
        return;

    if( !isUnitAndConversionShown( aPin ) )
        return;

    const bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;
    const bool drawingDangling = aLayer == LAYER_DANGLING;
    const bool drawingOP = aLayer == LAYER_OP_CURRENTS;

    if( m_schSettings.IsPrinting() && ( drawingShadows || drawingDangling ) )
        return;

    const bool isDangling = m_schSettings.m_IsSymbolEditor || aPin->HasFlag( IS_DANGLING );

    if( drawingShadows && !( aPin->IsBrightened() || aPin->IsSelected() ) )
        return;

    const VECTOR2I pos = aPin->GetPosition();
    COLOR4D  color = getRenderColor( aPin, LAYER_PIN, drawingShadows, aDimmed );

    if( !aPin->IsVisible() )
    {
        if( m_schSettings.IsPrinting() )
            return;

        bool force_show = m_schematic ? eeconfig()->m_Appearance.show_hidden_pins
                                      : m_schSettings.m_ShowHiddenPins;

        if( force_show )
        {
            color = getRenderColor( aPin, LAYER_HIDDEN, drawingShadows, aDimmed );
        }
        else
        {
            if( drawingDangling && isDangling && aPin->IsGlobalPower() )
                drawPinDanglingIndicator( *aPin, color, drawingShadows, aPin->IsBrightened() );

            return;
        }
    }

    if( drawingDangling )
    {
        if( isDangling )
            drawPinDanglingIndicator( *aPin, color, drawingShadows, aPin->IsBrightened() );

        return;
    }

    if( m_schSettings.GetDrawBoundingBoxes() )
        drawItemBoundingBox( aPin );

    const VECTOR2I p0 = aPin->GetPinRoot();
    const VECTOR2I dir( sign( pos.x - p0.x ), sign( pos.y - p0.y ) );
    const int      len = aPin->GetLength();

    if( drawingOP && !aPin->GetOperatingPoint().IsEmpty() )
    {
        int             textSize = getOperatingPointTextSize();
        VECTOR2I        mid = ( p0 + pos ) / 2;
        int             textOffset = KiROUND( textSize * 0.22 );
        TEXT_ATTRIBUTES attrs;

        if( len > textSize )
        {
            if( dir.x == 0 )
            {
                mid.x += KiROUND( textOffset * 1.2 );
                attrs.m_Angle = ANGLE_HORIZONTAL;
            }
            else
            {
                mid.y -= KiROUND( textOffset * 1.2 );
                attrs.m_Angle = ANGLE_VERTICAL;
            }

            attrs.m_Halign = GR_TEXT_H_ALIGN_LEFT;
            attrs.m_Valign = GR_TEXT_V_ALIGN_CENTER;

            attrs.m_Font = KIFONT::FONT::GetFont();  // always use stroke font for performance
            attrs.m_Size = VECTOR2I( textSize, textSize );
            attrs.m_StrokeWidth = GetPenSizeForDemiBold( textSize );
            attrs.m_Color = m_schSettings.GetLayerColor( LAYER_OP_CURRENTS );

            knockoutText( *m_gal, aPin->GetOperatingPoint(), mid, attrs, aPin->GetFontMetrics() );
        }
    }

    if( drawingOP )
        return;

    VECTOR2D pc;

    m_gal->SetIsStroke( true );
    m_gal->SetIsFill( false );
    m_gal->SetLineWidth( getLineWidth( aPin, drawingShadows ) );
    m_gal->SetStrokeColor( color );
    m_gal->SetFontBold( false );
    m_gal->SetFontUnderlined( false );
    m_gal->SetFontItalic( false );

    const int radius = externalPinDecoSize( *aPin );
    const int diam = radius*2;
    const int clock_size = internalPinDecoSize( *aPin );

    if( aPin->GetType() == ELECTRICAL_PINTYPE::PT_NC ) // Draw a N.C. symbol
    {
        m_gal->DrawLine( p0, pos );

        const double ncDelta = schIUScale.mmToIU( 0.42 );
        m_gal->SetLineWidth( static_cast<float>( schIUScale.mmToIU( 0.17 ) ) );
        m_gal->SetStrokeColor( getRenderColor( aPin, LAYER_NOCONNECT, drawingShadows, aDimmed ) );
        m_gal->DrawLine( pos + VECTOR2D( -ncDelta, -ncDelta ),
                         pos + VECTOR2D(  ncDelta,  ncDelta ) );
        m_gal->DrawLine( pos + VECTOR2D(  ncDelta, -ncDelta ),
                         pos + VECTOR2D( -ncDelta,  ncDelta ) );
    }
    else
    {
        switch( aPin->GetShape() )
        {
        default:
        case GRAPHIC_PINSHAPE::LINE:
            m_gal->DrawLine( p0, pos );
            break;

        case GRAPHIC_PINSHAPE::INVERTED:
            m_gal->DrawCircle( p0 + dir * radius, radius );
            m_gal->DrawLine( p0 + dir * ( diam ), pos );
            break;

        case GRAPHIC_PINSHAPE::INVERTED_CLOCK:
            pc = p0 - dir * clock_size ;

            triLine( p0 + VECTOR2D( dir.y, -dir.x) * clock_size,
                     pc,
                     p0 + VECTOR2D( -dir.y, dir.x) * clock_size );

            m_gal->DrawCircle( p0 + dir * radius, radius );
            m_gal->DrawLine( p0 + dir * ( diam ), pos );
            break;

        case GRAPHIC_PINSHAPE::CLOCK_LOW:
        case GRAPHIC_PINSHAPE::FALLING_EDGE_CLOCK:
            pc = p0 - dir * clock_size ;

            triLine( p0 + VECTOR2D( dir.y, -dir.x) * clock_size,
                     pc,
                     p0 + VECTOR2D( -dir.y, dir.x) * clock_size );

            if( !dir.y )
            {
                triLine( p0 + VECTOR2D(dir.x, 0) * diam,
                         p0 + VECTOR2D(dir.x, -1) * diam,
                         p0 );
            }
            else    /* MapX1 = 0 */
            {
                triLine( p0 + VECTOR2D( 0, dir.y) * diam,
                         p0 + VECTOR2D(-1, dir.y) * diam,
                         p0 );
            }

            m_gal->DrawLine( p0, pos );
            break;

        case GRAPHIC_PINSHAPE::CLOCK:
            m_gal->DrawLine( p0, pos );

            if( !dir.y )
            {
                triLine( p0 + VECTOR2D( 0, clock_size ),
                         p0 + VECTOR2D( -dir.x * clock_size, 0 ),
                         p0 + VECTOR2D( 0, -clock_size ) );
            }
            else
            {
                triLine( p0 + VECTOR2D( clock_size, 0 ),
                         p0 + VECTOR2D( 0, -dir.y * clock_size ),
                         p0 + VECTOR2D( -clock_size, 0 ) );
            }
            break;

        case GRAPHIC_PINSHAPE::INPUT_LOW:
            m_gal->DrawLine( p0, pos );

            if( !dir.y )
            {
                triLine( p0 + VECTOR2D(dir.x, 0) * diam,
                         p0 + VECTOR2D(dir.x, -1) * diam,
                         p0 );
            }
            else    /* MapX1 = 0 */
            {
                triLine( p0 + VECTOR2D( 0, dir.y) * diam,
                         p0 + VECTOR2D(-1, dir.y) * diam,
                         p0 );
            }
            break;

        case GRAPHIC_PINSHAPE::OUTPUT_LOW: // IEEE symbol "Active Low Output"
            m_gal->DrawLine( p0, pos );

            if( !dir.y )    // Horizontal pin
                m_gal->DrawLine( p0 - VECTOR2D( 0, diam ), p0 + VECTOR2D( dir.x, 0 ) * diam );
            else            // Vertical pin
                m_gal->DrawLine( p0 - VECTOR2D( diam, 0 ), p0 + VECTOR2D( 0, dir.y ) * diam );
            break;

        case GRAPHIC_PINSHAPE::NONLOGIC: // NonLogic pin symbol
            m_gal->DrawLine( p0, pos );

            m_gal->DrawLine( p0 - VECTOR2D( dir.x + dir.y, dir.y - dir.x ) * radius,
                             p0 + VECTOR2D( dir.x + dir.y, dir.y - dir.x ) * radius );
            m_gal->DrawLine( p0 - VECTOR2D( dir.x - dir.y, dir.x + dir.y ) * radius,
                             p0 + VECTOR2D( dir.x - dir.y, dir.x + dir.y ) * radius );
            break;
        }
    }

    if( drawingShadows && !eeconfig()->m_Selection.draw_selected_children )
        return;

    // Draw the labels
    float         nameStrokeWidth = getLineWidth( aPin, false );
    float         numStrokeWidth = getLineWidth( aPin, false );

    nameStrokeWidth = ClampTextPenSize( nameStrokeWidth, aPin->GetNameTextSize(), true );
    numStrokeWidth = ClampTextPenSize( numStrokeWidth, aPin->GetNumberTextSize(), true );

    float shadowWidth = 0.0f;

    if( drawingShadows )
    {
        shadowWidth = getShadowWidth( aPin->IsBrightened() );
    }

    PIN_LAYOUT_CACHE& cache = aPin->GetLayoutCache();
    cache.SetRenderParameters( nameStrokeWidth, numStrokeWidth, m_schSettings.m_ShowPinsElectricalType,
                               m_schSettings.m_ShowPinAltIcons );

    const auto textRendersAsBitmap =
            [&]( KIGFX::GAL& aGal, int aTextSize )
            {
                // Rendering text is expensive (particularly when using outline fonts).  At small effective
                // sizes (ie: zoomed out) the visual differences between outline and/or stroke fonts and the
                // bitmap font becomes immaterial, and there's often more to draw when zoomed out so the
                // performance gain becomes more significant.
                static const float BITMAP_FONT_SIZE_THRESHOLD = 3.5;

                // Any text non bitmappable?
                return aTextSize * aGal.GetWorldScale() < BITMAP_FONT_SIZE_THRESHOLD;
            };

    // Helper function for drawing braces around multi-line text
    const auto drawBrace =
            [&]( KIGFX::GAL& aGal, const VECTOR2D& aTop, const VECTOR2D& aBottom,
                 int aBraceWidth, bool aLeftBrace, const TEXT_ATTRIBUTES& aAttrs )
            {
                // Draw a simple brace using line segments, accounting for text rotation
                VECTOR2D mid = ( aTop + aBottom ) / 2.0;

                aGal.SetLineWidth( aAttrs.m_StrokeWidth );
                aGal.SetIsFill( false );
                aGal.SetIsStroke( true );

                // Calculate brace points in text coordinate system
                VECTOR2D p1 = aTop;
                VECTOR2D p2 = aTop;
                VECTOR2D p3 = mid;
                VECTOR2D p4 = aBottom;
                VECTOR2D p5 = aBottom;

                // Apply brace offset based on text orientation
                if( aAttrs.m_Angle == ANGLE_VERTICAL )
                {
                    // For vertical text, braces extend in the Y direction
                    // "Left" brace is actually towards negative Y, "right" towards positive Y
                    double braceOffset = aLeftBrace ? -aBraceWidth : aBraceWidth;
                    p2.y += braceOffset / 2;
                    p3.y += braceOffset;
                    p4.y += braceOffset / 2;
                }
                else
                {
                    // For horizontal text, braces extend in the X direction
                    double braceOffset = aLeftBrace ? -aBraceWidth : aBraceWidth;
                    p2.x += braceOffset / 2;
                    p3.x += braceOffset;
                    p4.x += braceOffset / 2;
                }

                // Draw the brace segments
                aGal.DrawLine( p1, p2 );
                aGal.DrawLine( p2, p3 );
                aGal.DrawLine( p3, p4 );
                aGal.DrawLine( p4, p5 );
            };

    const auto drawBracesAroundText =
            [&]( KIGFX::GAL& aGal, const wxArrayString& aLines, const VECTOR2D& aStartPos,
                 int aLineSpacing, const TEXT_ATTRIBUTES& aAttrs )
            {
                if( aLines.size() <= 1 )
                    return;

                // Calculate brace dimensions
                int braceWidth = aAttrs.m_Size.x / 3;  // Make braces a bit larger

                // Find the maximum line width to position braces
                int maxLineWidth = 0;
                KIFONT::FONT* font = aAttrs.m_Font;

                if( !font )
                {
                    const wxString defName = ( eeconfig() && !eeconfig()->m_Appearance.default_font.IsEmpty() )
                                                 ? eeconfig()->m_Appearance.default_font
                                                 : KIFONT::FONT::GetPreferredDefaultFontName();
                    font = KIFONT::FONT::GetFont( defName );
                }

                for( const wxString& line : aLines )
                {
                    wxString trimmedLine = line;
                    trimmedLine.Trim( true ).Trim( false );
                    VECTOR2I lineExtents = font->StringBoundaryLimits( trimmedLine, aAttrs.m_Size,
                                                                       aAttrs.m_StrokeWidth, false, false,
                                                                       KIFONT::METRICS() );
                    maxLineWidth = std::max( maxLineWidth, lineExtents.x );
                }

                // Calculate brace positions based on text vertical alignment and rotation
                VECTOR2D braceStart = aStartPos;
                VECTOR2D braceEnd = aStartPos;

                // Extend braces beyond the text bounds
                int textHeight = aAttrs.m_Size.y;
                int extraHeight = textHeight / 3;  // Extend braces by 1/3 of text height beyond text

                if( aAttrs.m_Angle == ANGLE_VERTICAL )
                {
                    // For vertical text, lines are spaced horizontally and braces are horizontal
                    braceEnd.x += ( (int) aLines.size() - 1 ) * aLineSpacing;

                    // Extend braces horizontally to encompass all lines plus extra space
                    braceStart.x -= 2 * extraHeight;

                    // Position braces in the perpendicular direction (Y) with proper spacing
                    int braceSpacing = maxLineWidth / 2 + braceWidth;

                    VECTOR2D topBraceStart = braceStart;
                    topBraceStart.y -= braceSpacing;

                    VECTOR2D topBraceEnd = braceEnd;
                    topBraceEnd.y -= braceSpacing;

                    drawBrace( aGal, topBraceStart, topBraceEnd, braceWidth, true, aAttrs );

                    VECTOR2D bottomBraceStart = braceStart;
                    bottomBraceStart.y += braceSpacing;

                    VECTOR2D bottomBraceEnd = braceEnd;
                    bottomBraceEnd.y += braceSpacing;

                    drawBrace( aGal, bottomBraceStart, bottomBraceEnd, braceWidth, false, aAttrs );
                }
                else
                {
                    // For horizontal text, lines are spaced vertically and braces are vertical
                    braceEnd.y += ( (int) aLines.size() - 1 ) * aLineSpacing;

                    // Extend braces vertically to encompass all lines plus extra space
                    braceStart.y -= 2 * extraHeight;

                    // Position braces in the perpendicular direction (X) with proper spacing
                    int braceSpacing = maxLineWidth / 2 + braceWidth;

                    // Draw left brace
                    VECTOR2D leftTop = braceStart;
                    leftTop.x -= braceSpacing;

                    VECTOR2D leftBottom = braceEnd;
                    leftBottom.x -= braceSpacing;

                    drawBrace( aGal, leftTop, leftBottom, braceWidth, true, aAttrs );

                    // Draw right brace
                    VECTOR2D rightTop = braceStart;
                    rightTop.x += braceSpacing;

                    VECTOR2D rightBottom = braceEnd;
                    rightBottom.x += braceSpacing;

                    drawBrace( aGal, rightTop, rightBottom, braceWidth, false, aAttrs );
                }
            };

    const auto drawBracesAroundTextBitmap =
            [&]( KIGFX::GAL& aGal, const wxArrayString& aLines, const VECTOR2D& aStartPos,
                 int aLineSpacing, const TEXT_ATTRIBUTES& aAttrs )
            {
                // Simplified brace drawing for bitmap text
                if( aLines.size() <= 1 )
                    return;

                int braceWidth = aAttrs.m_Size.x / 4;

                // Estimate max line width (less precise for bitmap text)
                int maxLineWidth = aAttrs.m_Size.x * 4;  // Conservative estimate

                // Calculate brace positions based on rotation
                VECTOR2D braceStart = aStartPos;
                VECTOR2D braceEnd = aStartPos;

                int textHalfHeight = aAttrs.m_Size.y / 2;

                if( aAttrs.m_Angle == ANGLE_VERTICAL )
                {
                    // For vertical text, lines are spaced horizontally
                    braceEnd.x += ( (int) aLines.size() - 1 ) * aLineSpacing;

                    VECTOR2D leftStart = braceStart;
                    leftStart.y -= maxLineWidth / 2.0 + braceWidth / 2.0;

                    VECTOR2D leftEnd = braceEnd;
                    leftEnd.y -= maxLineWidth / 2.0 + braceWidth / 2.0;

                    drawBrace( aGal, leftStart, leftEnd, braceWidth, true, aAttrs );

                    VECTOR2D rightStart = braceStart;
                    rightStart.y += maxLineWidth / 2.0 + braceWidth / 2.0;

                    VECTOR2D rightEnd = braceEnd;
                    rightEnd.y += maxLineWidth / 2.0 + braceWidth / 2.0;

                    drawBrace( aGal, rightStart, rightEnd, braceWidth, false, aAttrs );
                }
                else
                {
                    // For horizontal text, lines are spaced vertically
                    braceEnd.y += ( (int) aLines.size() - 1 ) * aLineSpacing;

                    VECTOR2D braceTop = braceStart;
                    braceTop.y -= textHalfHeight;

                    VECTOR2D braceBottom = braceEnd;
                    braceBottom.y += textHalfHeight;

                    VECTOR2D leftTop = braceTop;
                    leftTop.x -= maxLineWidth / 2.0 + braceWidth / 2.0;

                    VECTOR2D leftBottom = braceBottom;
                    leftBottom.x -= maxLineWidth / 2.0 + braceWidth / 2.0;

                    drawBrace( aGal, leftTop, leftBottom, braceWidth, true, aAttrs );

                    VECTOR2D rightTop = braceTop;
                    rightTop.x += maxLineWidth / 2.0 + braceWidth / 2.0;

                    VECTOR2D rightBottom = braceBottom;
                    rightBottom.x += maxLineWidth / 2.0 + braceWidth / 2.0;

                    drawBrace( aGal, rightTop, rightBottom, braceWidth, false, aAttrs );
                }
            };

    // Helper functions for drawing multi-line pin text with braces
    const auto drawMultiLineText =
            [&]( KIGFX::GAL& aGal, const wxString& aText, const VECTOR2D& aPosition,
                 const TEXT_ATTRIBUTES& aAttrs, const KIFONT::METRICS& aFontMetrics )
            {
                // Check if this is multi-line stacked pin text with braces
                if( aText.StartsWith( "[" ) && aText.EndsWith( "]" ) && aText.Contains( "\n" ) )
                {
                    // Extract content between braces and split into lines
                    wxString content = aText.Mid( 1, aText.Length() - 2 );
                    wxArrayString lines;
                    wxStringSplit( content, lines, '\n' );

                    if( lines.size() > 1 )
                    {
                        // Calculate line spacing (similar to EDA_TEXT::GetInterline)
                        int lineSpacing = KiROUND( aAttrs.m_Size.y * 1.3 );  // 130% of text height

                        // Calculate positioning based on text alignment and rotation
                        VECTOR2D startPos = aPosition;

                        if( aAttrs.m_Angle == ANGLE_VERTICAL )
                        {
                            // For vertical text, lines are spaced horizontally
                            // Adjust start position based on horizontal alignment
                            if( aAttrs.m_Halign == GR_TEXT_H_ALIGN_RIGHT )
                            {
                                int totalWidth = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.x -= totalWidth;
                            }
                            else if( aAttrs.m_Halign == GR_TEXT_H_ALIGN_CENTER )
                            {
                                int totalWidth = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.x -= totalWidth / 2.0;
                            }

                            // Draw each line
                            for( size_t i = 0; i < lines.size(); i++ )
                            {
                                VECTOR2D linePos = startPos;
                                linePos.x += i * lineSpacing;

                                wxString line = lines[i];
                                line.Trim( true ).Trim( false );

                                strokeText( aGal, line, linePos, aAttrs, aFontMetrics );
                            }
                        }
                        else
                        {
                            // For horizontal text, lines are spaced vertically
                            // Adjust start position based on vertical alignment
                            if( aAttrs.m_Valign == GR_TEXT_V_ALIGN_BOTTOM )
                            {
                                int totalHeight = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.y -= totalHeight;
                            }
                            else if( aAttrs.m_Valign == GR_TEXT_V_ALIGN_CENTER )
                            {
                                int totalHeight = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.y -= totalHeight / 2.0;
                            }

                            // Draw each line
                            for( size_t i = 0; i < lines.size(); i++ )
                            {
                                VECTOR2D linePos = startPos;
                                linePos.y += (int) i * lineSpacing;

                                wxString line = lines[i];
                                line.Trim( true ).Trim( false );

                                strokeText( aGal, line, linePos, aAttrs, aFontMetrics );
                            }
                        }

                        // Draw braces around the text
                        drawBracesAroundText( aGal, lines, startPos, lineSpacing, aAttrs );
                        return;
                    }
                }

                // Fallback to regular single-line text
                strokeText( aGal, aText, aPosition, aAttrs, aFontMetrics );
            };

    const auto boxMultiLineText =
            [&]( KIGFX::GAL& aGal, const wxString& aText, const VECTOR2D& aPosition,
                 const TEXT_ATTRIBUTES& aAttrs, const KIFONT::METRICS& aFontMetrics )
            {
                // Similar to drawMultiLineText but uses boxText for outline fonts
                if( aText.StartsWith( "[" ) && aText.EndsWith( "]" ) && aText.Contains( "\n" ) )
                {
                    wxString content = aText.Mid( 1, aText.Length() - 2 );
                    wxArrayString lines;
                    wxStringSplit( content, lines, '\n' );

                    if( lines.size() > 1 )
                    {
                        int lineSpacing = KiROUND( aAttrs.m_Size.y * 1.3 );
                        VECTOR2D startPos = aPosition;

                        if( aAttrs.m_Angle == ANGLE_VERTICAL )
                        {
                            // For vertical text, lines are spaced horizontally
                            if( aAttrs.m_Halign == GR_TEXT_H_ALIGN_RIGHT )
                            {
                                int totalWidth = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.x -= totalWidth;
                            }
                            else if( aAttrs.m_Halign == GR_TEXT_H_ALIGN_CENTER )
                            {
                                int totalWidth = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.x -= totalWidth / 2.0;
                            }

                            for( size_t i = 0; i < lines.size(); i++ )
                            {
                                VECTOR2D linePos = startPos;
                                linePos.x += (int) i * lineSpacing;

                                wxString line = lines[i];
                                line.Trim( true ).Trim( false );

                                boxText( aGal, line, linePos, aAttrs, aFontMetrics );
                            }
                        }
                        else
                        {
                            // For horizontal text, lines are spaced vertically
                            if( aAttrs.m_Valign == GR_TEXT_V_ALIGN_BOTTOM )
                            {
                                int totalHeight = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.y -= totalHeight;
                            }
                            else if( aAttrs.m_Valign == GR_TEXT_V_ALIGN_CENTER )
                            {
                                int totalHeight = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.y -= totalHeight / 2.0;
                            }

                            for( size_t i = 0; i < lines.size(); i++ )
                            {
                                VECTOR2D linePos = startPos;
                                linePos.y += (int) i * lineSpacing;

                                wxString line = lines[i];
                                line.Trim( true ).Trim( false );

                                boxText( aGal, line, linePos, aAttrs, aFontMetrics );
                            }
                        }

                        drawBracesAroundText( aGal, lines, startPos, lineSpacing, aAttrs );
                        return;
                    }
                }

                boxText( aGal, aText, aPosition, aAttrs, aFontMetrics );
            };

    const auto drawMultiLineBitmapText =
            [&]( KIGFX::GAL& aGal, const wxString& aText, const VECTOR2D& aPosition,
                 const TEXT_ATTRIBUTES& aAttrs )
            {
                // Similar to drawMultiLineText but uses bitmapText
                if( aText.StartsWith( "[" ) && aText.EndsWith( "]" ) && aText.Contains( "\n" ) )
                {
                    wxString content = aText.Mid( 1, aText.Length() - 2 );
                    wxArrayString lines;
                    wxStringSplit( content, lines, '\n' );

                    if( lines.size() > 1 )
                    {
                        int lineSpacing = KiROUND( aAttrs.m_Size.y * 1.3 );
                        VECTOR2D startPos = aPosition;

                        if( aAttrs.m_Angle == ANGLE_VERTICAL )
                        {
                            // For vertical text, lines are spaced horizontally
                            if( aAttrs.m_Halign == GR_TEXT_H_ALIGN_RIGHT )
                            {
                                int totalWidth = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.x -= totalWidth;
                            }
                            else if( aAttrs.m_Halign == GR_TEXT_H_ALIGN_CENTER )
                            {
                                int totalWidth = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.x -= totalWidth / 2.0;
                            }

                            for( size_t i = 0; i < lines.size(); i++ )
                            {
                                VECTOR2D linePos = startPos;
                                linePos.x += (int) i * lineSpacing;

                                wxString line = lines[i];
                                line.Trim( true ).Trim( false );

                                bitmapText( aGal, line, linePos, aAttrs );
                            }
                        }
                        else
                        {
                            // For horizontal text, lines are spaced vertically
                            if( aAttrs.m_Valign == GR_TEXT_V_ALIGN_BOTTOM )
                            {
                                int totalHeight = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.y -= totalHeight;
                            }
                            else if( aAttrs.m_Valign == GR_TEXT_V_ALIGN_CENTER )
                            {
                                int totalHeight = ( (int) lines.size() - 1 ) * lineSpacing;
                                startPos.y -= totalHeight / 2.0;
                            }

                            for( size_t i = 0; i < lines.size(); i++ )
                            {
                                VECTOR2D linePos = startPos;
                                linePos.y += (int) i * lineSpacing;

                                wxString line = lines[i];
                                line.Trim( true ).Trim( false );

                                bitmapText( aGal, line, linePos, aAttrs );
                            }
                        }

                        // Draw braces with bitmap text (simplified version)
                        drawBracesAroundTextBitmap( aGal, lines, startPos, lineSpacing, aAttrs );
                        return;
                    }
                }

                bitmapText( aGal, aText, aPosition, aAttrs );
            };

    const auto drawTextInfo =
            [&]( const PIN_LAYOUT_CACHE::TEXT_INFO& aTextInfo, const COLOR4D& aColor )
            {
                // const double iconSize = std::min( aPin->GetNameTextSize(), schIUScale.mmToIU( 1.5 ) );
                const bool renderTextAsBitmap = textRendersAsBitmap( *m_gal, aTextInfo.m_TextSize );

                // Which of these gets used depends on the font technology, so set both
                m_gal->SetStrokeColor( aColor );
                m_gal->SetFillColor( aColor );

                TEXT_ATTRIBUTES attrs;
                const wxString defFont = !m_schSettings.GetDefaultFont().IsEmpty()
                                             ? m_schSettings.GetDefaultFont()
                                             : KIFONT::FONT::GetPreferredDefaultFontName();
                attrs.m_Font = KIFONT::FONT::GetFont( defFont );
                attrs.m_Size = VECTOR2I( aTextInfo.m_TextSize, aTextInfo.m_TextSize );
                attrs.m_Halign = aTextInfo.m_HAlign;
                attrs.m_Valign = aTextInfo.m_VAlign;
                attrs.m_Angle = aTextInfo.m_Angle;
                attrs.m_StrokeWidth = aTextInfo.m_Thickness;

                if( drawingShadows )
                {
                    if( m_suppressChildTextShadow )
                        return;

                    attrs.m_StrokeWidth += KiROUND( shadowWidth );

                    if( !attrs.m_Font->IsOutline() )
                    {
                        drawMultiLineText( *m_gal, aTextInfo.m_Text, aTextInfo.m_TextPosition, attrs,
                                         aPin->GetFontMetrics() );
                    }
                    else
                    {
                        boxMultiLineText( *m_gal, aTextInfo.m_Text, aTextInfo.m_TextPosition, attrs,
                                          aPin->GetFontMetrics() );
                    }
                }
                else if( nonCached( aPin ) && renderTextAsBitmap )
                {
                    drawMultiLineBitmapText( *m_gal, aTextInfo.m_Text, aTextInfo.m_TextPosition, attrs );
                    const_cast<SCH_PIN*>( aPin )->SetFlags( IS_SHOWN_AS_BITMAP );
                }
                else
                {
                    drawMultiLineText( *m_gal, aTextInfo.m_Text, aTextInfo.m_TextPosition, attrs,
                                       aPin->GetFontMetrics() );
                    const_cast<SCH_PIN*>( aPin )->SetFlags( IS_SHOWN_AS_BITMAP );
                }
            };

    const auto getColorForLayer =
            [&]( int aDrawnLayer )
            {
                if( !aPin->IsVisible() )
                    return getRenderColor( aPin, LAYER_HIDDEN, drawingShadows, aDimmed );

                return getRenderColor( aPin, aDrawnLayer, drawingShadows, aDimmed );
            };

    // Request text layout info and draw it

    if( std::optional<PIN_LAYOUT_CACHE::TEXT_INFO> numInfo = cache.GetPinNumberInfo( shadowWidth ) )
        drawTextInfo( *numInfo, getColorForLayer( LAYER_PINNUM ) );

    if( std::optional<PIN_LAYOUT_CACHE::TEXT_INFO> nameInfo = cache.GetPinNameInfo( shadowWidth ) )
    {
        drawTextInfo( *nameInfo, getColorForLayer( LAYER_PINNAM ) );

        if( OPT_BOX2I altIconBox = cache.GetAltIconBBox() )
        {
            drawAltPinModesIcon( *m_gal, altIconBox->GetCenter(), altIconBox->GetWidth(),
                                 // Icon style doesn't work due to the tempPin having no alt
                                 // but maybe it's better with just one style anyway.
                                 true, nameInfo->m_Angle == ANGLE_VERTICAL, shadowWidth,
                                 getColorForLayer( LAYER_PINNAM ) );
        }
    }

    if( std::optional<PIN_LAYOUT_CACHE::TEXT_INFO> elecTypeInfo = cache.GetPinElectricalTypeInfo( shadowWidth ) )
        drawTextInfo( *elecTypeInfo, getColorForLayer( LAYER_PRIVATE_NOTES ) );
}


void SCH_PAINTER::drawAnchor( const VECTOR2I& aPos, bool aDrawingShadows )
{
    if( m_schSettings.IsPrinting() )
        return;

    // In order for the anchors to be visible but unobtrusive, their size must factor in the
    // current zoom level.
    const MATRIX3x3D& matrix = m_gal->GetScreenWorldMatrix();
    int radius = KiROUND( std::fabs( matrix.GetScale().x * TEXT_ANCHOR_SIZE ) / 25.0 )
                     + schIUScale.MilsToIU( TEXT_ANCHOR_SIZE );

    COLOR4D color = aDrawingShadows ? m_schSettings.GetLayerColor( LAYER_SELECTION_SHADOWS )
                                    : m_schSettings.GetLayerColor( LAYER_SCHEMATIC_ANCHOR );

    m_gal->SetStrokeColor( color );
    m_gal->SetIsStroke( true );
    m_gal->SetLineWidth( aDrawingShadows ? getShadowWidth( false )
                                         : m_schSettings.GetDanglingIndicatorThickness() );

    m_gal->DrawLine( aPos - VECTOR2I( radius, 0 ), aPos + VECTOR2I( radius, 0 ) );
    m_gal->DrawLine( aPos - VECTOR2I( 0, radius ), aPos + VECTOR2I( 0, radius ) );
}


void SCH_PAINTER::drawDanglingIndicator( const VECTOR2I& aPos, const COLOR4D& aColor, int aWidth,
                                         bool aDangling, bool aDrawingShadows, bool aBrightened )
{
    if( m_schSettings.IsPrinting() )
        return;

    int size = aDangling ? DANGLING_SYMBOL_SIZE : UNSELECTED_END_SIZE;

    if( !aDangling )
        aWidth /= 2;

    VECTOR2I radius( aWidth + schIUScale.MilsToIU( size / 2 ),
                     aWidth + schIUScale.MilsToIU( size / 2 ) );

    // Dangling symbols must be drawn in a slightly different colour so they can be seen when
    // they overlap with a junction dot.
    m_gal->SetStrokeColor( aColor.Brightened( 0.3 ) );
    m_gal->SetIsStroke( true );
    m_gal->SetIsFill( false );
    m_gal->SetLineWidth( aDrawingShadows ? getShadowWidth( aBrightened )
                                         : m_schSettings.GetDanglingIndicatorThickness() );

    m_gal->DrawRectangle( aPos - radius, aPos + radius );
}


void SCH_PAINTER::draw( const SCH_JUNCTION* aJct, int aLayer )
{
    bool highlightNetclassColors = false;
    EESCHEMA_SETTINGS* eeschemaCfg = eeconfig();

    if( eeschemaCfg )
    {
        highlightNetclassColors = eeschemaCfg->m_Selection.highlight_netclass_colors;
    }

    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    if( drawingShadows && !( aJct->IsBrightened() || aJct->IsSelected() ) )
        return;

    COLOR4D color;

    if( highlightNetclassColors && aLayer == aJct->GetLayer() )
        color = m_schSettings.GetLayerColor( aJct->GetLayer() );
    else
        color = getRenderColor( aJct, aJct->GetLayer(), drawingShadows );

    int junctionSize = std::max( aJct->GetEffectiveDiameter() / 2, schIUScale.mmToIU( 0.48 ) );

    if( junctionSize > 1 )
    {
        if( drawingShadows )
        {
            const int haloRad = KiROUND( junctionSize * 1.45 );
            GAL_SCOPED_ATTRS scoped( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
            m_gal->SetIsStroke( false );
            m_gal->SetIsFill( true );
            m_gal->SetFillColor( color.WithAlpha( 0.28 ) );
            m_gal->DrawCircle( aJct->GetPosition(), haloRad );
            m_gal->AdvanceDepth();
            m_gal->SetIsFill( false );
            m_gal->SetIsStroke( true );
            m_gal->SetLineWidth( getLineWidth( aJct, true ) );
            m_gal->SetStrokeColor( color.WithAlpha( 0.88 ) );
            m_gal->DrawCircle( aJct->GetPosition(), haloRad );
        }
        else
        {
            // Render a crisp, solid, high-contrast junction dot directly on top of wire intersections
            // (never pre-draw a same-depth background circle that z-rejects the dot in OpenGL GAL).
            m_gal->SetIsStroke( false );
            m_gal->SetIsFill( true );
            m_gal->SetFillColor( color );
            m_gal->DrawCircle( aJct->GetPosition(), junctionSize );
        }
    }
}


void SCH_PAINTER::draw( const SCH_LINE* aLine, int aLayer )
{
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;
    bool drawingNetColorHighlights = aLayer == LAYER_NET_COLOR_HIGHLIGHT;
    bool drawingWires = aLayer == LAYER_WIRE;
    bool drawingBusses = aLayer == LAYER_BUS;
    bool drawingDangling = aLayer == LAYER_DANGLING;
    bool drawingOP = aLayer == LAYER_OP_VOLTAGES;

    bool highlightNetclassColors = false;
    double             highlightAlpha = 0.6;
    EESCHEMA_SETTINGS* eeschemaCfg = eeconfig();
    double             hopOverScale = 0.0;
    int                defaultLineWidth = schIUScale.MilsToIU( DEFAULT_LINE_WIDTH_MILS );

    if( aLine->Schematic() )    // Can be nullptr when run from the color selection panel
    {
        hopOverScale = aLine->Schematic()->Settings().GetHopOverScale();
        defaultLineWidth = aLine->Schematic()->Settings().m_DefaultLineWidth;
    }
    else
    {
        hopOverScale = 4.2;
    }

    if( eeschemaCfg )
    {
        highlightNetclassColors = eeschemaCfg->m_Selection.highlight_netclass_colors;
        highlightAlpha = eeschemaCfg->m_Selection.highlight_netclass_colors_alpha;
    }

    if( !highlightNetclassColors && drawingNetColorHighlights )
        return;

    if( drawingNetColorHighlights && !( aLine->IsWire() || aLine->IsBus() ) )
        return;

    if( m_schSettings.m_OverrideItemColors && drawingNetColorHighlights )
        return;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    if( drawingShadows && !( aLine->IsBrightened() || aLine->IsSelected() ) )
        return;

    // Line end dangling status isn't updated until the line is finished drawing, so don't warn
    // them about ends that are probably connected
    if( aLine->IsNew() && drawingDangling )
        return;

    COLOR4D    color = getRenderColor( aLine, aLine->GetLayer(), drawingShadows );
    float      width = getLineWidth( aLine, drawingShadows, drawingNetColorHighlights );
    LINE_STYLE lineStyle = aLine->GetEffectiveLineStyle();

    if( highlightNetclassColors )
    {
        // Force default color for nets we are going to highlight
        if( drawingWires )
            color = m_schSettings.GetLayerColor( LAYER_WIRE );
        else if( drawingBusses )
            color = m_schSettings.GetLayerColor( LAYER_BUS );
    }

    if( drawingNetColorHighlights )
    {
        // Don't draw highlights for default-colored nets
        if( ( aLine->IsWire() && color == m_schSettings.GetLayerColor( LAYER_WIRE ) )
            || ( aLine->IsBus() && color == m_schSettings.GetLayerColor( LAYER_BUS ) ) )
        {
            return;
        }

        color = color.WithAlpha( color.a * highlightAlpha );
    }

    if( ( drawingDangling || drawingShadows ) && !aLine->IsNew() )
    {
        if( ( aLine->IsWire() && aLine->IsStartDangling() )
            || ( drawingShadows && aLine->IsSelected() && !aLine->HasFlag( STARTPOINT ) ) )
        {
            COLOR4D indicatorColor( color );

            if( drawingShadows && !aLine->HasFlag( STARTPOINT ) )
                indicatorColor.Invert();

            drawDanglingIndicator( aLine->GetStartPoint(), indicatorColor, KiROUND( width ),
                                   aLine->IsWire() && aLine->IsStartDangling(), drawingShadows,
                                   aLine->IsBrightened() );
        }

        if( ( aLine->IsWire() && aLine->IsEndDangling() )
            || ( drawingShadows && aLine->IsSelected() && !aLine->HasFlag( ENDPOINT ) ) )
        {
            COLOR4D indicatorColor( color );

            if( drawingShadows && !aLine->HasFlag( ENDPOINT ) )
                indicatorColor.Invert();

            drawDanglingIndicator( aLine->GetEndPoint(), indicatorColor, KiROUND( width ),
                                   aLine->IsWire() && aLine->IsEndDangling(), drawingShadows,
                                   aLine->IsBrightened() );
        }
    }

    if( drawingDangling )
        return;

    if( drawingOP && !aLine->GetOperatingPoint().IsEmpty() )
    {
        int             textSize = getOperatingPointTextSize();
        VECTOR2I        pos = aLine->GetMidPoint();
        int             textOffset = KiROUND( textSize * 0.22 );
        TEXT_ATTRIBUTES attrs;

        if( aLine->GetStartPoint().y == aLine->GetEndPoint().y )
        {
            pos.y -= textOffset;
            attrs.m_Halign = GR_TEXT_H_ALIGN_CENTER;
            attrs.m_Valign = GR_TEXT_V_ALIGN_BOTTOM;
        }
        else
        {
            pos.x += KiROUND( textOffset * 1.2 );
            attrs.m_Halign = GR_TEXT_H_ALIGN_LEFT;
            attrs.m_Valign = GR_TEXT_V_ALIGN_CENTER;
        }

        attrs.m_Font = KIFONT::FONT::GetFont();  // always use stroke font for performance
        attrs.m_Size = VECTOR2I( textSize, textSize );
        attrs.m_StrokeWidth = GetPenSizeForDemiBold( textSize );
        attrs.m_Color = m_schSettings.GetLayerColor( LAYER_OP_VOLTAGES );

        knockoutText( *m_gal, aLine->GetOperatingPoint(), pos, attrs, aLine->GetFontMetrics() );
    }

    if( drawingOP )
        return;

    m_gal->SetIsStroke( true );
    m_gal->SetIsFill( false );
    m_gal->SetStrokeColor( color );
    m_gal->SetLineWidth( width );

    std::vector<VECTOR3I> curr_wire_shape;

    const SCH_SCREEN* screen = dynamic_cast<const SCH_SCREEN*>( aLine->GetParent() );

    if( !screen && aLine->Schematic() )
        screen = aLine->Schematic()->GetCurrentScreen();

    if( ( aLine->IsWire() || aLine->IsBus() ) && hopOverScale > 0.0 && screen != nullptr )
    {
        double arcRadius = std::max( static_cast<double>( width ),
                                     static_cast<double>( defaultLineWidth ) ) * hopOverScale;
        curr_wire_shape = aLine->BuildWireWithHopShape( screen, arcRadius );
    }
    else
    {
        curr_wire_shape.emplace_back( aLine->GetStartPoint().x, aLine->GetStartPoint().y, 0 );
        curr_wire_shape.emplace_back( aLine->GetEndPoint().x, aLine->GetEndPoint().y, 0 );
    }

    for( size_t ii = 1; ii < curr_wire_shape.size(); ii++ )
    {
        VECTOR2I start( curr_wire_shape[ii-1].x, curr_wire_shape[ii-1].y );

        if( curr_wire_shape[ii-1].z == 0 )  // This is the start point of a segment
                                            // there are always 2 points in list for a segment
        {
            VECTOR2I end( curr_wire_shape[ii].x, curr_wire_shape[ii].y );
            drawLine( start, end, lineStyle, ( lineStyle <= LINE_STYLE::FIRST_TYPE || drawingShadows ), width );
        }
        else   // This is the start point of a arc. there are always 3 points in list for an arc
        {
            // Hop are a small arc, so use a solid line style gives best results
            VECTOR2I arc_middle( curr_wire_shape[ii].x, curr_wire_shape[ii].y );
            ii++;
            VECTOR2I arc_end( curr_wire_shape[ii].x, curr_wire_shape[ii].y );
            ii++;

            VECTOR2D dstart = start;
            VECTOR2D dmid = arc_middle;
            VECTOR2D dend = arc_end;
            VECTOR2D center = CalcArcCenter( dstart, dmid, dend );

            EDA_ANGLE startAngle( dstart - center );
            EDA_ANGLE midAngle( dmid - center );
            EDA_ANGLE endAngle( dend - center );

            EDA_ANGLE angle1 = midAngle - startAngle;
            EDA_ANGLE angle2 = endAngle - midAngle;

            EDA_ANGLE angle = angle1.Normalize180() + angle2.Normalize180();

            m_gal->DrawArc( center, ( dstart - center ).EuclideanNorm(), startAngle, angle );
        }
    }
}


void SCH_PAINTER::draw( const SCH_SHAPE* aShape, int aLayer, bool aDimmed )
{
    if( !isUnitAndConversionShown( aShape ) )
        return;

    if( aShape->IsPrivate() && !m_schSettings.m_IsSymbolEditor )
        return;

    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    LINE_STYLE lineStyle = aShape->GetEffectiveLineStyle();
    COLOR4D    color = getRenderColor( aShape, aLayer, drawingShadows, aDimmed );

    if( drawingShadows && !( aShape->IsBrightened() || aShape->IsSelected() ) )
        return;

    auto drawShape =
            [&]( const SCH_SHAPE* shape )
            {
                switch( shape->GetShape() )
                {
                case SHAPE_T::ARC:
                {
                    VECTOR2D start = shape->GetStart();
                    VECTOR2D mid = shape->GetArcMid();
                    VECTOR2D end = shape->GetEnd();
                    VECTOR2D center = CalcArcCenter( start, mid, end );

                    EDA_ANGLE startAngle( start - center );
                    EDA_ANGLE midAngle( mid - center );
                    EDA_ANGLE endAngle( end - center );

                    EDA_ANGLE angle1 = midAngle - startAngle;
                    EDA_ANGLE angle2 = endAngle - midAngle;

                    EDA_ANGLE angle = angle1.Normalize180() + angle2.Normalize180();

                    m_gal->DrawArc( center, ( start - center ).EuclideanNorm(), startAngle, angle );
                    break;
                }

                case SHAPE_T::CIRCLE:
                    m_gal->DrawCircle( shape->GetPosition(), shape->GetRadius() );
                    break;

                case SHAPE_T::RECTANGLE:
                    if( shape->GetCornerRadius() > 0 )
                    {
                        // Creates a normalized ROUNDRECT item
                        // (GetRectangleWidth() and GetRectangleHeight() can be < 0 with transforms
                        ROUNDRECT rr( SHAPE_RECT( shape->GetPosition(),
                                                  shape->GetRectangleWidth(),
                                                  shape->GetRectangleHeight() ),
                                      shape->GetCornerRadius(), true /* normalize */ );
                        SHAPE_POLY_SET poly;
                        rr.TransformToPolygon( poly, shape->GetMaxError() );
                        m_gal->DrawPolygon( poly );
                    }
                    else
                    {
                        m_gal->DrawRectangle( shape->GetPosition(), shape->GetEnd() );
                    }
                    break;

                case SHAPE_T::POLY:
                {
                    const std::vector<SHAPE*> polySegments = shape->MakeEffectiveShapes( true );

                    if( !polySegments.empty() )
                    {
                        std::deque<VECTOR2D> pts;

                        for( SHAPE* polySegment : polySegments )
                            pts.push_back( static_cast<SHAPE_SEGMENT*>( polySegment )->GetSeg().A );

                        pts.push_back( static_cast<SHAPE_SEGMENT*>( polySegments.back() )->GetSeg().B );

                        for( SHAPE* polySegment : polySegments )
                            delete polySegment;

                        m_gal->DrawPolygon( pts );
                    }
                    break;
                }

                case SHAPE_T::BEZIER:
                {
                    m_gal->DrawCurve( shape->GetStart(), shape->GetBezierC1(),
                                      shape->GetBezierC2(), shape->GetEnd() );
                    break;
                }

                default:
                    UNIMPLEMENTED_FOR( shape->SHAPE_T_asString() );
                }
            };

    if( aLayer == LAYER_SELECTION_SHADOWS )
    {
        if( eeconfig()->m_Selection.fill_shapes )
        {
            // Consider a NAND gate.  We have no idea which side of the arc is "inside"
            // so we can't reliably fill.
            if( aShape->GetShape() == SHAPE_T::ARC )
                m_gal->SetIsFill( aShape->IsSolidFill() );
            else
                m_gal->SetIsFill( true );

            m_gal->SetFillColor( color );
        }
        else
        {
            m_gal->SetIsFill( false );
        }

        // We still always draw the stroke, as otherwise single-segment shapes
        // (like a line) don't get a shadow, and special-casing them looks inconsistent.
        m_gal->SetIsStroke( true );
        m_gal->SetLineWidth( getLineWidth( aShape, true ) );
        m_gal->SetStrokeColor( color );

        drawShape( aShape );
    }
    else if( aLayer == LAYER_DEVICE_BACKGROUND || aLayer == LAYER_NOTES_BACKGROUND
             || aLayer == LAYER_SHAPES_BACKGROUND )
    {
        switch( aShape->GetFillMode() )
        {
        case FILL_T::NO_FILL:
            break;

        case FILL_T::FILLED_SHAPE:
            // Fill in the foreground layer
            break;

        case FILL_T::HATCH:
        case FILL_T::REVERSE_HATCH:
        case FILL_T::CROSS_HATCH:
            aShape->UpdateHatching();
            m_gal->SetIsFill( false );
            m_gal->SetIsStroke( true );
            m_gal->SetStrokeColor( color );
            m_gal->SetLineWidth( aShape->GetHatchLineWidth() );

            for( const SEG& seg : aShape->GetHatchLines() )
                m_gal->DrawLine( seg.A, seg.B );

            break;

        case FILL_T::FILLED_WITH_COLOR:
        case FILL_T::FILLED_WITH_BG_BODYCOLOR:
            // AD+ aesthetic: render warm cream/sage/elevated-slate IC & connector body fills (skip in B&W print).
            if( !m_schSettings.PrintBlackAndWhiteReq() && color.a > 0.01 )
            {
                m_gal->SetIsFill( true );
                m_gal->SetIsStroke( false );
                m_gal->SetFillColor( color );

                drawShape( aShape );
            }
            break;

        default:
            wxFAIL_MSG( wxT( "Unsupported fill type" ) );
        }
    }
    else if( aLayer == LAYER_DEVICE || aLayer == LAYER_NOTES || aLayer == LAYER_PRIVATE_NOTES
             || aLayer == LAYER_RULE_AREAS )
    {
        // Shapes filled with the device colour must be filled in the foreground
        if( aShape->GetFillMode() == FILL_T::FILLED_SHAPE )
        {
            m_gal->SetIsFill( true );
            m_gal->SetIsStroke( false );
            m_gal->SetFillColor( color );

            drawShape( aShape );
        }

        float lineWidth = getLineWidth( aShape, drawingShadows );

        if( lineWidth > 0 )
        {
            m_gal->SetIsFill( false );
            m_gal->SetIsStroke( true );
            m_gal->SetLineWidth( lineWidth );
            m_gal->SetStrokeColor( color );

            if( lineStyle <= LINE_STYLE::FIRST_TYPE || drawingShadows )
            {
                drawShape( aShape );
            }
            else
            {
                std::vector<SHAPE*> shapes = aShape->MakeEffectiveShapesForStroking();

                for( SHAPE* shape : shapes )
                {
                    STROKE_PARAMS::Stroke( shape, lineStyle, KiROUND( lineWidth ), &m_schSettings,
                            [this]( const VECTOR2I& a, const VECTOR2I& b )
                            {
                                // DrawLine has problem with 0 length lines so enforce minimum
                                if( a == b )
                                    m_gal->DrawLine( a+1, b );
                                else
                                    m_gal->DrawLine( a, b );
                            } );
                }

                for( SHAPE* shape : shapes )
                    delete shape;
            }
        }
    }
}


void SCH_PAINTER::draw( const SCH_TEXT* aText, int aLayer, bool aDimmed )
{
    if( !isUnitAndConversionShown( aText ) )
        return;

    if( aText->IsPrivate() && !m_schSettings.m_IsSymbolEditor )
        return;

    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    if( drawingShadows && !( aText->IsBrightened() || aText->IsSelected() ) )
        return;

    switch( aText->Type() )
    {
    case SCH_SHEET_PIN_T:       aLayer = LAYER_SHEETLABEL;                        break;
    case SCH_HIER_LABEL_T:      aLayer = LAYER_HIERLABEL;                         break;
    case SCH_GLOBAL_LABEL_T:    aLayer = LAYER_GLOBLABEL;                         break;
    case SCH_DIRECTIVE_LABEL_T: aLayer = LAYER_NETCLASS_REFS;                     break;
    case SCH_LABEL_T:           aLayer = LAYER_LOCLABEL;                          break;
    case SCH_TEXT_T:            aLayer = aText->GetParentSymbol() ? LAYER_DEVICE
                                                                  : LAYER_NOTES;  break;
    default:                    aLayer = LAYER_NOTES;                             break;
    }

    COLOR4D color = getRenderColor( aText, aLayer, drawingShadows, aDimmed );

    if( m_schematic )
    {
        SCH_CONNECTION* conn = nullptr;

        if( !aText->IsConnectivityDirty() )
            conn = aText->Connection();

        if( conn && conn->IsBus() )
            color = getRenderColor( aText, LAYER_BUS, drawingShadows, aDimmed );
    }

    if( !( aText->IsVisible() || aText->IsForceVisible() ) )
    {
        if( m_schSettings.m_IsSymbolEditor || eeconfig()->m_Appearance.show_hidden_fields )
            color = getRenderColor( aText, LAYER_HIDDEN, drawingShadows );
        else
            return;
    }

    // A zero-alpha color renders as an opaque artifact on some backends, so skip the glyphs.
    // The selection anchor below must still draw so a selected transparent item stays visible.
    bool transparentColor = !drawingShadows && color.a <= 0.0;

    m_gal->SetStrokeColor( color );
    m_gal->SetFillColor( color );
    m_gal->SetHoverColor( color );

    wxString        shownText( aText->GetShownText( true ) );
    VECTOR2I        text_offset = aText->GetSchematicTextOffset( &m_schSettings );
    TEXT_ATTRIBUTES attrs = aText->GetAttributes();
    KIFONT::FONT*   font = getFont( aText );

    if( aText->Type() == SCH_LABEL_T
        && attrs.m_Size.y >= schIUScale.MilsToIU( 48 )
        && attrs.m_Size.y <= schIUScale.MilsToIU( 52 ) )
    {
        const int snugSz = schIUScale.mmToIU( 1.02 );
        attrs.m_Size     = VECTOR2I( snugSz, snugSz );
    }

    attrs.m_Angle = aText->GetDrawRotation();
    attrs.m_StrokeWidth = KiROUND( getTextThickness( aText ) );

    if( transparentColor )
    {
        // Clear any hover URL so a hidden item leaves no stale clickable region behind.
        aText->SetActiveUrl( wxString() );
    }
    else if( drawingShadows
             && ( font->IsOutline() || aText->Type() == SCH_LABEL_T
                  || aText->Type() == SCH_GLOBAL_LABEL_T || aText->Type() == SCH_HIER_LABEL_T
                  || aText->Type() == SCH_DIRECTIVE_LABEL_T ) )
    {
        // Compute exact glyph-aligned bounding box using the same draw offset as the actual glyphs
        // (eliminates vertical shift on CJK / TrueType outline fonts where GetBoundingBox differs).
        VECTOR2I drawOffset = text_offset;
        if( aText->Type() == SCH_TEXT_T )
            drawOffset += aText->GetOffsetToMatchSCH_FIELD( nullptr );

        BOX2I bbox;
        bool  hasGlyphBox = false;
        auto  mergeGlyphs = [&]( const std::vector<std::unique_ptr<KIFONT::GLYPH>>& aGlyphs )
        {
            for( const auto& g : aGlyphs )
            {
                if( !g )
                    continue;
                const BOX2D gb = g->BoundingBox();
                if( gb.GetWidth() <= 0.0 && gb.GetHeight() <= 0.0 )
                    continue;
                const BOX2I gbi( VECTOR2I( KiROUND( gb.GetX() ), KiROUND( gb.GetY() ) ),
                                 VECTOR2I( KiROUND( gb.GetWidth() ), KiROUND( gb.GetHeight() ) ) );
                if( !hasGlyphBox )
                {
                    bbox        = gbi;
                    hasGlyphBox = true;
                }
                else
                {
                    bbox.Merge( gbi );
                }
            }
        };

        if( font && font->IsOutline() && !shownText.IsEmpty() )
        {
            if( attrs.m_Size != aText->GetTextSize() )
            {
                std::vector<std::unique_ptr<KIFONT::GLYPH>> tmpGlyphs;
                static_cast<const KIFONT::OUTLINE_FONT*>( font )->GetLinesAsGlyphs(
                        &tmpGlyphs, shownText, aText->GetDrawPos() + drawOffset, attrs,
                        aText->GetFontMetrics() );
                mergeGlyphs( tmpGlyphs );
            }
            else if( auto* cache = aText->GetRenderCache( font, shownText, drawOffset ) )
            {
                mergeGlyphs( *cache );
            }
        }

        if( !hasGlyphBox )
        {
            bbox = aText->GetBoundingBox();
            bbox.Move( drawOffset );
        }

        bbox.Inflate( schIUScale.mmToIU( 0.14 ), schIUScale.mmToIU( 0.12 ) );

        const COLOR4D sheetBg   = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
        const bool    isDark    = ( sheetBg.r * 0.299 + sheetBg.g * 0.587 + sheetBg.b * 0.114 ) < 0.35;
        const bool    brightOnly = aText->IsBrightened() && !aText->IsSelected();
        const COLOR4D borderCol = brightOnly
                ? m_schSettings.GetLayerColor( LAYER_BRIGHTENED ).WithAlpha( 0.96 )
                : ( isDark ? COLOR4D( 0.98, 0.62, 0.18, 0.98 )
                           : COLOR4D( 0.95, 0.58, 0.08, 0.98 ) );
        const COLOR4D washCol = brightOnly
                ? m_schSettings.GetLayerColor( LAYER_BRIGHTENED ).WithAlpha( isDark ? 0.20 : 0.16 )
                : COLOR4D( 0.35, 0.67, 0.96, isDark ? 0.18 : 0.15 );

        const VECTOR2I tl = bbox.GetOrigin();
        const VECTOR2I br = bbox.GetEnd();
        const VECTOR2I tr( br.x, tl.y );
        const VECTOR2I bl( tl.x, br.y );

        GAL_SCOPED_ATTRS scoped( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
        m_gal->SetIsFill( true );
        m_gal->SetIsStroke( false );
        m_gal->SetFillColor( washCol );
        m_gal->DrawRectangle( tl, br );
        m_gal->AdvanceDepth();
        m_gal->SetIsFill( false );
        m_gal->SetIsStroke( true );
        m_gal->SetStrokeColor( borderCol );
        m_gal->SetLineWidth( static_cast<float>( schIUScale.MilsToIU( 6.0 ) ) );
        m_gal->DrawRectangle( tl, br );
        m_gal->AdvanceDepth();
        m_gal->SetIsFill( true );
        m_gal->SetIsStroke( false );
        m_gal->SetFillColor( borderCol );
        const int h = schIUScale.MilsToIU( 6 );
        for( const VECTOR2I& c : { tl, tr, br, bl } )
        {
            m_gal->DrawRectangle( VECTOR2I( c.x - h, c.y - h ), VECTOR2I( c.x + h, c.y + h ) );
        }
    }
    else if( aText->GetLayer() == LAYER_DEVICE )
    {
        BOX2I    bBox = aText->GetBoundingBox();
        VECTOR2D pos = bBox.Centre();

        // Due to the fact a shadow text can be drawn left or right aligned, it needs to be
        // offset by shadowWidth/2 to be drawn at the same place as normal text.
        double shadowOffset = 0.0;

        if( drawingShadows )
        {
            double shadowWidth = getShadowWidth( !aText->IsSelected() );
            attrs.m_StrokeWidth += getShadowWidth( !aText->IsSelected() );

            const double adjust = 1.2f;      // Value chosen after tests
            shadowOffset = shadowWidth/2.0f * adjust;
        }

        if( attrs.m_Angle == ANGLE_VERTICAL )
        {
            switch( attrs.m_Halign )
            {
            case GR_TEXT_H_ALIGN_LEFT:
                pos.y = bBox.GetBottom() + shadowOffset;
                break;
            case GR_TEXT_H_ALIGN_CENTER:
                pos.y = ( bBox.GetTop() + bBox.GetBottom() ) / 2.0;
                break;
            case GR_TEXT_H_ALIGN_RIGHT:
                pos.y = bBox.GetTop() - shadowOffset;
                break;
            case GR_TEXT_H_ALIGN_INDETERMINATE:
                wxFAIL_MSG( wxT( "Indeterminate state legal only in dialogs." ) );
                break;
            }
        }
        else
        {
            switch( attrs.m_Halign )
            {
            case GR_TEXT_H_ALIGN_LEFT:
                pos.x = bBox.GetLeft() - shadowOffset;
                break;
            case GR_TEXT_H_ALIGN_CENTER:
                pos.x = ( bBox.GetLeft() + bBox.GetRight() ) / 2.0;
                break;
            case GR_TEXT_H_ALIGN_RIGHT:
                pos.x = bBox.GetRight() + shadowOffset;
                break;
            case GR_TEXT_H_ALIGN_INDETERMINATE:
                wxFAIL_MSG( wxT( "Indeterminate state legal only in dialogs." ) );
                break;
            }
        }

        // Because the text vertical position is the bounding box center, the text is drawn as
        // vertically centered.
        attrs.m_Valign = GR_TEXT_V_ALIGN_CENTER;

        strokeText( *m_gal, shownText, pos, attrs, aText->GetFontMetrics() );
    }
    else if( drawingShadows )
    {
        m_gal->SetIsFill( false );
        m_gal->SetIsStroke( true );
        attrs.m_StrokeWidth += KiROUND( getShadowWidth( !aText->IsSelected() ) );
        attrs.m_Underlined = false;

        // Fudge factors to match 6.0 positioning
        // New text stroking has width dependent offset but we need to center the shadow on the
        // stroke.  NB this offset is in font.cpp also.
        int fudge = KiROUND( getShadowWidth( !aText->IsSelected() ) / 1.52 );

        if( attrs.m_Halign == GR_TEXT_H_ALIGN_LEFT && attrs.m_Angle == ANGLE_0 )
            text_offset.x -= fudge;
        else if( attrs.m_Halign == GR_TEXT_H_ALIGN_RIGHT && attrs.m_Angle == ANGLE_90 )
            text_offset.y -= fudge;
        else if( attrs.m_Halign == GR_TEXT_H_ALIGN_RIGHT && attrs.m_Angle == ANGLE_0 )
            text_offset.x += fudge;
        else if( attrs.m_Halign == GR_TEXT_H_ALIGN_LEFT && attrs.m_Angle == ANGLE_90 )
            text_offset.y += fudge;

        strokeText( *m_gal, shownText, aText->GetDrawPos() + text_offset, attrs, aText->GetFontMetrics() );
    }
    else
    {
        wxString activeUrl;

        if( aText->IsRollover() && !aText->IsMoving() )
        {
            // Highlight any urls found within the text
            m_gal->SetHoverColor( m_schSettings.GetLayerColor( LAYER_HOVERED ) );

            // Highlight the whole text if it has a link definition
            if( aText->HasHyperlink() )
            {
                attrs.m_Hover = true;
                attrs.m_Underlined = true;
                activeUrl = aText->GetHyperlink();
            }
        }

        if( aText->Type() == SCH_TEXT_T )
            text_offset += aText->GetOffsetToMatchSCH_FIELD( nullptr );

        if( nonCached( aText ) && aText->RenderAsBitmap( m_gal->GetWorldScale() )
                               && !shownText.Contains( wxT( "\n" ) ) )
        {
            bitmapText( *m_gal, shownText, aText->GetDrawPos() + text_offset, attrs );
            const_cast<SCH_TEXT*>( aText )->SetFlags( IS_SHOWN_AS_BITMAP );
        }
        else
        {
            std::vector<std::unique_ptr<KIFONT::GLYPH>>* cache = nullptr;

            if( !aText->IsRollover() && font->IsOutline() )
                cache = aText->GetRenderCache( font, shownText, text_offset );

            if( cache )
            {
                m_gal->SetLineWidth( attrs.m_StrokeWidth );
                m_gal->DrawGlyphs( *cache );
            }
            else
            {
                strokeText( *m_gal, shownText, aText->GetDrawPos() + text_offset, attrs,
                            aText->GetFontMetrics(), aText->GetRolloverPos(), &activeUrl );
            }

            const_cast<SCH_TEXT*>( aText )->ClearFlags( IS_SHOWN_AS_BITMAP );
        }

        aText->SetActiveUrl( activeUrl );
    }

    // Draw anchor
    if( aText->IsSelected() )
    {
        bool showAnchor;

        switch( aText->Type() )
        {
        case SCH_TEXT_T:
            showAnchor = true;
            break;

        case SCH_LABEL_T:
            // Don't clutter things up if we're already showing a dangling indicator
            showAnchor = !static_cast<const SCH_LABEL*>( aText )->IsDangling();
            break;

        case SCH_DIRECTIVE_LABEL_T:
        case SCH_HIER_LABEL_T:
        case SCH_GLOBAL_LABEL_T:
        case SCH_SHEET_PIN_T:
            // These all have shapes and so don't need anchors
            showAnchor = false;
            break;

        default:
            showAnchor = false;
            break;
        }

        if( showAnchor )
            drawAnchor( aText->GetPosition(), drawingShadows );
    }
}


void SCH_PAINTER::draw( const SCH_TEXTBOX* aTextBox, int aLayer, bool aDimmed )
{
    if( aTextBox->Type() == SCH_TABLECELL_T )
    {
        const SCH_TABLECELL* cell = static_cast<const SCH_TABLECELL*>( aTextBox );

        if( cell->GetColSpan() == 0 || cell->GetRowSpan() == 0 )
            return;
    }

    if( !isUnitAndConversionShown( aTextBox ) )
        return;

    if( aTextBox->IsPrivate() && !m_schSettings.m_IsSymbolEditor )
        return;

    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    COLOR4D       color = getRenderColor( aTextBox, aLayer, drawingShadows, aDimmed );
    COLOR4D       bg = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
    float         borderWidth = getLineWidth( aTextBox, drawingShadows );
    KIFONT::FONT* font = getFont( aTextBox );

    auto drawText =
            [&]()
            {
                wxString        shownText = aTextBox->GetShownText( true );
                TEXT_ATTRIBUTES attrs = aTextBox->GetAttributes();
                wxString        activeUrl;

                attrs.m_Angle = aTextBox->GetDrawRotation();
                attrs.m_StrokeWidth = KiROUND( getTextThickness( aTextBox ) );

                if( aTextBox->IsRollover() && !aTextBox->IsMoving() )
                {
                    // Highlight any urls found within the text
                    m_gal->SetHoverColor( m_schSettings.GetLayerColor( LAYER_HOVERED ) );

                    // Highlight the whole text if it has a link definition
                    if( aTextBox->HasHyperlink() )
                    {
                        attrs.m_Hover = true;
                        attrs.m_Underlined = true;
                        activeUrl = aTextBox->GetHyperlink();
                    }
                }

                std::vector<std::unique_ptr<KIFONT::GLYPH>>* cache = nullptr;

                if( !aTextBox->IsRollover() && font->IsOutline() )
                    cache = aTextBox->GetRenderCache( font, shownText );

                if( cache )
                {
                    m_gal->SetLineWidth( attrs.m_StrokeWidth );
                    m_gal->DrawGlyphs( *cache );
                }
                else
                {
                    strokeText( *m_gal, shownText, aTextBox->GetDrawPos(), attrs,
                                aTextBox->GetFontMetrics(), aTextBox->GetRolloverPos(), &activeUrl );
                }

                aTextBox->SetActiveUrl( activeUrl );
            };

    if( drawingShadows && !( aTextBox->IsBrightened() || aTextBox->IsSelected() ) )
        return;

    bool transparentColor = !drawingShadows && color.a <= 0.0;

    m_gal->SetFillColor( color );
    m_gal->SetStrokeColor( color );
    m_gal->SetHoverColor( color );

    if( aLayer == LAYER_SELECTION_SHADOWS )
    {
        m_gal->SetIsFill( true );
        m_gal->SetIsStroke( false );
        m_gal->SetLineWidth( borderWidth );

        m_gal->DrawRectangle( aTextBox->GetPosition(), aTextBox->GetEnd() );
    }
    else if( aLayer == LAYER_DEVICE_BACKGROUND || aLayer == LAYER_NOTES_BACKGROUND
             || aLayer == LAYER_SHAPES_BACKGROUND )
    {
        // Do not fill the shape in B&W print mode, to avoid to visible items
        // inside the shape
        if( !transparentColor && aTextBox->IsSolidFill() && !m_schSettings.PrintBlackAndWhiteReq() )
        {
            m_gal->SetIsFill( true );
            m_gal->SetIsStroke( false );
            m_gal->SetLineWidth( borderWidth );

            m_gal->DrawRectangle( aTextBox->GetPosition(), aTextBox->GetEnd() );
        }
    }
    else if( aLayer == LAYER_DEVICE || aLayer == LAYER_NOTES || aLayer == LAYER_PRIVATE_NOTES )
    {
        if( transparentColor )
            aTextBox->SetActiveUrl( wxString() );
        else
            drawText();

        if( aTextBox->Type() != SCH_TABLECELL_T && borderWidth > 0 )
        {
            COLOR4D    borderColor = aTextBox->GetStroke().GetColor();
            LINE_STYLE borderStyle = aTextBox->GetEffectiveLineStyle();
            double     transparency = aTextBox->GetForcedTransparency();

            if( m_schSettings.m_OverrideItemColors || aTextBox->IsBrightened()
                    || borderColor == COLOR4D::UNSPECIFIED )
            {
                borderColor = m_schSettings.GetLayerColor( aLayer );
            }

            if( transparency > 0.0 )
                borderColor = borderColor.WithAlpha( borderColor.a * ( 1.0 - transparency ) );

            if( aDimmed )
            {
                borderColor = borderColor.Mix( bg, 0.5f );
                borderColor.Desaturate( );
            }

            m_gal->SetIsFill( false );
            m_gal->SetIsStroke( true );
            m_gal->SetStrokeColor( borderColor );
            m_gal->SetLineWidth( borderWidth );

            if( borderStyle <= LINE_STYLE::FIRST_TYPE || drawingShadows )
            {
                m_gal->DrawRectangle( aTextBox->GetPosition(), aTextBox->GetEnd() );
            }
            else
            {
                std::vector<SHAPE*> shapes = aTextBox->MakeEffectiveShapes( true );

                for( SHAPE* shape : shapes )
                {
                    STROKE_PARAMS::Stroke( shape, borderStyle, KiROUND( borderWidth ),
                            &m_schSettings,
                            [this]( const VECTOR2I& a, const VECTOR2I& b )
                            {
                                // DrawLine has problem with 0 length lines so enforce minimum
                                if( a == b )
                                    m_gal->DrawLine( a+1, b );
                                else
                                    m_gal->DrawLine( a, b );
                            } );
                }

                for( SHAPE* shape : shapes )
                    delete shape;
            }
        }
    }
}


void SCH_PAINTER::draw( const SCH_TABLE* aTable, int aLayer, bool aDimmed )
{
    if( aTable->GetCells().empty() )
        return;

    for( SCH_TABLECELL* cell : aTable->GetCells() )
        draw( cell, aLayer, aDimmed );

    if( aLayer == LAYER_SELECTION_SHADOWS )
        return;

    aTable->DrawBorders(
            [&]( const VECTOR2I& ptA, const VECTOR2I& ptB, const STROKE_PARAMS& stroke )
            {
                int        lineWidth = stroke.GetWidth();
                COLOR4D    color = stroke.GetColor();
                LINE_STYLE lineStyle = stroke.GetLineStyle();

                if( lineWidth == 0 )
                    lineWidth = m_schSettings.GetDefaultPenWidth();

                if( color == COLOR4D::UNSPECIFIED )
                    color = m_schSettings.GetLayerColor( LAYER_NOTES );

                if( lineStyle == LINE_STYLE::DEFAULT )
                    lineStyle = LINE_STYLE::SOLID;

                m_gal->SetIsFill( false );
                m_gal->SetIsStroke( true );
                m_gal->SetStrokeColor( color );
                m_gal->SetLineWidth( (float) lineWidth );

                if( lineStyle <= LINE_STYLE::FIRST_TYPE )
                {
                    m_gal->DrawLine( ptA, ptB );
                }
                else
                {
                    SHAPE_SEGMENT seg( ptA, ptB );
                    STROKE_PARAMS::Stroke( &seg, lineStyle, lineWidth, &m_schSettings,
                            [&]( const VECTOR2I& a, const VECTOR2I& b )
                            {
                                // DrawLine has problem with 0 length lines so enforce minimum
                                if( a == b )
                                    m_gal->DrawLine( a+1, b );
                                else
                                    m_gal->DrawLine( a, b );
                            } );
                }
            } );
}


wxString SCH_PAINTER::expandLibItemTextVars( const wxString& aSourceText,
                                             const SCH_SYMBOL* aSymbolContext )
{
    std::function<bool( wxString* )> symbolResolver =
            [&]( wxString* token ) -> bool
            {
                if( !m_schematic )
                    return false;

                return aSymbolContext->ResolveTextVar( &m_schematic->CurrentSheet(), token );
            };

    return ExpandTextVars( aSourceText, &symbolResolver );
}


void SCH_PAINTER::draw( const SCH_SYMBOL* aSymbol, int aLayer )
{
    auto t1 = std::chrono::high_resolution_clock::now();
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    std::optional<SCH_SHEET_PATH> optSheetPath;

    wxString variantName;

    if( m_schematic )
    {
        optSheetPath = m_schematic->CurrentSheet();
        variantName = m_schematic->GetCurrentVariant();
        wxLogTrace( traceSchPainter,
                    "SCH_PAINTER::draw symbol %s: Current sheet path='%s', variant='%s', size=%zu, empty=%d",
                    aSymbol->m_Uuid.AsString(),
                    variantName.IsEmpty() ? GetDefaultVariantName() : variantName,
                    optSheetPath->Path().AsString(),
                    optSheetPath->size(),
                    optSheetPath->empty() ? 1 : 0 );
    }

    SCH_SHEET_PATH* sheetPath = optSheetPath ? &optSheetPath.value() : nullptr;
    bool DNP = aSymbol->GetDNP( sheetPath, variantName );
    if( !DNP && !aSymbol->IsPower() )
    {
        const wxString valTxt = aSymbol->GetValue( true, sheetPath, false );
        const wxScopedCharBuffer valUtf8 = valTxt.ToUTF8();
        if( valUtf8 && lixteen::pcb::IsComponentValueMarkedNc( valUtf8.data() ) )
            DNP = true;
    }
    bool markExclusion = eeconfig()->m_Appearance.mark_sim_exclusions && aSymbol->GetExcludedFromSim( sheetPath,
                                                                                                      variantName );

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    struct ScopedBoolGuard
    {
        bool& slot;
        bool  prev;
        ScopedBoolGuard( bool& aSlot, bool aNext ) : slot( aSlot ), prev( aSlot ) { slot = aNext; }
        ~ScopedBoolGuard() { slot = prev; }
    };

    // When the entire symbol is selected or highlighted, suppress fragmented per-pin/per-field
    // shadow boxes so the symbol renders one clean, unified translucent selection highlight.
    const bool symHighlighted = ( aSymbol->IsSelected() || aSymbol->IsBrightened() );
    ScopedBoolGuard suppressChildShadows( m_suppressChildTextShadow,
                                          drawingShadows && symHighlighted );

    if( !drawingShadows || eeconfig()->m_Selection.draw_selected_children )
    {
        for( const SCH_FIELD& field : aSymbol->GetFields() )
            draw( &field, aLayer, DNP );
    }

    if( isFieldsLayer( aLayer ) )
        return;

    if( drawingShadows && !( aSymbol->IsBrightened() || aSymbol->IsSelected() ) )
    {
        // Don't exit here; symbol may still have selected pins
        // return;
    }

    int unit = m_schematic ? aSymbol->GetUnitSelection( &m_schematic->CurrentSheet() ) : 1;
    int bodyStyle = aSymbol->GetBodyStyle();

    // Use dummy symbol if the actual couldn't be found (or couldn't be locked).
    LIB_SYMBOL*           originalSymbol = aSymbol->GetLibSymbolRef() ? aSymbol->GetLibSymbolRef().get()
                                                                      : LIB_SYMBOL::GetDummy();
    std::vector<SCH_PIN*> originalPins = originalSymbol->GetGraphicalPins( unit, bodyStyle );

    // Copy the source so we can re-orient and translate it.
    auto       tCopy1 = std::chrono::high_resolution_clock::now();
    LIB_SYMBOL tempSymbol( *originalSymbol, nullptr, false );
    auto       tCopy2 = std::chrono::high_resolution_clock::now();

    if( std::chrono::duration_cast<std::chrono::microseconds>( tCopy2 - tCopy1 ).count() > 100 )
    {
        wxLogTrace( traceSchPainter, "SCH_PAINTER::draw symbol copy %s: %lld us", aSymbol->m_Uuid.AsString(),
                    std::chrono::duration_cast<std::chrono::microseconds>( tCopy2 - tCopy1 ).count() );
    }

    std::vector<SCH_PIN*> tempPins = tempSymbol.GetGraphicalPins( unit, bodyStyle );

    tempSymbol.SetFlags( aSymbol->GetFlags() );

    // Classify semantic visual role for AD+ palette hierarchy (passives=blue, connectors=terracotta, ICs=burgundy+cream).
    auto extractAlphaPrefix = []( const wxString& s ) -> wxString
    {
        wxString pfx;
        for( wxUniChar ch : s )
        {
            if( ch == '#' || ch == ' ' || ch == '\t' )
                continue;
            if( wxIsalpha( ch ) )
                pfx += wxToupper( ch );
            else
                break;
        }
        return pfx;
    };

    const wxString refStr = aSymbol->GetRef( sheetPath, false );
    const wxString refPfx = extractAlphaPrefix( refStr );
    const wxString libItemUpper = wxString::FromUTF8( aSymbol->GetLibId().GetLibItemName() ).Upper();
    const wxString effPfx = !refPfx.IsEmpty() ? refPfx : extractAlphaPrefix( libItemUpper );

    SymbolSemanticRole role = SEM_IC_BODY;
    if( aSymbol->IsPower() )
    {
        role = SEM_POWER_RAIL;
    }
    else if( effPfx == wxS( "R" ) || effPfx == wxS( "C" ) || effPfx == wxS( "L" )
             || effPfx == wxS( "FB" ) || effPfx == wxS( "D" ) || effPfx == wxS( "LED" )
             || effPfx == wxS( "Y" ) || effPfx == wxS( "X" ) || effPfx == wxS( "F" ) )
    {
        role = SEM_PASSIVE_BLUE;
    }
    else if( effPfx == wxS( "J" ) || effPfx == wxS( "P" ) || effPfx == wxS( "CN" )
             || effPfx == wxS( "CON" ) || effPfx == wxS( "XS" ) || effPfx == wxS( "XP" ) )
    {
        role = SEM_CONNECTOR_AMBER;
    }

    // Morph standard 2-pin European rectangular box resistors (e.g. Device:R) into crisp IEEE 6-peak zigzags on render clone.
    if( role == SEM_PASSIVE_BLUE
        && ( effPfx == wxS( "R" ) || libItemUpper == wxS( "R" ) || libItemUpper == wxS( "R_SMALL" ) )
        && tempPins.size() == 2 )
    {
        SCH_SHAPE* singleRect = nullptr;
        int        shapeCount = 0;
        for( SCH_ITEM& item : tempSymbol.GetDrawItems() )
        {
            if( item.Type() != SCH_SHAPE_T )
                continue;
            if( unit && item.GetUnit() && item.GetUnit() != unit )
                continue;
            if( bodyStyle && item.GetBodyStyle() && item.GetBodyStyle() != bodyStyle )
                continue;
            ++shapeCount;
            SCH_SHAPE* sh = static_cast<SCH_SHAPE*>( &item );
            if( sh->GetShape() == SHAPE_T::RECTANGLE )
                singleRect = sh;
        }
        if( shapeCount == 1 && singleRect != nullptr )
        {
            const VECTOR2I s0 = singleRect->GetStart();
            const VECTOR2I s1 = singleRect->GetEnd();
            const int      cx = ( s0.x + s1.x ) / 2;
            const int      cy = ( s0.y + s1.y ) / 2;
            const int      dx = std::abs( s1.x - s0.x );
            const int      dy = std::abs( s1.y - s0.y );
            std::vector<VECTOR2I> zigPts;
            zigPts.reserve( 10 );

            if( dy >= dx )
            {
                const int yMin = std::min( s0.y, s1.y );
                const int yMax = std::max( s0.y, s1.y );
                const int span = yMax - yMin;
                const int amp  = KiROUND( std::max<double>( dx * 0.42, schIUScale.mmToIU( 0.68 ) ) );
                static constexpr double kFrac[6] = { 0.1875, 0.3125, 0.4375, 0.5625, 0.6875, 0.8125 };
                zigPts.emplace_back( cx, yMin );
                zigPts.emplace_back( cx, yMin + KiROUND( span * 0.125 ) );
                for( int k = 0; k < 6; ++k )
                    zigPts.emplace_back( cx + ( ( k % 2 == 0 ) ? amp : -amp ), yMin + KiROUND( span * kFrac[k] ) );
                zigPts.emplace_back( cx, yMax - KiROUND( span * 0.125 ) );
                zigPts.emplace_back( cx, yMax );
            }
            else
            {
                const int xMin = std::min( s0.x, s1.x );
                const int xMax = std::max( s0.x, s1.x );
                const int span = xMax - xMin;
                const int amp  = KiROUND( std::max<double>( dy * 0.42, schIUScale.mmToIU( 0.68 ) ) );
                static constexpr double kFrac[6] = { 0.1875, 0.3125, 0.4375, 0.5625, 0.6875, 0.8125 };
                zigPts.emplace_back( xMin, cy );
                zigPts.emplace_back( xMin + KiROUND( span * 0.125 ), cy );
                for( int k = 0; k < 6; ++k )
                    zigPts.emplace_back( xMin + KiROUND( span * kFrac[k] ), cy + ( ( k % 2 == 0 ) ? amp : -amp ) );
                zigPts.emplace_back( xMax - KiROUND( span * 0.125 ), cy );
                zigPts.emplace_back( xMax, cy );
            }

            singleRect->SetShape( SHAPE_T::POLY );
            singleRect->SetFillMode( FILL_T::NO_FILL );
            singleRect->SetPolyPoints( zigPts );
            if( singleRect->GetPolyShape().OutlineCount() > 0 )
                singleRect->GetPolyShape().Outline( 0 ).SetClosed( false );
        }
    }

    // Ensure IC and connector rectangular bodies receive the soft AD+ ivory/card fill even if library left NO_FILL.
    if( role == SEM_IC_BODY || role == SEM_CONNECTOR_AMBER )
    {
        for( SCH_ITEM& item : tempSymbol.GetDrawItems() )
        {
            if( item.Type() != SCH_SHAPE_T )
                continue;
            SCH_SHAPE* sh = static_cast<SCH_SHAPE*>( &item );
            if( sh->GetShape() == SHAPE_T::RECTANGLE && sh->GetFillMode() == FILL_T::NO_FILL )
                sh->SetFillMode( FILL_T::FILLED_WITH_BG_BODYCOLOR );
        }
    }

    OrientAndMirrorSymbolItems( &tempSymbol, aSymbol->GetOrientation() );

    for( SCH_ITEM& tempItem : tempSymbol.GetDrawItems() )
    {
        tempItem.SetFlags( aSymbol->GetFlags() );     // SELECTED, HIGHLIGHTED, BRIGHTENED,
        tempItem.Move( aSymbol->GetPosition() );

        if( tempItem.Type() == SCH_TEXT_T )
        {
            SCH_TEXT* textItem = static_cast<SCH_TEXT*>( &tempItem );

            if( textItem->HasTextVars() )
                textItem->SetText( expandLibItemTextVars( textItem->GetText(), aSymbol ) );
        }
        else if( tempItem.Type() == SCH_TEXTBOX_T )
        {
            SCH_TEXTBOX* textboxItem = static_cast<SCH_TEXTBOX*>( &tempItem );

            if( textboxItem->HasTextVars() )
                textboxItem->SetText( expandLibItemTextVars( textboxItem->GetText(), aSymbol ) );
        }
    }

    // Copy the pin info from the symbol to the temp pins
    for( unsigned i = 0; i < tempPins.size(); ++ i )
    {
        SCH_PIN* symbolPin = aSymbol->GetPin( originalPins[ i ] );
        SCH_PIN* tempPin = tempPins[ i ];

        tempPin->SetFlipStackedTextSide( originalPins[i]->StackedTextSideFlipped( aSymbol->GetTransform() ) );

        if( !symbolPin )
            continue;

        tempPin->ClearFlags();
        tempPin->SetFlags( symbolPin->GetFlags() );     // SELECTED, HIGHLIGHTED, BRIGHTENED,
                                                        // IS_SHOWN_AS_BITMAP

        tempPin->SetName( expandLibItemTextVars( symbolPin->GetShownName(), aSymbol ) );
        tempPin->SetType( symbolPin->GetType() );
        tempPin->SetShape( symbolPin->GetShape() );

        if( symbolPin->IsDangling() )
            tempPin->SetFlags( IS_DANGLING );
        else
            tempPin->ClearFlags( IS_DANGLING );

        tempPin->SetOperatingPoint( symbolPin->GetOperatingPoint() );
    }

    struct ScopedRoleGuard
    {
        SymbolSemanticRole& slot;
        SymbolSemanticRole  prev;
        ScopedRoleGuard( SymbolSemanticRole& aSlot, SymbolSemanticRole aNext ) :
                slot( aSlot ), prev( aSlot )
        {
            slot = aNext;
        }
        ~ScopedRoleGuard() { slot = prev; }
    };

    {
        ScopedRoleGuard roleGuard( m_symbolSemanticRole, role );
        draw( &tempSymbol, aLayer, false, aSymbol->GetUnit(), aSymbol->GetBodyStyle(), DNP );
    }

    // Dual-frame crisp selection highlight overlay on LAYER_DEVICE:
    //   1) Outer pin-inclusive subtle gray frame + very light translucent wash + 4 golden-yellow L-corner brackets
    //   2) Inner body crisp amber-orange frame + 4 solid orange corner handles (no heavy interior wash obscuring text)
    //   3) Combined with the soft sky-blue stroke/pin halo drawn on LAYER_SELECTION_SHADOWS.
    if( symHighlighted && aLayer == LAYER_DEVICE && !m_schSettings.IsPrinting() )
    {
        BOX2I fullBox = aSymbol->GetBodyAndPinsBoundingBox();
        BOX2I bodyBox = aSymbol->GetBodyBoundingBox();

        if( fullBox.GetWidth() <= 0 || fullBox.GetHeight() <= 0 )
            fullBox = bodyBox;
        if( bodyBox.GetWidth() <= 0 || bodyBox.GetHeight() <= 0 )
            bodyBox = fullBox;

        if( fullBox.GetWidth() > 0 || fullBox.GetHeight() > 0 )
        {
            const COLOR4D sheetBg = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
            const bool    isDark  = ( sheetBg.r * 0.299 + sheetBg.g * 0.587 + sheetBg.b * 0.114 ) < 0.35;
            const bool    brightOnly = aSymbol->IsBrightened() && !aSymbol->IsSelected();

            BOX2I outerBox = fullBox;
            outerBox.Inflate( schIUScale.MilsToIU( 14 ), schIUScale.MilsToIU( 14 ) );

            BOX2I innerBox = bodyBox;
            innerBox.Inflate( schIUScale.MilsToIU( 20 ), schIUScale.MilsToIU( 20 ) );

            const VECTOR2I oTL = outerBox.GetOrigin();
            const VECTOR2I oBR = outerBox.GetEnd();
            const VECTOR2I oTR( oBR.x, oTL.y );
            const VECTOR2I oBL( oTL.x, oBR.y );

            const VECTOR2I iTL = innerBox.GetOrigin();
            const VECTOR2I iBR = innerBox.GetEnd();
            const VECTOR2I iTR( iBR.x, iTL.y );
            const VECTOR2I iBL( iTL.x, iBR.y );

            const COLOR4D outerWash = brightOnly
                    ? m_schSettings.GetLayerColor( LAYER_BRIGHTENED ).WithAlpha( isDark ? 0.16 : 0.12 )
                    : ( isDark ? COLOR4D( 0.98, 0.80, 0.15, 0.05 )
                               : COLOR4D( 0.99, 0.97, 0.82, 0.15 ) );
            const COLOR4D outerBorder = isDark ? COLOR4D( 0.48, 0.54, 0.64, 0.65 )
                                               : COLOR4D( 0.58, 0.60, 0.63, 0.72 );
            const COLOR4D bracketCol = brightOnly
                    ? m_schSettings.GetLayerColor( LAYER_BRIGHTENED ).WithAlpha( 0.96 )
                    : ( isDark ? COLOR4D( 0.98, 0.82, 0.16, 0.98 )
                               : COLOR4D( 0.92, 0.76, 0.06, 0.98 ) );
            const COLOR4D orangeCol = brightOnly
                    ? m_schSettings.GetLayerColor( LAYER_BRIGHTENED ).WithAlpha( 0.98 )
                    : ( isDark ? COLOR4D( 0.98, 0.62, 0.18, 0.98 )
                               : COLOR4D( 0.95, 0.58, 0.08, 0.98 ) );

            GAL_SCOPED_ATTRS hlAttrs( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );

            // 1. Subtle translucent outer pin-inclusive wash & ultra-fine gray frame
            m_gal->AdvanceDepth();
            m_gal->SetIsFill( true );
            m_gal->SetIsStroke( false );
            m_gal->SetFillColor( outerWash );
            m_gal->DrawRectangle( oTL, oBR );

            m_gal->AdvanceDepth();
            m_gal->SetIsFill( false );
            m_gal->SetIsStroke( true );
            m_gal->SetLineWidth( static_cast<float>( schIUScale.MilsToIU( 4.5 ) ) );
            m_gal->SetStrokeColor( outerBorder );
            m_gal->DrawRectangle( oTL, oBR );

            // 2. Four golden-yellow L-corner brackets on outer full bounding box
            const int minOuterSpan = std::min( outerBox.GetWidth(), outerBox.GetHeight() );
            const int armLen = std::clamp( minOuterSpan / 4, schIUScale.MilsToIU( 18 ), schIUScale.MilsToIU( 38 ) );
            m_gal->AdvanceDepth();
            m_gal->SetLineWidth( static_cast<float>( schIUScale.MilsToIU( 11.0 ) ) );
            m_gal->SetStrokeColor( bracketCol );
            triLine( VECTOR2D( oTL.x, oTL.y + armLen ), VECTOR2D( oTL ), VECTOR2D( oTL.x + armLen, oTL.y ) );
            triLine( VECTOR2D( oTR.x - armLen, oTR.y ), VECTOR2D( oTR ), VECTOR2D( oTR.x, oTR.y + armLen ) );
            triLine( VECTOR2D( oBL.x, oBL.y - armLen ), VECTOR2D( oBL ), VECTOR2D( oBL.x + armLen, oBL.y ) );
            triLine( VECTOR2D( oBR.x - armLen, oBR.y ), VECTOR2D( oBR ), VECTOR2D( oBR.x, oBR.y - armLen ) );

            // 3. Crisp amber-orange body selection frame (no obscuring fill inside)
            m_gal->AdvanceDepth();
            m_gal->SetLineWidth( static_cast<float>( schIUScale.MilsToIU( 9.5 ) ) );
            m_gal->SetStrokeColor( orangeCol );
            m_gal->DrawRectangle( iTL, iBR );

            // 4. Four tiny solid orange square handles on inner body corners
            const int h = ( innerBox.GetWidth() >= schIUScale.MilsToIU( 160 )
                            || innerBox.GetHeight() >= schIUScale.MilsToIU( 160 ) )
                                  ? schIUScale.MilsToIU( 10 )
                                  : schIUScale.MilsToIU( 7 );
            m_gal->AdvanceDepth();
            m_gal->SetIsFill( true );
            m_gal->SetIsStroke( false );
            m_gal->SetFillColor( orangeCol );
            for( const VECTOR2I& c : { iTL, iTR, iBR, iBL } )
            {
                m_gal->DrawRectangle( VECTOR2I( c.x - h, c.y - h ),
                                      VECTOR2I( c.x + h, c.y + h ) );
            }
        }
    }

    for( unsigned i = 0; i < tempPins.size(); ++i )
    {
        SCH_PIN* symbolPin = aSymbol->GetPin( originalPins[ i ] );
        SCH_PIN* tempPin = tempPins[ i ];

        if( !symbolPin )
            continue;

        symbolPin->ClearFlags();
        tempPin->ClearFlags( IS_DANGLING );             // Clear this temporary flag
        symbolPin->SetFlags( tempPin->GetFlags() );     // SELECTED, HIGHLIGHTED, BRIGHTENED,
                                                        // IS_SHOWN_AS_BITMAP
    }

    // Draw DNP and EXCLUDE from SIM markers.
    // These drawings are associated to the symbol body, so draw them only when the LAYER_DEVICE
    // is drawn (to avoid draw artifacts).
    if( DNP && aLayer == LAYER_DEVICE )
    {
        COLOR4D  marker_color = m_schSettings.GetLayerColor( LAYER_DNP_MARKER );
        BOX2I    bbox = aSymbol->GetBodyBoundingBox();
        BOX2I    pins = aSymbol->GetBodyAndPinsBoundingBox();
        VECTOR2D margins( std::max( bbox.GetX() - pins.GetX(), pins.GetEnd().x - bbox.GetEnd().x ),
                          std::max( bbox.GetY() - pins.GetY(), pins.GetEnd().y - bbox.GetEnd().y ) );
        int      strokeWidth = 3 * schIUScale.MilsToIU( DEFAULT_LINE_WIDTH_MILS );

        margins.x = std::max( margins.x * 0.6, margins.y * 0.3 );
        margins.y = std::max( margins.y * 0.6, margins.x * 0.3 );
        bbox.Inflate( KiROUND( margins.x ), KiROUND( margins.y ) );

        VECTOR2I pt1 = bbox.GetOrigin();
        VECTOR2I pt2 = bbox.GetEnd();

        GAL_SCOPED_ATTRS scopedAttrs( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
        m_gal->AdvanceDepth();
        m_gal->SetIsStroke( true );
        m_gal->SetIsFill( true );
        m_gal->SetStrokeColor( marker_color );
        m_gal->SetFillColor( marker_color );

        m_gal->DrawSegment( pt1, pt2, strokeWidth );
        std::swap( pt1.x, pt2.x );
        m_gal->DrawSegment( pt1, pt2, strokeWidth );
    }

    if( markExclusion && aLayer == LAYER_DEVICE )
    {
        COLOR4D marker_color = m_schSettings.GetLayerColor( LAYER_EXCLUDED_FROM_SIM );
        BOX2I bbox = aSymbol->GetBodyBoundingBox();
        int   strokeWidth = schIUScale.MilsToIU( ADVANCED_CFG::GetCfg().m_ExcludeFromSimulationLineWidth );

        bbox.Inflate( KiROUND( strokeWidth * 0.5 ) );

        GAL_SCOPED_ATTRS scopedAttrs( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
        m_gal->AdvanceDepth();
        m_gal->SetIsStroke( true );
        m_gal->SetIsFill( true );
        m_gal->SetStrokeColor( marker_color );
        m_gal->SetFillColor( marker_color );

        m_gal->DrawSegment( bbox.GetPosition(), VECTOR2D( bbox.GetEnd().x, bbox.GetY() ), strokeWidth );
        m_gal->DrawSegment( VECTOR2D( bbox.GetEnd().x, bbox.GetY() ), bbox.GetEnd(), strokeWidth );
        m_gal->DrawSegment( bbox.GetEnd(), VECTOR2D( bbox.GetX(), bbox.GetEnd().y ), strokeWidth );
        m_gal->DrawSegment( VECTOR2D( bbox.GetX(), bbox.GetEnd().y ), bbox.GetPosition(), strokeWidth );

        int offset = 2 * strokeWidth;
        VECTOR2D center = bbox.GetEnd() + VECTOR2D( offset + strokeWidth, -offset );
        VECTOR2D left = center + VECTOR2D( -offset, 0 );
        VECTOR2D right = center + VECTOR2D( offset, 0 );
        VECTOR2D top = center + VECTOR2D( 0, offset );
        VECTOR2D bottom = center + VECTOR2D( 0, -offset );

        m_gal->SetFillColor( marker_color.WithAlpha( 0.1 ) );
        m_gal->DrawCircle( center, offset );
        m_gal->AdvanceDepth();
        m_gal->SetFillColor( marker_color );
        m_gal->DrawCurve( left, top, bottom, right, 1 );
    }

    if( !drawingShadows && !m_schSettings.IsPrinting() && aLayer == LAYER_DEVICE
        && KIFONT::FONT::GetShowFootprintBadge() && !aSymbol->IsPower() && !DNP )
    {
        const SCH_FIELD* fpField = aSymbol->GetField( FIELD_T::FOOTPRINT );
        if( fpField && !fpField->IsVisible() && !fpField->GetText().IsEmpty() )
        {
            wxString fpText = fpField->GetShownText( sheetPath, true, 0, variantName ).Trim( true ).Trim( false );
            const int colonPos = fpText.Find( ':', true );
            if( colonPos != wxNOT_FOUND )
                fpText = fpText.Mid( static_cast<size_t>( colonPos ) + 1 );

            if( !fpText.IsEmpty() )
            {
                const wxString lower = fpText.Lower();
                wxString       badge;
                static constexpr const char* kChips[] = { "0201", "0402", "0603", "0805",
                                                          "1206", "1210", "1812", "2010", "2512" };
                for( const char* code : kChips )
                {
                    const wxString codeW( code );
                    const int      pos = lower.Find( codeW );
                    if( pos != wxNOT_FOUND )
                    {
                        const bool leftOk = ( pos == 0 || lower[pos - 1] == '_'
                                              || lower[pos - 1] == '-' || lower[pos - 1] == ' ' );
                        const size_t after = static_cast<size_t>( pos ) + codeW.length();
                        const bool rightOk = ( after == lower.length() || lower[after] == '_'
                                               || lower[after] == '-' || lower[after] == ' ' );
                        if( leftOk && rightOk )
                        {
                            badge = codeW;
                            break;
                        }
                    }
                }

                if( badge.IsEmpty() )
                {
                    if( lower.Find( wxS( "pinheader_" ) ) != wxNOT_FOUND )
                    {
                        const int ph = lower.Find( wxS( "pinheader_" ) );
                        const int xp = lower.Find( 'x', ph >= 0 ? ph : 0 );
                        if( xp != wxNOT_FOUND && xp > 0 && wxIsdigit( lower[xp - 1] ) )
                        {
                            wxString cols;
                            for( size_t k = static_cast<size_t>( xp ) + 1;
                                 k < lower.length() && wxIsdigit( lower[k] ); ++k )
                            {
                                cols += lower[k];
                            }
                            long n = 0;
                            if( !cols.IsEmpty() && cols.ToLong( &n ) && n > 0 )
                                badge = wxString::Format( wxS( "HDR-%c x%ld" ), lower[xp - 1], n );
                            if( !badge.IsEmpty() )
                                badge.Replace( wxS( " " ), wxEmptyString );
                        }
                        if( badge.IsEmpty() )
                            badge = wxS( "HDR" );
                    }
                    else if( lower.Find( wxS( "usb_c" ) ) != wxNOT_FOUND
                             || lower.Find( wxS( "type_c" ) ) != wxNOT_FOUND )
                    {
                        badge = wxS( "USB-C" );
                    }
                    else if( lower.StartsWith( wxS( "mountinghole_" ) ) )
                    {
                        wxString tail = fpText.Mid( 13 );
                        const int us = tail.Find( '_' );
                        if( us != wxNOT_FOUND )
                            tail = tail.Left( static_cast<size_t>( us ) );
                        tail.Replace( wxS( "mm" ), wxEmptyString );
                        tail.Replace( wxS( "MM" ), wxEmptyString );
                        badge = tail.IsEmpty() ? wxString( wxS( "MH" ) ) : ( wxS( "MH-" ) + tail );
                    }
                    else
                    {
                        badge = fpText;
                        if( badge.length() > 3 && badge[1] == '_'
                            && ( badge[0] == 'D' || badge[0] == 'R' || badge[0] == 'C' || badge[0] == 'L' ) )
                        {
                            badge = badge.Mid( 2 );
                        }
                        const int us = badge.Find( '_' );
                        if( us >= 3 )
                            badge = badge.Left( static_cast<size_t>( us ) );
                        if( badge.length() > 14 )
                            badge = badge.Left( 14 );
                    }
                }

                if( !badge.IsEmpty() )
                {
                    const wxString labelText = badge;
                    BOX2I          anchorBox = aSymbol->GetBodyBoundingBox();

                    if( const SCH_FIELD* refField = aSymbol->GetField( FIELD_T::REFERENCE ) )
                    {
                        if( refField->IsVisible() && !refField->GetText().IsEmpty() )
                            anchorBox.Merge( refField->GetBoundingBox() );
                    }
                    if( const SCH_FIELD* valField = aSymbol->GetField( FIELD_T::VALUE ) )
                    {
                        if( valField->IsVisible() && !valField->GetText().IsEmpty() )
                            anchorBox.Merge( valField->GetBoundingBox() );
                    }

                    bool hasBottomPin = false;
                    bool hasLeftPin   = false;
                    bool hasRightPin  = false;
                    const BOX2I bodyBox = aSymbol->GetBodyBoundingBox();
                    const int tol = schIUScale.mmToIU( 0.5 );
                    for( const SCH_PIN* pin : tempPins )
                    {
                        if( !pin )
                            continue;
                        const VECTOR2I ppos = pin->GetPosition();
                        if( ppos.y > bodyBox.GetBottom() + tol )
                            hasBottomPin = true;
                        if( ppos.x < bodyBox.GetLeft() - tol )
                            hasLeftPin = true;
                        if( ppos.x > bodyBox.GetRight() + tol )
                            hasRightPin = true;
                    }

                    const int badgeH = schIUScale.mmToIU( 0.68 );
                    VECTOR2I  badgePos;
                    TEXT_ATTRIBUTES attrs;
                    attrs.m_Size        = VECTOR2I( badgeH, badgeH );
                    attrs.m_StrokeWidth = schIUScale.mmToIU( 0.08 );
                    const wxString& badgeFontName = !m_schSettings.GetDefaultFont().IsEmpty()
                                                        ? m_schSettings.GetDefaultFont()
                                                        : KIFONT::FONT::GetPreferredDefaultFontName();
                    attrs.m_Font        = KIFONT::FONT::GetFont( badgeFontName, false, false );
                    attrs.m_Valign      = GR_TEXT_V_ALIGN_CENTER;

                    if( hasBottomPin && !hasLeftPin && !hasRightPin )
                    {
                        badgePos       = VECTOR2I( bodyBox.GetRight() + schIUScale.mmToIU( 1.45 ),
                                                   bodyBox.Centre().y + schIUScale.mmToIU( 2.85 ) );
                        attrs.m_Halign = GR_TEXT_H_ALIGN_LEFT;
                    }
                    else if( hasBottomPin )
                    {
                        badgePos       = VECTOR2I( bodyBox.GetRight() + schIUScale.mmToIU( 1.15 ),
                                                   bodyBox.GetBottom() + schIUScale.mmToIU( 1.35 ) );
                        attrs.m_Halign = GR_TEXT_H_ALIGN_LEFT;
                    }
                    else
                    {
                        badgePos       = VECTOR2I( bodyBox.Centre().x,
                                                   anchorBox.GetBottom() + schIUScale.mmToIU( 1.25 ) );
                        attrs.m_Halign = GR_TEXT_H_ALIGN_CENTER;
                    }

                    const COLOR4D badgeCol =
                        m_schSettings.GetLayerColor( LAYER_PINNUM ).WithAlpha( 0.52 );
                    GAL_SCOPED_ATTRS scopedBadge( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
                    m_gal->SetStrokeColor( badgeCol );
                    m_gal->SetFillColor( badgeCol );
                    strokeText( *m_gal, labelText, badgePos, attrs, KIFONT::METRICS::Default() );
                }
            }
        }
    }

    auto t2 = std::chrono::high_resolution_clock::now();

    if( std::chrono::duration_cast<std::chrono::microseconds>( t2 - t1 ).count() > 100 )
    {
        wxLogTrace( traceSchPainter, "SCH_PAINTER::draw symbol %s: %lld us", aSymbol->m_Uuid.AsString(),
                    std::chrono::duration_cast<std::chrono::microseconds>( t2 - t1 ).count() );
    }
}


void SCH_PAINTER::draw( const SCH_FIELD* aField, int aLayer, bool aDimmed )
{
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    if( drawingShadows && ( m_suppressChildTextShadow || !( aField->IsBrightened() || aField->IsSelected() ) ) )
        return;

    if( !isUnitAndConversionShown( aField ) )
        return;

    if( aField->IsPrivate() && !m_schSettings.m_IsSymbolEditor )
        return;

    // Must check layer as fields are sometimes drawn by their parent rather than directly
    // from the view.
    std::vector<int> layers = aField->ViewGetLayers();

    if( std::find( layers.begin(), layers.end(), aLayer ) == layers.end() )
        return;

    aLayer = aField->GetLayer();

    COLOR4D color = getRenderColor( aField, aLayer, drawingShadows, aDimmed );

    if( !( aField->IsVisible() || aField->IsForceVisible() ) )
    {
        bool force_show = m_schematic ? eeconfig()->m_Appearance.show_hidden_fields
                                      : m_schSettings.m_ShowHiddenFields;

        if( force_show )
            color = getRenderColor( aField, LAYER_HIDDEN, drawingShadows, aDimmed );
        else
            return;
    }

    // A zero-alpha color renders as an opaque artifact on some backends, so skip the glyphs.
    // The selection anchor and umbilical line below must still draw for a transparent field.
    bool transparentColor = !drawingShadows && color.a <= 0.0;

    SCH_SHEET_PATH* sheetPath = nullptr;
    wxString        variant;

    if( m_schematic )
    {
        sheetPath = &m_schematic->CurrentSheet();
        variant = m_schematic->GetCurrentVariant();
    }

    wxString shownText = aField->GetShownText( sheetPath, true, 0, variant );

    if( shownText.IsEmpty() )
        return;

    // Calculate the text orientation according to the parent orientation.
    EDA_ANGLE orient = aField->GetTextAngle();

    if( aField->GetParent() && aField->GetParent()->Type() == SCH_SYMBOL_T )
    {
        if( static_cast<SCH_SYMBOL*>( aField->GetParent() )->GetTransform().y1 )
        {
            // Rotate symbol 90 degrees.
            if( orient.IsHorizontal() )
                orient = ANGLE_VERTICAL;
            else
                orient = ANGLE_HORIZONTAL;
        }
    }

    /*
     * Calculate the text justification, according to the symbol orientation/mirror.
     * This is a bit complicated due to cumulative calculations:
     * - numerous cases (mirrored or not, rotation)
     * - the DrawGraphicText function recalculate also H and H justifications according to the
     *   text orientation.
     * - when symbol is mirrored, the text is not mirrored and justifications are complicated
     *   to calculate so the easier way is to use no justifications (centered text) and use
     *   GetBoundingBox to know the text coordinate considered as centered
     */
    BOX2I logicalBox = aField->GetLogicalBoundingBox();

    if( aField->GetParent() && aField->GetParent()->Type() == SCH_GLOBAL_LABEL_T )
    {
        SCH_GLOBALLABEL* label = static_cast<SCH_GLOBALLABEL*>( aField->GetParent() );
        logicalBox.Offset( label->GetSchematicTextOffset( &m_schSettings ) );
    }

    BOX2I bbox = logicalBox;

    if( m_schSettings.GetDrawBoundingBoxes() )
        drawItemBoundingBox( aField );

    TEXT_ATTRIBUTES attributes = aField->GetAttributes();
    if( aField->GetParent() && aField->GetParent()->Type() == SCH_SYMBOL_T
        && ( aField->GetId() == FIELD_T::REFERENCE || aField->GetId() == FIELD_T::VALUE )
        && !aField->IsBold() )
    {
        attributes.m_Bold = false;
    }
    attributes.m_StrokeWidth = KiROUND( getTextThickness( aField ) );

    m_gal->SetStrokeColor( color );
    m_gal->SetFillColor( color );
    m_gal->SetHoverColor( color );

    if( transparentColor )
    {
        // Skip glyph rendering; the anchor/umbilical drawing below still runs.
    }
    else if( drawingShadows && getFont( aField )->IsOutline() )
    {
        VECTOR2I textpos = logicalBox.Centre();

        attributes.m_Halign = GR_TEXT_H_ALIGN_CENTER;
        attributes.m_Valign = GR_TEXT_V_ALIGN_CENTER;
        attributes.m_Angle  = orient;

        BOX2I tightBox;
        bool  hasGlyphBox = false;
        if( auto* cache = aField->GetRenderCache( shownText, textpos, attributes ) )
        {
            for( const auto& g : *cache )
            {
                if( !g )
                    continue;
                const BOX2D gb = g->BoundingBox();
                if( gb.GetWidth() <= 0.0 && gb.GetHeight() <= 0.0 )
                    continue;
                const BOX2I gbi( VECTOR2I( KiROUND( gb.GetX() ), KiROUND( gb.GetY() ) ),
                                 VECTOR2I( KiROUND( gb.GetWidth() ), KiROUND( gb.GetHeight() ) ) );
                if( !hasGlyphBox )
                {
                    tightBox    = gbi;
                    hasGlyphBox = true;
                }
                else
                {
                    tightBox.Merge( gbi );
                }
            }
        }
        if( !hasGlyphBox )
            tightBox = logicalBox;

        tightBox.Inflate( schIUScale.mmToIU( 0.14 ), schIUScale.mmToIU( 0.12 ) );

        const COLOR4D sheetBg    = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
        const bool    isDark     = ( sheetBg.r * 0.299 + sheetBg.g * 0.587 + sheetBg.b * 0.114 ) < 0.35;
        const bool    brightOnly = aField->IsBrightened() && !aField->IsSelected();
        const COLOR4D borderCol  = brightOnly
                ? m_schSettings.GetLayerColor( LAYER_BRIGHTENED ).WithAlpha( 0.96 )
                : ( isDark ? COLOR4D( 0.98, 0.62, 0.18, 0.96 )
                           : COLOR4D( 0.95, 0.58, 0.08, 0.96 ) );
        const COLOR4D washCol    = brightOnly
                ? m_schSettings.GetLayerColor( LAYER_BRIGHTENED ).WithAlpha( isDark ? 0.16 : 0.12 )
                : COLOR4D( 0.35, 0.67, 0.96, isDark ? 0.14 : 0.11 );

        const VECTOR2I tl = tightBox.GetOrigin();
        const VECTOR2I br = tightBox.GetEnd();
        const VECTOR2I tr( br.x, tl.y );
        const VECTOR2I bl( tl.x, br.y );

        GAL_SCOPED_ATTRS scoped( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
        m_gal->SetIsFill( true );
        m_gal->SetIsStroke( false );
        m_gal->SetFillColor( washCol );
        m_gal->DrawRectangle( tl, br );
        m_gal->AdvanceDepth();
        m_gal->SetIsFill( false );
        m_gal->SetIsStroke( true );
        m_gal->SetStrokeColor( borderCol );
        m_gal->SetLineWidth( static_cast<float>( schIUScale.MilsToIU( 5.0 ) ) );
        m_gal->DrawRectangle( tl, br );
        m_gal->AdvanceDepth();
        m_gal->SetIsFill( true );
        m_gal->SetIsStroke( false );
        m_gal->SetFillColor( borderCol );
        const int h = schIUScale.MilsToIU( 5 );
        for( const VECTOR2I& c : { tl, tr, br, bl } )
            m_gal->DrawRectangle( VECTOR2I( c.x - h, c.y - h ), VECTOR2I( c.x + h, c.y + h ) );
    }
    else
    {
        VECTOR2I textpos = logicalBox.Centre();

        attributes.m_Halign = GR_TEXT_H_ALIGN_CENTER;
        attributes.m_Valign = GR_TEXT_V_ALIGN_CENTER;
        attributes.m_Angle = orient;

        if( drawingShadows )
            attributes.m_StrokeWidth += getShadowWidth( !aField->IsSelected() );

        if( aField->IsRollover() && !aField->IsMoving() )
        {
            // Highlight any urls found within the text
            m_gal->SetHoverColor( m_schSettings.GetLayerColor( LAYER_HOVERED ) );

            // Highlight the whole text if it has a link definition
            if( aField->HasHyperlink() )
            {
                attributes.m_Hover = true;
                attributes.m_Underlined = true;
            }
        }

        if( nonCached( aField ) && aField->RenderAsBitmap( m_gal->GetWorldScale() ) )
        {
            bitmapText( *m_gal, shownText, textpos, attributes );
            const_cast<SCH_FIELD*>( aField )->SetFlags( IS_SHOWN_AS_BITMAP );
        }
        else
        {
            std::vector<std::unique_ptr<KIFONT::GLYPH>>* cache = nullptr;

            if( !aField->IsRollover() )
                cache = aField->GetRenderCache( shownText, textpos, attributes );

            if( cache )
            {
                m_gal->SetLineWidth( attributes.m_StrokeWidth );
                m_gal->DrawGlyphs( *cache );
            }
            else
            {
                strokeText( *m_gal, shownText, textpos, attributes, aField->GetFontMetrics(),
                            aField->GetRolloverPos() );
            }

            const_cast<SCH_FIELD*>( aField )->ClearFlags( IS_SHOWN_AS_BITMAP );
        }
    }

    if( aField->GetParent() && aField->GetParent()->Type() == SCH_SYMBOL_T )
    {
        SCH_SYMBOL* parent = static_cast<SCH_SYMBOL*>( aField->GetParent() );
        bool rotated = !orient.IsHorizontal();

        VECTOR2D    pos;
        double      size = bbox.GetHeight() / 1.5;

        if( rotated )
        {
            pos = VECTOR2D( bbox.GetRight() - bbox.GetWidth() / 6.0,
                            bbox.GetBottom() + bbox.GetWidth() / 2.0 );
            size = bbox.GetWidth() / 1.5;
        }
        else
        {
            pos = VECTOR2D( bbox.GetLeft() - bbox.GetHeight() / 2.0,
                            bbox.GetBottom() - bbox.GetHeight() / 6.0 );
        }

        if( !transparentColor && parent->IsSymbolLikePowerLocalLabel()
                && aField->GetId() == FIELD_T::VALUE )
        {
            drawLocalPowerIcon( pos, size, rotated, color, drawingShadows, aField->IsBrightened() );
        }
    }

    // Draw anchor or umbilical line.  The umbilical line shows independent motion of a field
    // relative to its parent; suppress it when the parent is also moving (e.g. dragging the
    // whole label) or its endpoints would span the entire label, drawing a long stray line.
    SCH_ITEM* fieldParent = dynamic_cast<SCH_ITEM*>( aField->GetParent() );
    bool      parentMoving = fieldParent && fieldParent->IsMoving();

    if( aField->IsMoving() && !parentMoving && m_schematic )
    {
        VECTOR2I parentPos = aField->GetParentPosition();

        m_gal->SetLineWidth( m_schSettings.GetOutlineWidth() );
        m_gal->SetStrokeColor( getRenderColor( aField, LAYER_SCHEMATIC_ANCHOR, drawingShadows ) );
        m_gal->DrawLine( aField->GetPosition(), parentPos );
    }
    else if( aField->IsSelected() && !parentMoving )
    {
        drawAnchor( aField->GetPosition(), drawingShadows );
    }
}


void SCH_PAINTER::draw( const SCH_GLOBALLABEL* aLabel, int aLayer, bool aDimmed )
{
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    bool drawingDangling = aLayer == LAYER_DANGLING;

    if( !drawingShadows || eeconfig()->m_Selection.draw_selected_children )
    {
        for( const SCH_FIELD& field : aLabel->GetFields() )
            draw( &field, aLayer, false );
    }

    if( isFieldsLayer( aLayer ) )
        return;

    if( drawingShadows && !( aLabel->IsBrightened() || aLabel->IsSelected() ) )
        return;

    COLOR4D color = getRenderColor( aLabel, LAYER_GLOBLABEL, drawingShadows, aDimmed, true );

    if( drawingDangling )
    {
        if( aLabel->IsDangling() )
        {
            drawDanglingIndicator( aLabel->GetTextPos(), color,
                                   schIUScale.MilsToIU( DANGLING_SYMBOL_SIZE / 2 ), true,
                                   drawingShadows, aLabel->IsBrightened() );
        }

        return;
    }

    // Skip the flag shape when transparent, but still delegate to the SCH_TEXT draw so it can
    // clear any stale hover URL on the now-hidden label.
    bool transparentColor = !drawingShadows && color.a <= 0.0;

    if( !transparentColor )
    {
        std::vector<VECTOR2I> pts;
        std::deque<VECTOR2D> pts2;

        aLabel->CreateGraphicShape( &m_schSettings, pts, aLabel->GetTextPos() );

        for( const VECTOR2I& p : pts )
            pts2.emplace_back( VECTOR2D( p.x, p.y ) );

        m_gal->SetIsStroke( true );
        m_gal->SetLineWidth( getLineWidth( aLabel, drawingShadows ) );
        m_gal->SetStrokeColor( color );

        if( drawingShadows )
        {
            m_gal->SetIsFill( eeconfig()->m_Selection.fill_shapes );
            m_gal->SetFillColor( color );
            m_gal->DrawPolygon( pts2 );
        }
        else
        {
            m_gal->SetIsFill( false );
            m_gal->DrawPolyline( pts2 );
        }
    }

    draw( static_cast<const SCH_TEXT*>( aLabel ), aLayer, false );
}


void SCH_PAINTER::draw( const SCH_LABEL* aLabel, int aLayer, bool aDimmed )
{
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    bool drawingDangling = aLayer == LAYER_DANGLING;

    if( !drawingShadows || eeconfig()->m_Selection.draw_selected_children )
    {
        for( const SCH_FIELD& field : aLabel->GetFields() )
            draw( &field, aLayer, false );
    }

    if( isFieldsLayer( aLayer ) )
        return;

    if( drawingShadows && !( aLabel->IsBrightened() || aLabel->IsSelected() ) )
        return;

    COLOR4D color = getRenderColor( aLabel, LAYER_HIERLABEL, drawingShadows, aDimmed, true );

    if( drawingDangling )
    {
        if( aLabel->IsDangling() )
        {
            drawDanglingIndicator( aLabel->GetTextPos(), color,
                                   schIUScale.MilsToIU( DANGLING_SYMBOL_SIZE / 2 ), true,
                                   drawingShadows, aLabel->IsBrightened() );
        }

        return;
    }

    // Transparency is handled by the delegated SCH_TEXT draw, which also keeps the anchor visible
    // for a selected local label.
    draw( static_cast<const SCH_TEXT*>( aLabel ), aLayer, false );
}


void SCH_PAINTER::draw( const SCH_HIERLABEL* aLabel, int aLayer, bool aDimmed )
{
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    bool drawingDangling = aLayer == LAYER_DANGLING;

    if( !( drawingShadows || drawingDangling ) || eeconfig()->m_Selection.draw_selected_children )
    {
        for( const SCH_FIELD& field : aLabel->GetFields() )
            draw( &field, aLayer, false );
    }

    if( isFieldsLayer( aLayer ) )
        return;

    if( drawingShadows && !( aLabel->IsBrightened() || aLabel->IsSelected() ) )
        return;

    COLOR4D color = getRenderColor( aLabel, LAYER_HIERLABEL, drawingShadows, aDimmed, true );

    if( drawingDangling )
    {
        if( aLabel->IsDangling() )
        {
            drawDanglingIndicator( aLabel->GetTextPos(), color,
                                   schIUScale.MilsToIU( DANGLING_SYMBOL_SIZE / 2 ), true,
                                   drawingShadows, aLabel->IsBrightened() );
        }

        return;
    }

    // Skip the flag shape when transparent, but still delegate to the SCH_TEXT draw so it can
    // clear any stale hover URL on the now-hidden label.
    bool transparentColor = !drawingShadows && color.a <= 0.0;

    if( !transparentColor )
    {
        std::vector<VECTOR2I> i_pts;
        std::deque<VECTOR2D>  d_pts;

        aLabel->CreateGraphicShape( &m_schSettings, i_pts, (VECTOR2I)aLabel->GetTextPos() );

        for( const VECTOR2I& i_pt : i_pts )
            d_pts.emplace_back( VECTOR2D( i_pt.x, i_pt.y ) );

        m_gal->SetIsFill( true );
        m_gal->SetFillColor( m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND ) );
        m_gal->SetIsStroke( true );
        m_gal->SetLineWidth( getLineWidth( aLabel, drawingShadows ) );
        m_gal->SetStrokeColor( color );
        m_gal->DrawPolyline( d_pts );
    }

    draw( static_cast<const SCH_TEXT*>( aLabel ), aLayer, aDimmed );
}


void SCH_PAINTER::draw( const SCH_DIRECTIVE_LABEL* aLabel, int aLayer, bool aDimmed )
{
    if( !eeconfig()->m_Appearance.show_directive_labels && !aLabel->IsSelected() )
        return;

    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    auto isDiffPairDirective = []( const SCH_DIRECTIVE_LABEL* lbl ) -> bool
    {
        for( const SCH_FIELD& f : lbl->GetFields() )
        {
            const wxString up = f.GetText().Upper();
            if( up.IsEmpty() )
                continue;
            if( up.Contains( wxS( "DIFF" ) ) || up.Contains( wxS( "USB" ) )
                || up.Contains( wxS( "ETH" ) ) || up.Contains( wxS( "HDMI" ) )
                || up.Contains( wxS( "PCIE" ) ) || up.Contains( wxS( "LVDS" ) )
                || up.Contains( wxS( "MIPI" ) ) || up.Contains( wxS( "CAN" ) )
                || up.Contains( wxS( "SWD" ) ) || up.Contains( wxS( "90" ) )
                || up.Contains( wxS( "100" ) ) || up.Contains( wxS( "85" ) )
                || up.Contains( wxS( "120" ) ) || up.Contains( wxString::FromUTF8( "Ω" ) ) )
            {
                return true;
            }
        }
        return false;
    };

    const bool isDiffPair = isDiffPairDirective( aLabel );

    if( !isDiffPair && ( !drawingShadows || eeconfig()->m_Selection.draw_selected_children ) )
    {
        for( const SCH_FIELD& field : aLabel->GetFields() )
            draw( &field, aLayer, false );
    }

    if( isFieldsLayer( aLayer ) )
        return;

    if( drawingShadows && !( aLabel->IsBrightened() || aLabel->IsSelected() ) )
        return;

    COLOR4D color = getRenderColor( aLabel, LAYER_NETCLASS_REFS, drawingShadows, aDimmed, true );

    if( aLayer == LAYER_DANGLING )
    {
        if( aLabel->IsDangling() && !isDiffPair )
        {
            drawDanglingIndicator( aLabel->GetTextPos(), color,
                                   schIUScale.MilsToIU( DANGLING_SYMBOL_SIZE / 2 ), true,
                                   drawingShadows, aLabel->IsBrightened() );
        }

        return;
    }

    if( !drawingShadows && color.a <= 0.0 )
        return;

    if( isDiffPair )
    {
        // Clean, no-box AD-inspired floating red differential pair emblem (flared double-wave
        // with delicate soft drop shadow, hairline diagonal leader, and tiny wire anchor dot).
        // Zero opaque background box -> never covers net label text on dense 100 mil wires.
        const VECTOR2I pos = aLabel->GetPosition();
        const COLOR4D  schBg = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
        const bool     darkBg = ( 0.299 * schBg.r + 0.587 * schBg.g + 0.114 * schBg.b ) < 0.45;

        const COLOR4D mainRed = drawingShadows
                                        ? color
                                        : ( darkBg ? COLOR4D( 1.00, 0.34, 0.32, 1.0 )
                                                   : COLOR4D( 0.88, 0.12, 0.12, 1.0 ) );
        const COLOR4D leaderCol = drawingShadows
                                          ? color
                                          : ( darkBg ? COLOR4D( 0.96, 0.42, 0.40, 0.78 )
                                                     : COLOR4D( 0.86, 0.18, 0.18, 0.72 ) );
        const COLOR4D shadowCol = darkBg ? COLOR4D( 0.04, 0.04, 0.06, 0.55 )
                                         : COLOR4D( 0.62, 0.46, 0.46, 0.36 );

        // 4-quadrant offset via SPIN_STYLE (default RIGHT = Up-Right NE, matching AD)
        const SPIN_STYLE spin = aLabel->GetSpinStyle();
        double sx = 1.0;  // +1 right, -1 left
        double sy = -1.0; // -1 up, +1 down (screen Y grows downward)
        if( spin == SPIN_STYLE::RIGHT )       { sx =  1.0; sy = -1.0; } // NE (default)
        else if( spin == SPIN_STYLE::UP )     { sx = -1.0; sy = -1.0; } // NW
        else if( spin == SPIN_STYLE::BOTTOM ) { sx =  1.0; sy =  1.0; } // SE
        else if( spin == SPIN_STYLE::LEFT )   { sx = -1.0; sy =  1.0; } // SW

        auto ptMm = [&]( double dxMm, double dyMm ) -> VECTOR2D
        {
            return VECTOR2D( pos.x + schIUScale.mmToIU( dxMm ), pos.y + schIUScale.mmToIU( dyMm ) );
        };

        // Emblem geometry (compact ~2.05 mm wide x 0.90 mm tall, floating cleanly past wire end)
        const double gapX   = 0.48;
        const double midY   = 0.72 * sy;
        const double leadL  = 0.34;
        const double slopeX = 0.28;
        const double flatL  = 0.56;
        const double innerY = 0.14; // half-separation of outer horizontal leads
        const double bulgeY = 0.42; // half-height of central flared diamond eye

        // Compute horizontal coordinates starting from near-side xStart outward by sx
        const double xA = sx * gapX;
        const double xB = xA + sx * leadL;
        const double xC = xB + sx * slopeX;
        const double xD = xC + sx * flatL;
        const double xE = xD + sx * slopeX;
        const double xF = xE + sx * leadL;

        auto makeWave = [&]( double signY, double offX, double offY ) -> std::deque<VECTOR2D>
        {
            return {
                ptMm( xA + offX, midY + signY * innerY + offY ),
                ptMm( xB + offX, midY + signY * innerY + offY ),
                ptMm( xC + offX, midY + signY * bulgeY + offY ),
                ptMm( xD + offX, midY + signY * bulgeY + offY ),
                ptMm( xE + offX, midY + signY * innerY + offY ),
                ptMm( xF + offX, midY + signY * innerY + offY )
            };
        };

        const float waveW = static_cast<float>( schIUScale.mmToIU( 0.165 ) )
                            + ( drawingShadows ? getShadowWidth( aLabel->IsBrightened() ) : 0.0f );

        // 1. Hairline diagonal leader from wire anchor (0, 0) to near-end of differential emblem
        m_gal->SetIsFill( false );
        m_gal->SetIsStroke( true );
        m_gal->SetStrokeColor( leaderCol );
        m_gal->SetLineWidth( static_cast<float>( schIUScale.mmToIU( 0.075 ) ) );
        m_gal->DrawLine( ptMm( 0.0, 0.0 ), ptMm( xA, midY - innerY * sy ) );
        m_gal->DrawLine( ptMm( 0.0, 0.0 ), ptMm( xA, midY + innerY * sy ) );

        // Subtle crisp wire anchor dot
        m_gal->SetIsFill( true );
        m_gal->SetIsStroke( false );
        m_gal->SetFillColor( mainRed );
        m_gal->DrawCircle( ptMm( 0.0, 0.0 ), schIUScale.mmToIU( 0.13 ) );

        // 2. Delicate drop shadow beneath the two flared red traces (with AdvanceDepth for OpenGL!)
        if( !drawingShadows && !m_schSettings.IsPrinting() )
        {
            const double shX = 0.10;
            const double shY = 0.12;
            m_gal->SetIsFill( false );
            m_gal->SetIsStroke( true );
            m_gal->SetStrokeColor( shadowCol );
            m_gal->SetLineWidth( static_cast<float>( schIUScale.mmToIU( 0.18 ) ) );
            m_gal->DrawPolyline( makeWave( -1.0, shX, shY ) );
            m_gal->DrawPolyline( makeWave(  1.0, shX, shY ) );
            m_gal->AdvanceDepth();
        }

        // 3. Vivid crimson flared differential pair double-wave foreground
        m_gal->SetIsFill( false );
        m_gal->SetIsStroke( true );
        m_gal->SetStrokeColor( mainRed );
        m_gal->SetLineWidth( waveW );
        m_gal->DrawPolyline( makeWave( -1.0, 0.0, 0.0 ) );
        m_gal->DrawPolyline( makeWave(  1.0, 0.0, 0.0 ) );

        // Subtle signature Lixteen precision touch: crisp tiny dot centered inside the flared eye
        if( !drawingShadows )
        {
            const double eyeCx = 0.5 * ( xC + xD );
            m_gal->AdvanceDepth();
            m_gal->SetIsFill( true );
            m_gal->SetIsStroke( false );
            m_gal->SetFillColor( mainRed.WithAlpha( 0.78 ) );
            m_gal->DrawCircle( ptMm( eyeCx, midY ), schIUScale.mmToIU( 0.095 ) );
        }
        return;
    }

    std::vector<VECTOR2I> pts;
    std::deque<VECTOR2D> pts2;

    aLabel->CreateGraphicShape( &m_schSettings, pts, aLabel->GetTextPos() );

    for( const VECTOR2I& p : pts )
        pts2.emplace_back( VECTOR2D( p.x, p.y ) );

    m_gal->SetIsFill( false );
    m_gal->SetFillColor( color );
    m_gal->SetIsStroke( true );
    m_gal->SetLineWidth( getLineWidth( aLabel, drawingShadows ) );
    m_gal->SetStrokeColor( color );

    if( aLabel->GetShape() == LABEL_FLAG_SHAPE::F_DOT )
    {
        m_gal->DrawLine( pts2[0], pts2[1] );
        m_gal->SetIsFill( true );
        m_gal->DrawCircle( pts2[2], ( pts2[2] - pts2[1] ).EuclideanNorm() );
    }
    else if( aLabel->GetShape() == LABEL_FLAG_SHAPE::F_ROUND )
    {
        m_gal->DrawLine( pts2[0], pts2[1] );
        m_gal->DrawCircle( pts2[2], ( pts2[2] - pts2[1] ).EuclideanNorm() );
    }
    else
    {
        m_gal->DrawPolyline( pts2 );
    }
}


void SCH_PAINTER::draw( const SCH_SHEET* aSheet, int aLayer )
{
    SCH_SHEET_PATH* sheetPath = nullptr;
    wxString        variant;
    bool            DNP = false;

    if( m_schematic )
    {
        sheetPath = &m_schematic->CurrentSheet();
        variant = m_schematic->GetCurrentVariant();
        DNP = aSheet->GetDNP( sheetPath, variant );
    }

    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;
    bool markExclusion = eeconfig()->m_Appearance.mark_sim_exclusions
                            && aSheet->GetExcludedFromSim( sheetPath, variant );

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    if( !drawingShadows || eeconfig()->m_Selection.draw_selected_children )
    {
        for( const SCH_FIELD& field : aSheet->GetFields() )
            draw( &field, aLayer, DNP );

        for( SCH_SHEET_PIN* sheetPin : aSheet->GetPins() )
            draw( static_cast<SCH_HIERLABEL*>( sheetPin ), aLayer, DNP );
    }

    if( isFieldsLayer( aLayer ) )
        return;

    VECTOR2D pos  = aSheet->GetPosition();
    VECTOR2D size = aSheet->GetSize();

    // Lixteen Compact Stacked xN Repeat Module Block rendering (Mode 1)
    lixteen::sch::RepeatModuleSpec modSpec;
    if( lixteen::sch_mod::ReadRepeatModuleSpec( aSheet, modSpec ) )
    {
        const COLOR4D canvasBg = m_schSettings.GetLayerColor( LAYER_SCHEMATIC_BACKGROUND );
        const bool    isDark   = canvasBg.GetBrightness() < 0.45;

        int      missingCnt = 0;
        wxString missingSum;
        if( const SCH_FIELD* fMiss = aSheet->GetField( wxString::FromUTF8( lixteen::sch::kFieldMissingCount ) ) )
        {
            long mv = 0;
            if( fMiss->GetText().ToLong( &mv ) )
                missingCnt = static_cast<int>( mv );
        }
        if( const SCH_FIELD* fSum = aSheet->GetField( wxString::FromUTF8( lixteen::sch::kFieldMissingSummary ) ) )
            missingSum = fSum->GetText();

        const COLOR4D normalAccent = isDark ? COLOR4D( 0.22, 0.74, 0.97, 1.0 )
                                            : COLOR4D( 0.06, 0.46, 0.43, 1.0 );
        const COLOR4D alertAccent  = isDark ? COLOR4D( 0.97, 0.44, 0.44, 1.0 )
                                            : COLOR4D( 0.86, 0.15, 0.15, 1.0 );
        const COLOR4D amberPill    = isDark ? COLOR4D( 0.96, 0.62, 0.04, 1.0 )
                                            : COLOR4D( 0.85, 0.47, 0.02, 1.0 );
        const COLOR4D okGreen      = isDark ? COLOR4D( 0.29, 0.87, 0.50, 1.0 )
                                            : COLOR4D( 0.09, 0.56, 0.27, 1.0 );
        const COLOR4D accent       = ( missingCnt > 0 ) ? alertAccent : normalAccent;
        const COLOR4D inkMain      = isDark ? COLOR4D( 0.92, 0.95, 0.98, 1.0 )
                                            : COLOR4D( 0.12, 0.15, 0.19, 1.0 );
        const COLOR4D inkMuted     = isDark ? COLOR4D( 0.60, 0.66, 0.74, 1.0 )
                                            : COLOR4D( 0.42, 0.45, 0.50, 1.0 );

        const double stack1 = schIUScale.mmToIU( 1.05 );
        const double stack2 = schIUScale.mmToIU( 2.10 );

        if( aLayer == LAYER_SHEET_BACKGROUND && !m_schSettings.PrintBlackAndWhiteReq() )
        {
            GAL_SCOPED_ATTRS scopedBg( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );

            // Layered stacked shadow cards behind main block to indicate xN multiplicity
            if( modSpec.repeat_count >= 2 )
            {
                m_gal->SetIsFill( true );
                m_gal->SetIsStroke( true );
                m_gal->SetLineWidth( schIUScale.mmToIU( 0.14 ) );

                if( modSpec.repeat_count >= 3 )
                {
                    m_gal->SetFillColor( accent.WithAlpha( isDark ? 0.08 : 0.05 ) );
                    m_gal->SetStrokeColor( accent.WithAlpha( 0.35 ) );
                    m_gal->DrawRectangle( pos + VECTOR2D( stack2, -stack2 ),
                                          pos + size + VECTOR2D( stack2, -stack2 ) );
                }
                m_gal->SetFillColor( accent.WithAlpha( isDark ? 0.11 : 0.07 ) );
                m_gal->SetStrokeColor( accent.WithAlpha( 0.55 ) );
                m_gal->DrawRectangle( pos + VECTOR2D( stack1, -stack1 ),
                                      pos + size + VECTOR2D( stack1, -stack1 ) );
            }

            // Main card fill
            m_gal->SetIsFill( true );
            m_gal->SetIsStroke( false );
            m_gal->SetFillColor( accent.WithAlpha( isDark ? 0.12 : 0.06 ) );
            m_gal->DrawRectangle( pos, pos + size );

            // Subtle header strip fill
            const double hdrH = std::min( size.y * 0.28, static_cast<double>( schIUScale.mmToIU( 5.0 ) ) );
            m_gal->SetFillColor( accent.WithAlpha( isDark ? 0.22 : 0.13 ) );
            m_gal->DrawRectangle( pos, VECTOR2D( pos.x + size.x, pos.y + hdrH ) );
        }

        if( aLayer == LAYER_SHEET || aLayer == LAYER_SELECTION_SHADOWS )
        {
            GAL_SCOPED_ATTRS scopedCard( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );

            if( drawingShadows )
            {
                const COLOR4D selCol( 0.96, 0.62, 0.04, 0.95 );
                m_gal->SetIsFill( false );
                m_gal->SetIsStroke( true );
                m_gal->SetStrokeColor( selCol );
                m_gal->SetLineWidth( schIUScale.mmToIU( 0.36 ) );
                m_gal->DrawRectangle( pos, pos + size );
            }
            else
            {
                const double hdrH = std::min( size.y * 0.28, static_cast<double>( schIUScale.mmToIU( 5.0 ) ) );

                // Crisp main card frame + header divider
                m_gal->SetIsFill( false );
                m_gal->SetIsStroke( true );
                m_gal->SetStrokeColor( m_schSettings.PrintBlackAndWhiteReq() ? COLOR4D::BLACK : accent );
                m_gal->SetLineWidth( schIUScale.mmToIU( missingCnt > 0 ? 0.36 : 0.26 ) );
                m_gal->DrawRectangle( pos, pos + size );

                m_gal->SetLineWidth( schIUScale.mmToIU( 0.14 ) );
                m_gal->SetStrokeColor( accent.WithAlpha( 0.45 ) );
                m_gal->DrawLine( VECTOR2D( pos.x, pos.y + hdrH ),
                                 VECTOR2D( pos.x + size.x, pos.y + hdrH ) );

                // Top-right bold amber xN multiplier pill
                const double pillW = std::min( size.x * 0.34, static_cast<double>( schIUScale.mmToIU( 11.5 ) ) );
                const double pillH = hdrH * 0.72;
                const double pillPad = schIUScale.mmToIU( 1.0 );
                const VECTOR2D pillTL( pos.x + size.x - pillW - pillPad,
                                       pos.y + ( hdrH - pillH ) * 0.5 );
                const VECTOR2D pillBR( pillTL.x + pillW, pillTL.y + pillH );
                m_gal->SetIsFill( true );
                m_gal->SetIsStroke( false );
                m_gal->SetFillColor( amberPill );
                m_gal->DrawRectangle( pillTL, pillBR );

                const wxString& fontName = !m_schSettings.GetDefaultFont().IsEmpty()
                                                   ? m_schSettings.GetDefaultFont()
                                                   : KIFONT::FONT::GetPreferredDefaultFontName();
                KIFONT::FONT* boldFont = KIFONT::FONT::GetFont( fontName, true, false );
                KIFONT::FONT* regFont  = KIFONT::FONT::GetFont( fontName, false, false );

                auto drawCardText = [&]( const wxString& aTxt, const VECTOR2D& aPt, double aMmH,
                                         const COLOR4D& aCol, KIFONT::FONT* aFont,
                                         decltype( TEXT_ATTRIBUTES::m_Halign ) aHAlign )
                {
                    const int hIU = schIUScale.mmToIU( aMmH );
                    TEXT_ATTRIBUTES attrs;
                    attrs.m_Size        = VECTOR2I( hIU, hIU );
                    attrs.m_StrokeWidth = schIUScale.mmToIU( aMmH * 0.12 );
                    attrs.m_Font        = aFont;
                    attrs.m_Halign      = aHAlign;
                    attrs.m_Valign      = GR_TEXT_V_ALIGN_CENTER;
                    m_gal->SetStrokeColor( aCol );
                    m_gal->SetFillColor( aCol );
                    strokeText( *m_gal, aTxt, aPt, attrs, KIFONT::METRICS::Default() );
                };

                // Header left: module title
                const wxString modTitle = wxString::FromUTF8( "❖ " + modSpec.module_name );
                drawCardText( modTitle,
                              VECTOR2D( pos.x + schIUScale.mmToIU( 1.6 ), pos.y + hdrH * 0.52 ),
                              1.65, inkMain, boldFont, GR_TEXT_H_ALIGN_LEFT );

                // Header right pill: xN badge
                const wxString multTxt = wxString::Format( wxString::FromUTF8( "×%d 路" ), modSpec.repeat_count );
                drawCardText( multTxt,
                              VECTOR2D( ( pillTL.x + pillBR.x ) * 0.5, ( pillTL.y + pillBR.y ) * 0.52 ),
                              1.45, COLOR4D::WHITE, boldFont, GR_TEXT_H_ALIGN_CENTER );

                // Body summary lines centered cleanly in body area
                const double bodyTop = pos.y + hdrH;
                const double bodyH   = std::max( 1.0, size.y - hdrH );
                const double cx      = pos.x + size.x * 0.5;
                const int    endCh   = modSpec.start_index + modSpec.repeat_count - 1;
                const int    totPts  = std::max( 0, modSpec.parts_per_channel ) * modSpec.repeat_count;

                const wxString line1 = wxString::Format(
                        wxString::FromUTF8( "CH%d~CH%d · 共 %d 器件" ),
                        modSpec.start_index, endCh, totPts );
                drawCardText( line1, VECTOR2D( cx, bodyTop + bodyH * 0.30 ),
                              1.45, inkMain, boldFont, GR_TEXT_H_ALIGN_CENTER );

                const wxString line2 = ( missingCnt > 0 )
                                               ? ( wxString::FromUTF8( "⚠ " ) + ( missingSum.IsEmpty()
                                                           ? wxString::Format( wxString::FromUTF8( "漏连 %d 处" ), missingCnt )
                                                           : missingSum ) )
                                               : wxString::FromUTF8( "✓ 全路闭环" );
                drawCardText( line2, VECTOR2D( cx, bodyTop + bodyH * 0.56 ),
                              1.25, missingCnt > 0 ? alertAccent : okGreen, boldFont, GR_TEXT_H_ALIGN_CENTER );

                drawCardText( wxString::FromUTF8( "双击进入内部电路" ),
                              VECTOR2D( cx, bodyTop + bodyH * 0.80 ),
                              1.05, inkMuted, regFont, GR_TEXT_H_ALIGN_CENTER );
            }
        }

        return;
    }

    if( aLayer == LAYER_SHEET_BACKGROUND )
    {
        // Do not fill the shape in B&W print mode, to avoid to visible items
        // inside the shape
        if( !m_schSettings.PrintBlackAndWhiteReq() )
        {
            COLOR4D backgroundColor = aSheet->GetBackgroundColor();

            if( m_schSettings.m_OverrideItemColors || backgroundColor == COLOR4D::UNSPECIFIED )
                backgroundColor = m_schSettings.GetLayerColor( LAYER_SHEET_BACKGROUND );

            // Only draw the background if it has a visible alpha value
            if( backgroundColor.a > 0.0 )
            {
                m_gal->SetFillColor( getRenderColor( aSheet, LAYER_SHEET_BACKGROUND, false ) );
                m_gal->SetIsFill( true );
                m_gal->SetIsStroke( false );

                m_gal->DrawRectangle( pos, pos + size );
            }
        }
    }

    if( aLayer == LAYER_SHEET || aLayer == LAYER_SELECTION_SHADOWS )
    {
        m_gal->SetStrokeColor( getRenderColor( aSheet, LAYER_SHEET, drawingShadows, DNP ) );
        m_gal->SetIsStroke( true );
        m_gal->SetLineWidth( getLineWidth( aSheet, drawingShadows ) );
        m_gal->SetIsFill( false );

        m_gal->DrawRectangle( pos, pos + size );
    }

    if( DNP && aLayer == LAYER_SHEET )
    {
        int      layer = LAYER_DNP_MARKER;
        BOX2I    bbox = aSheet->GetBodyBoundingBox();
        BOX2I    pins = aSheet->GetBoundingBox();
        VECTOR2D margins( std::max( bbox.GetX() - pins.GetX(), pins.GetEnd().x - bbox.GetEnd().x ),
                          std::max( bbox.GetY() - pins.GetY(), pins.GetEnd().y - bbox.GetEnd().y ) );
        int      strokeWidth = 3 * schIUScale.MilsToIU( DEFAULT_LINE_WIDTH_MILS );

        margins.x = std::max( margins.x * 0.6, margins.y * 0.3 );
        margins.y = std::max( margins.y * 0.6, margins.x * 0.3 );
        bbox.Inflate( KiROUND( margins.x ), KiROUND( margins.y ) );

        VECTOR2I pt1 = bbox.GetOrigin();
        VECTOR2I pt2 = bbox.GetEnd();

        GAL_SCOPED_ATTRS scopedAttrs( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
        m_gal->AdvanceDepth();
        m_gal->SetIsStroke( true );
        m_gal->SetIsFill( true );
        m_gal->SetStrokeColor( m_schSettings.GetLayerColor( layer ) );
        m_gal->SetFillColor( m_schSettings.GetLayerColor( layer ) );

        m_gal->DrawSegment( pt1, pt2, strokeWidth );
        std::swap( pt1.x, pt2.x );
        m_gal->DrawSegment( pt1, pt2, strokeWidth );
    }

    if( markExclusion )
    {
        int   layer = LAYER_EXCLUDED_FROM_SIM;
        BOX2I bbox = aSheet->GetBodyBoundingBox();
        int   strokeWidth = schIUScale.MilsToIU( ADVANCED_CFG::GetCfg().m_ExcludeFromSimulationLineWidth );

        bbox.Inflate( KiROUND( strokeWidth * 0.5 ) );

        GAL_SCOPED_ATTRS scopedAttrs( *m_gal, GAL_SCOPED_ATTRS::ALL_ATTRS );
        m_gal->AdvanceDepth();
        m_gal->SetIsStroke( true );
        m_gal->SetIsFill( true );
        m_gal->SetStrokeColor( m_schSettings.GetLayerColor( layer ).WithAlpha( 0.5 ) );
        m_gal->SetFillColor( m_schSettings.GetLayerColor( layer ).WithAlpha( 0.5 ) );

        m_gal->DrawSegment( bbox.GetPosition(), VECTOR2D( bbox.GetEnd().x, bbox.GetY() ), strokeWidth );
        m_gal->DrawSegment( VECTOR2D( bbox.GetEnd().x, bbox.GetY() ), bbox.GetEnd(), strokeWidth );
        m_gal->DrawSegment( bbox.GetEnd(), VECTOR2D( bbox.GetX(), bbox.GetEnd().y ), strokeWidth );
        m_gal->DrawSegment( VECTOR2D( bbox.GetX(), bbox.GetEnd().y ), bbox.GetPosition(), strokeWidth );

        int offset = 2 * strokeWidth;
        VECTOR2D center = bbox.GetEnd() + VECTOR2D( offset + strokeWidth, -offset );
        VECTOR2D left = center + VECTOR2D( -offset, 0 );
        VECTOR2D right = center + VECTOR2D( offset, 0 );
        VECTOR2D top = center + VECTOR2D( 0, offset );
        VECTOR2D bottom = center + VECTOR2D( 0, -offset );

        m_gal->SetFillColor( m_schSettings.GetLayerColor( layer ).WithAlpha( 0.1 ) );
        m_gal->DrawCircle( center, offset );
        m_gal->AdvanceDepth();
        m_gal->SetFillColor( m_schSettings.GetLayerColor( layer ).WithAlpha( 0.5 ) );
        m_gal->DrawCurve( left, top, bottom, right, 1 );
    }
}


void SCH_PAINTER::draw( const SCH_NO_CONNECT* aNC, int aLayer )
{
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    if( drawingShadows && !( aNC->IsBrightened() || aNC->IsSelected() ) )
        return;

    m_gal->SetIsStroke( true );
    m_gal->SetLineWidth( getLineWidth( aNC, drawingShadows ) );
    m_gal->SetStrokeColor( getRenderColor( aNC, LAYER_NOCONNECT, drawingShadows ) );
    m_gal->SetIsFill( false );

    VECTOR2D p = aNC->GetPosition();
    int      delta = schIUScale.mmToIU( 0.42 );

    m_gal->DrawLine( p + VECTOR2D( -delta, -delta ), p + VECTOR2D( delta, delta ) );
    m_gal->DrawLine( p + VECTOR2D( -delta, delta ), p + VECTOR2D( delta, -delta ) );
}


void SCH_PAINTER::draw( const SCH_BUS_ENTRY_BASE *aEntry, int aLayer )
{
    SCH_LAYER_ID layer = aEntry->Type() == SCH_BUS_WIRE_ENTRY_T ? LAYER_WIRE : LAYER_BUS;
    SCH_LINE     line( VECTOR2I(), layer );
    bool         drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;
    bool         drawingNetColorHighlights = aLayer == LAYER_NET_COLOR_HIGHLIGHT;
    bool         drawingDangling = aLayer == LAYER_DANGLING;
    bool         drawingWires = aLayer == LAYER_WIRE;
    bool         drawingBusses = aLayer == LAYER_BUS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    bool highlightNetclassColors = false;
    EESCHEMA_SETTINGS* eeschemaCfg = eeconfig();

    if( eeschemaCfg )
    {
        highlightNetclassColors = eeschemaCfg->m_Selection.highlight_netclass_colors;
    }

    if( !highlightNetclassColors && drawingNetColorHighlights )
        return;

    if( m_schSettings.m_OverrideItemColors && drawingNetColorHighlights )
        return;

    if( drawingShadows && !( aEntry->IsBrightened() || aEntry->IsSelected() ) )
        return;

    if( aEntry->IsSelected() )
    {
        line.SetSelected();

        // Never show unselected endpoints on bus entries
        line.SetFlags( STARTPOINT | ENDPOINT );
    }
    else if( aEntry->IsBrightened() )
    {
        line.SetBrightened();
    }

    line.SetStartPoint( aEntry->GetPosition() );
    line.SetEndPoint( aEntry->GetEnd() );
    line.SetStroke( aEntry->GetStroke() );
    line.SetLineWidth( KiROUND( getLineWidth( aEntry, false ) ) );

    COLOR4D color = getRenderColor( aEntry, LAYER_WIRE, drawingShadows );

    if( aEntry->Type() == SCH_BUS_BUS_ENTRY_T )
        color = getRenderColor( aEntry, LAYER_BUS, drawingShadows );

    if( highlightNetclassColors )
    {
        // Force default color for nets we are going to highlight
        if( drawingWires )
            color = m_schSettings.GetLayerColor( LAYER_WIRE );
        else if( drawingBusses )
            color = m_schSettings.GetLayerColor( LAYER_BUS );
    }

    if( drawingNetColorHighlights )
    {
        // Don't draw highlights for default-colored nets
        if( ( aEntry->Type() == SCH_BUS_WIRE_ENTRY_T
              && color == m_schSettings.GetLayerColor( LAYER_WIRE ) )
            || ( aEntry->Type() == SCH_BUS_BUS_ENTRY_T
                 && color == m_schSettings.GetLayerColor( LAYER_BUS ) ) )
        {
            return;
        }
    }

    if( drawingDangling )
    {
        m_gal->SetIsFill( false );
        m_gal->SetIsStroke( true );
        m_gal->SetStrokeColor( color.Brightened( 0.3 ) );
        m_gal->SetLineWidth( m_schSettings.GetDanglingIndicatorThickness() );

        if( aEntry->IsStartDangling() )
        {
            m_gal->DrawCircle( aEntry->GetPosition(),
                               aEntry->GetPenWidth() + KiROUND( TARGET_BUSENTRY_RADIUS / 2.0 ) );
        }

        if( aEntry->IsEndDangling() )
        {
            m_gal->DrawCircle( aEntry->GetEnd(),
                               aEntry->GetPenWidth() + KiROUND( TARGET_BUSENTRY_RADIUS / 2.0 ) );
        }
    }
    else
    {
        line.SetLineColor( color );
        line.SetLineStyle( aEntry->GetEffectiveLineStyle() );

        draw( &line, aLayer );
    }
}


void SCH_PAINTER::draw( const SCH_BITMAP* aBitmap, int aLayer )
{
    auto t1 = std::chrono::high_resolution_clock::now();
    m_gal->Save();
    m_gal->Translate( aBitmap->GetPosition() );

    const REFERENCE_IMAGE& refImage = aBitmap->GetReferenceImage();

    // When the image scale factor is not 1.0, we need to modify the actual as the image scale
    // factor is similar to a local zoom
    const double img_scale = refImage.GetImageScale();

    if( img_scale != 1.0 )
        m_gal->Scale( VECTOR2D( img_scale, img_scale ) );

    if( aLayer == LAYER_DRAW_BITMAPS )
    {
        m_gal->DrawBitmap( refImage.GetImage() );
    }

    if( aLayer == LAYER_SELECTION_SHADOWS )
    {
        if( aBitmap->IsSelected() || aBitmap->IsBrightened() )
        {
            const COLOR4D color = getRenderColor( aBitmap, LAYER_DRAW_BITMAPS, true );
            m_gal->SetIsStroke( true );
            m_gal->SetStrokeColor( color );
            m_gal->SetLineWidth ( getShadowWidth( aBitmap->IsBrightened() ) );
            m_gal->SetIsFill( false );

            // Draws a bounding box.
            VECTOR2D bm_size( refImage.GetSize() );

            // bm_size is the actual image size in UI.
            // but m_canvas scale was previously set to img_scale
            // so recalculate size relative to this image size.
            bm_size.x /= img_scale;
            bm_size.y /= img_scale;
            const VECTOR2D origin( -bm_size.x / 2.0, -bm_size.y / 2.0 );
            const VECTOR2D end = origin + bm_size;

            m_gal->DrawRectangle( origin, end );
        }
    }

    m_gal->Restore();
    auto t2 = std::chrono::high_resolution_clock::now();

    if( std::chrono::duration_cast<std::chrono::microseconds>( t2 - t1 ).count() > 100 )
    {
        wxLogTrace( traceSchPainter, "SCH_PAINTER::draw bitmap %s: %lld us", aBitmap->m_Uuid.AsString(),
                    std::chrono::duration_cast<std::chrono::microseconds>( t2 - t1 ).count() );
    }
}


void SCH_PAINTER::draw( const SCH_MARKER* aMarker, int aLayer )
{
    bool drawingShadows = aLayer == LAYER_SELECTION_SHADOWS;

    if( m_schSettings.IsPrinting() && drawingShadows )
        return;

    if( drawingShadows && !( aMarker->IsBrightened() || aMarker->IsSelected() ) )
        return;

    COLOR4D color = getRenderColor( aMarker, aMarker->GetColorLayer(), drawingShadows );

    m_gal->Save();
    m_gal->Translate( aMarker->GetPosition() );
    m_gal->SetIsFill( !drawingShadows );
    m_gal->SetFillColor( color );
    m_gal->SetIsStroke( drawingShadows );
    m_gal->SetLineWidth( getLineWidth( aMarker, drawingShadows ) );
    m_gal->SetStrokeColor( color );

    SHAPE_LINE_CHAIN polygon;
    aMarker->ShapeToPolygon( polygon );

    m_gal->DrawPolygon( polygon );
    m_gal->Restore();
}


void SCH_PAINTER::draw( const SCH_GROUP* aGroup, int aLayer )
{
    const bool drawingShadows = false;

    if( aLayer == LAYER_SCHEMATIC_ANCHOR )
    {
        if( aGroup->IsSelected() && !( aGroup->GetParent() && aGroup->GetParent()->IsSelected() ) )
        {
            // Selected on our own; draw enclosing box
        }
        else if( aGroup->IsEntered() )
        {
            // Entered group; draw enclosing box
        }
        else
        {
            // Neither selected nor entered; draw nothing at the group level (ie: only draw
            // its members)
            return;
        }

        const COLOR4D color = getRenderColor( aGroup, LAYER_SCHEMATIC_ANCHOR, drawingShadows );

        m_gal->SetStrokeColor( color );
        m_gal->SetLineWidth( m_schSettings.GetOutlineWidth() * 2.0f );

        BOX2I    bbox = aGroup->GetBoundingBox();
        VECTOR2I topLeft = bbox.GetPosition();
        VECTOR2I width = VECTOR2I( bbox.GetWidth(), 0 );
        VECTOR2I height = VECTOR2I( 0, bbox.GetHeight() );

        m_gal->DrawLine( topLeft, topLeft + width );
        m_gal->DrawLine( topLeft + width, topLeft + width + height );
        m_gal->DrawLine( topLeft + width + height, topLeft + height );
        m_gal->DrawLine( topLeft + height, topLeft );

        wxString name = aGroup->GetName();

        if( name.IsEmpty() )
            return;

        int ptSize = 12;
        int scaledSize = abs( KiROUND( m_gal->GetScreenWorldMatrix().GetScale().x * ptSize ) );
        int unscaledSize = schIUScale.MilsToIU( ptSize );

        // Scale by zoom a bit, but not too much
        int      textSize = ( scaledSize + ( unscaledSize * 2 ) ) / 3;
        VECTOR2I textOffset = KiROUND( width.x / 2.0, -textSize * 0.5 );
        VECTOR2I titleHeight = KiROUND( 0.0, textSize * 2.0 );

        if( PrintableCharCount( name ) * textSize < bbox.GetWidth() )
        {
            m_gal->DrawLine( topLeft, topLeft - titleHeight );
            m_gal->DrawLine( topLeft - titleHeight, topLeft + width - titleHeight );
            m_gal->DrawLine( topLeft + width - titleHeight, topLeft + width );

            TEXT_ATTRIBUTES attrs;
            attrs.m_Italic = true;
            attrs.m_Halign = GR_TEXT_H_ALIGN_CENTER;
            attrs.m_Valign = GR_TEXT_V_ALIGN_BOTTOM;
            attrs.m_Size = VECTOR2I( textSize, textSize );
            attrs.m_StrokeWidth = GetPenSizeForNormal( textSize );

            KIFONT::FONT::GetFont()->Draw( m_gal, aGroup->GetName(), topLeft + textOffset, attrs,
                                           aGroup->GetFontMetrics() );
        }
    }
}


void SCH_PAINTER::drawLine( const VECTOR2I& aStartPoint, const VECTOR2I& aEndPoint,
                            LINE_STYLE aLineStyle, bool aDrawDirectLine, int aWidth )
{
    if( aDrawDirectLine )
    {
        m_gal->DrawLine( aStartPoint, aEndPoint );
    }
    else
    {
        SHAPE_SEGMENT segment( aStartPoint, aEndPoint );

        STROKE_PARAMS::Stroke( &segment, aLineStyle, KiROUND( aWidth ), &m_schSettings,
                               [&]( const VECTOR2I& start, const VECTOR2I& end )
                               {
                                   if( start == end )
                                       m_gal->DrawLine( start + 1, end );
                                   else
                                       m_gal->DrawLine( start, end );
                               } );
    }
}

}; // namespace KIGFX
