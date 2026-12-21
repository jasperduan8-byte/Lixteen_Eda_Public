/*
 * This program source code file is part of KICAD, a free EDA CAD application.
 *
 * Copyright (C) 2021 Ola Rinta-Koski <gitlab@rinta-koski.net>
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

#include <algorithm>
#include <cmath>
#include <limits>
#include <harfbuzz/hb.h>
#include <harfbuzz/hb-ft.h>
#include <bezier_curves.h>
#include <geometry/shape_poly_set.h>
#include <font/fontconfig.h>
#include <font/outline_font.h>
#include <gal/graphics_abstraction_layer.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_TABLES_H
#include FT_GLYPH_H
#include FT_BBOX_H
#include <trigo.h>
#include <core/utf8.h>

using namespace KIFONT;


FT_Library OUTLINE_FONT::m_freeType = nullptr;
std::mutex OUTLINE_FONT::m_freeTypeMutex;

OUTLINE_FONT::OUTLINE_FONT() :
        m_face(NULL),
        m_faceSize( 16 ),
        m_fakeBold( false ),
        m_fakeItal( false ),
        m_forDrawingSheet( false ),
        m_bmpGlyphCache( std::make_unique<std::array<std::atomic<std::uint8_t>, 65536>>() )
{
    for( auto& slot : *m_bmpGlyphCache )
        slot.store( 0, std::memory_order_relaxed );

    std::lock_guard<std::mutex> guard( m_freeTypeMutex );

    if( !m_freeType )
        FT_Init_FreeType( &m_freeType );
}


OUTLINE_FONT::EMBEDDING_PERMISSION OUTLINE_FONT::GetEmbeddingPermission() const
{
    TT_OS2* os2 = reinterpret_cast<TT_OS2*>( FT_Get_Sfnt_Table( m_face, FT_SFNT_OS2 ) );

    // If this table isn't present, we can't assume anything
    if( !os2 )
        return EMBEDDING_PERMISSION::RESTRICTED;

    // We don't support bitmap fonts, so this disables embedding
    if( os2->fsType & FT_FSTYPE_BITMAP_EMBEDDING_ONLY )
        return EMBEDDING_PERMISSION::RESTRICTED;

    // Per the OpenType spec, only bits 0-3 of fsType define the embedding license.
    // Bits 8-9 (no-subsetting, bitmap-only) are independent modifiers and must be
    // masked off before checking the embedding permission level.
    // See: http://freetype.org/freetype2/docs/reference/ft2-information_retrieval.html
    FT_UShort embeddingBits = os2->fsType & 0x000F;

    // This allows the font to be exported from KiCad
    if( embeddingBits == FT_FSTYPE_INSTALLABLE_EMBEDDING )
        return EMBEDDING_PERMISSION::INSTALLABLE;

    // This allows us to use the font in KiCad but not export
    if( embeddingBits & FT_FSTYPE_EDITABLE_EMBEDDING )
        return EMBEDDING_PERMISSION::EDITABLE;

    // This is not actually supported by KiCad ATM(2024)
    if( embeddingBits & FT_FSTYPE_PREVIEW_AND_PRINT_EMBEDDING )
        return EMBEDDING_PERMISSION::PRINT_PREVIEW_ONLY;

    // Anything else that is not explicitly enabled we treat as restricted.
    return EMBEDDING_PERMISSION::RESTRICTED;
}


OUTLINE_FONT* OUTLINE_FONT::LoadFont( const wxString& aFontName, bool aBold, bool aItalic,
                                      const std::vector<wxString>* aEmbeddedFiles,
                                      bool aForDrawingSheet )
{
    std::unique_ptr<OUTLINE_FONT> font = std::make_unique<OUTLINE_FONT>();

    wxString fontFile;
    int      faceIndex = 0;
    using fc = fontconfig::FONTCONFIG;


    fc::FF_RESULT retval = fc::FF_RESULT::FF_ERROR;

    // On CAD canvases (schematic/PCB/symbol), use Medium (500) weight for non-bold
    // Resource Han Rounded CN so horizontal bars stay crisp & unbroken even when zoomed out
    // to full-sheet FPGA bank views, while keeping Bold (700) distinct for titles/emphasis.
    if( !aBold && aFontName.IsSameAs( wxS( "Resource Han Rounded CN" ), false ) )
    {
        wxString medFile;
        int      medIdx = 0;
        const fc::FF_RESULT medRes = Fontconfig()->FindFont(
                wxS( "Resource Han Rounded CN Medium" ), medFile, medIdx, false, aItalic,
                aEmbeddedFiles );
        const bool isMediumFile = medFile.Lower().Contains( wxS( "medium" ) );
        if( isMediumFile
            && ( medRes == fc::FF_RESULT::FF_OK || medRes == fc::FF_RESULT::FF_MISSING_ITAL
                 || medRes == fc::FF_RESULT::FF_SUBSTITUTE ) )
        {
            fontFile  = medFile;
            faceIndex = medIdx;
            retval    = ( medRes == fc::FF_RESULT::FF_MISSING_ITAL ) ? fc::FF_RESULT::FF_MISSING_ITAL
                                                                     : fc::FF_RESULT::FF_OK;
        }
    }

    if( retval == fc::FF_RESULT::FF_ERROR )
    {
        retval = Fontconfig()->FindFont( aFontName, fontFile, faceIndex, aBold, aItalic,
                                         aEmbeddedFiles );
    }

    if( retval == fc::FF_RESULT::FF_ERROR )
        return nullptr;

    if( retval == fc::FF_RESULT::FF_MISSING_BOLD || retval == fc::FF_RESULT::FF_MISSING_BOLD_ITAL )
        font->SetFakeBold();

    if( retval == fc::FF_RESULT::FF_MISSING_ITAL || retval == fc::FF_RESULT::FF_MISSING_BOLD_ITAL )
        font->SetFakeItal();

    if( font->loadFace( fontFile, faceIndex ) != 0 )
        return nullptr;

    font->m_fontName = aFontName;       // Keep asked-for name, even if we substituted.
    font->m_fontFileName = fontFile;
    font->m_forDrawingSheet = aForDrawingSheet;

    return font.release();
}


FT_Error OUTLINE_FONT::loadFace( const wxString& aFontFileName, int aFaceIndex )
{
    std::lock_guard<std::mutex> guard( m_freeTypeMutex );

    FT_Error e = FT_New_Face( m_freeType, aFontFileName.mb_str( wxConvUTF8 ), aFaceIndex, &m_face );

    if( !e )
    {
        SelectCharmap( m_face );
        // params:
        // m_face = handle to face object
        // 0 = char width in 1/64th of points ( 0 = same as char height )
        // faceSize() = char height in 1/64th of points
        // GLYPH_RESOLUTION = horizontal device resolution (1152dpi, 16x default)
        // 0 = vertical device resolution ( 0 = same as horizontal )
        FT_Set_Char_Size( m_face, 0, faceSize(), GLYPH_RESOLUTION, 0 );
    }

    if( m_bmpGlyphCache )
    {
        for( auto& slot : *m_bmpGlyphCache )
            slot.store( 0, std::memory_order_relaxed );
    }

    return e;
}


void OUTLINE_FONT::SelectCharmap( FT_Face aFace )
{
    // A normal text font carries a Unicode charmap that maps the Basic Latin block directly.
    // Keep it when present.
    if( FT_Select_Charmap( aFace, FT_ENCODING_UNICODE ) == 0 )
    {
        // Some legacy "symbol" fonts expose a Unicode charmap that only mirrors their private-use
        // (U+F000..U+F0FF) glyph layout, leaving ASCII unmapped. Probe a few common characters to
        // tell a usable Unicode charmap apart from such a font.
        static const FT_ULong probes[] = { 'A', 'a', '0', ' ' };

        for( FT_ULong codepoint : probes )
        {
            if( FT_Get_Char_Index( aFace, codepoint ) != 0 )
                return;
        }
    }

    // No Unicode charmap can resolve ASCII. If the font carries a Microsoft Symbol charmap,
    // select it so HarfBuzz applies its U+F000 offset remapping and the glyphs become reachable.
    if( FT_Select_Charmap( aFace, FT_ENCODING_MS_SYMBOL ) == 0 )
        return;

    // Otherwise fall back to the Unicode charmap (e.g. a CJK-only font with no Basic Latin).
    FT_Select_Charmap( aFace, FT_ENCODING_UNICODE );
}


double OUTLINE_FONT::GetInterline( double aGlyphHeight, const METRICS& aFontMetrics ) const
{
    // The em-relative interline pitch already sets the line spacing; scaling it again by the face
    // height / units_per_EM ratio double-counts and inflates spacing for non-default fonts
    return aFontMetrics.GetInterline( aGlyphHeight );
}


static bool contourIsFilled( const CONTOUR& c )
{
    switch( c.m_Orientation )
    {
    case FT_ORIENTATION_TRUETYPE:   return c.m_Winding == 1;
    case FT_ORIENTATION_POSTSCRIPT: return c.m_Winding == -1;
    default:                        return false;
    }
}


static bool contourIsHole( const CONTOUR& c )
{
    return !contourIsFilled( c );
}


BOX2I OUTLINE_FONT::getBoundingBox( const std::vector<std::unique_ptr<GLYPH>>& aGlyphs ) const
{
    int minX = INT_MAX;
    int minY = INT_MAX;
    int maxX = INT_MIN;
    int maxY = INT_MIN;

    for( const std::unique_ptr<KIFONT::GLYPH>& glyph : aGlyphs )
    {
        BOX2D bbox = glyph->BoundingBox();
        bbox.Normalize();

        if( minX > bbox.GetX() )
            minX = bbox.GetX();

        if( minY > bbox.GetY() )
            minY = bbox.GetY();

        if( maxX < bbox.GetRight() )
            maxX = bbox.GetRight();

        if( maxY < bbox.GetBottom() )
            maxY = bbox.GetBottom();
    }

    BOX2I ret;
    ret.SetOrigin( minX, minY );
    ret.SetEnd( maxX, maxY );
    return ret;
}


void OUTLINE_FONT::GetLinesAsGlyphs( std::vector<std::unique_ptr<GLYPH>>* aGlyphs,
                                     const wxString& aText, const VECTOR2I& aPosition,
                                     const TEXT_ATTRIBUTES& aAttrs,
                                     const METRICS& aFontMetrics ) const
{
    wxArrayString         strings;
    std::vector<VECTOR2I> positions;
    std::vector<VECTOR2I> extents;
    TEXT_STYLE_FLAGS      textStyle = 0;

    if( aAttrs.m_Italic )
        textStyle |= TEXT_STYLE::ITALIC;

    getLinePositions( aText, aPosition, strings, positions, extents, aAttrs, aFontMetrics );

    for( size_t i = 0; i < strings.GetCount(); i++ )
    {
        (void) drawMarkup( nullptr, aGlyphs, strings.Item( i ), positions[i], aAttrs.m_Size,
                           aAttrs.m_Angle, aAttrs.m_Mirrored, aPosition, textStyle, aFontMetrics );
    }
}


bool OUTLINE_FONT::HasCharGlyph( wxUniChar aChar ) const
{
    const FT_ULong cp = static_cast<FT_ULong>( aChar.GetValue() );
    if( cp <= 0x20 || cp == 0x7F )
        return true;

    if( cp < 65536 && m_bmpGlyphCache )
    {
        const std::uint8_t cached = ( *m_bmpGlyphCache )[cp].load( std::memory_order_relaxed );
        if( cached != 0 )
            return cached == 1;
    }

    bool present = true;
    {
        std::lock_guard<std::mutex> guard( m_freeTypeMutex );
        present = !m_face || ( FT_Get_Char_Index( m_face, cp ) != 0 );
    }

    if( cp < 65536 && m_bmpGlyphCache )
    {
        ( *m_bmpGlyphCache )[cp].store( present ? 1 : 2, std::memory_order_relaxed );
    }

    return present;
}


const OUTLINE_FONT* OUTLINE_FONT::GetFallbackOutlineFont() const
{
    const wxString cjkName = FONT::GetCjkFallbackFontName();
    if( !cjkName.IsEmpty() && m_fontName != cjkName )
    {
        if( const FONT* fb = FONT::GetFont( cjkName, IsBold(), IsItalic(), nullptr, m_forDrawingSheet ) )
        {
            if( const OUTLINE_FONT* ofb = dynamic_cast<const OUTLINE_FONT*>( fb ) )
            {
                if( ofb != this && ofb->GetFace() )
                    return ofb;
            }
        }
    }

    if( m_fontName != wxS( "Microsoft YaHei" ) )
    {
        if( const FONT* fb = FONT::GetFont( wxS( "Microsoft YaHei" ), IsBold(), IsItalic(),
                                            nullptr, m_forDrawingSheet ) )
        {
            if( const OUTLINE_FONT* ofb = dynamic_cast<const OUTLINE_FONT*>( fb ) )
            {
                if( ofb != this && ofb->GetFace() )
                    return ofb;
            }
        }
    }

    return nullptr;
}


VECTOR2I OUTLINE_FONT::GetTextAsGlyphs( BOX2I* aBBox, std::vector<std::unique_ptr<GLYPH>>* aGlyphs,
                                        const wxString& aText, const VECTOR2I& aSize,
                                        const VECTOR2I& aPosition, const EDA_ANGLE& aAngle,
                                        bool aMirror, const VECTOR2I& aOrigin,
                                        TEXT_STYLE_FLAGS aTextStyle ) const
{
    // HarfBuzz needs further processing to split tab-delimited text into text runs,
    // and Lixteen M6.1 splits out missing-glyph runs (e.g. CJK/engineering units) to CJK fallback.

    constexpr double TAB_WIDTH = 4 * 0.6;

    VECTOR2I            position = aPosition;
    wxString            textRun;
    bool                runUsesFallback = false;
    const OUTLINE_FONT* fallbackFont    = nullptr;
    bool                queriedFallback = false;

    auto flushRun = [&]()
    {
        if( textRun.IsEmpty() )
            return;

        if( runUsesFallback && fallbackFont )
        {
            position = fallbackFont->getTextAsGlyphs( aBBox, aGlyphs, textRun, aSize, position,
                                                      aAngle, aMirror, aOrigin, aTextStyle );
        }
        else
        {
            position = getTextAsGlyphs( aBBox, aGlyphs, textRun, aSize, position, aAngle, aMirror,
                                        aOrigin, aTextStyle );
        }

        textRun.clear();
    };

    if( aBBox )
    {
        aBBox->SetOrigin( aPosition );
        aBBox->SetEnd( aPosition );
    }

    for( wxUniChar c : aText )
    {
        // Handle tabs as locked to the nearest 4th column (in space-widths).
        if( c == '\t' )
        {
            flushRun();
            runUsesFallback = false;

            int tabWidth = KiROUND( aSize.x * TAB_WIDTH );
            int currentIntrusion = ( position.x - aOrigin.x ) % tabWidth;

            position.x += tabWidth - currentIntrusion;
            continue;
        }

        bool useFallback = false;
        if( !HasCharGlyph( c ) )
        {
            if( !queriedFallback )
            {
                fallbackFont    = GetFallbackOutlineFont();
                queriedFallback = true;
            }
            if( fallbackFont && fallbackFont->HasCharGlyph( c ) )
                useFallback = true;
        }

        if( !textRun.IsEmpty() && useFallback != runUsesFallback )
            flushRun();

        runUsesFallback = useFallback;
        textRun += c;
    }

    flushRun();

    return position;
}


VECTOR2I OUTLINE_FONT::getTextAsGlyphs( BOX2I* aBBox, std::vector<std::unique_ptr<GLYPH>>* aGlyphs,
                                        const wxString& aText, const VECTOR2I& aSize,
                                        const VECTOR2I& aPosition, const EDA_ANGLE& aAngle,
                                        bool aMirror, const VECTOR2I& aOrigin,
                                        TEXT_STYLE_FLAGS aTextStyle ) const
{
    std::lock_guard<std::mutex> guard( m_freeTypeMutex );

    return getTextAsGlyphsUnlocked( aBBox, aGlyphs, aText, aSize, aPosition, aAngle, aMirror,
                                    aOrigin, aTextStyle );
}


struct HARFBUZZ_CACHE_KEY {
    FT_Face     face;
    std::string text;
    int         scaler;

    bool operator==(const HARFBUZZ_CACHE_KEY& rhs ) const
    {
        return face == rhs.face
                && scaler == rhs.scaler
                && text == rhs.text;
    }
};


struct HARFBUZZ_CACHE_ENTRY
{
    std::vector<hb_glyph_info_t>     m_GlyphInfo;
    std::vector<hb_glyph_position_t> m_GlyphPositions;
    bool                             m_Initialized = false;
};


namespace std
{
    template <>
    struct hash<HARFBUZZ_CACHE_KEY>
    {
        std::size_t operator()( const HARFBUZZ_CACHE_KEY& k ) const
        {
            return hash_val( k.face, k.scaler, k.text );
        }
    };
}


static const HARFBUZZ_CACHE_ENTRY& getHarfbuzzShape( FT_Face aFace, const wxString& aText,
                                                     int aScaler )
{
    static std::unordered_map<HARFBUZZ_CACHE_KEY, HARFBUZZ_CACHE_ENTRY> s_harfbuzzCache;
    if( s_harfbuzzCache.size() > 16384 )
        s_harfbuzzCache.clear();

    std::string textUtf8 = UTF8( aText );
    HARFBUZZ_CACHE_KEY key = { aFace, textUtf8, aScaler };

    HARFBUZZ_CACHE_ENTRY& entry = s_harfbuzzCache[key];

    if( !entry.m_Initialized )
    {
        hb_buffer_t* buf = hb_buffer_create();
        hb_buffer_add_utf8( buf, textUtf8.c_str(), -1, 0, -1 );
        hb_buffer_guess_segment_properties( buf );  // guess direction, script, and language based on
                                                    // contents

        hb_font_t* referencedFont = hb_ft_font_create_referenced( aFace );

        hb_shape( referencedFont, buf, nullptr, 0 );

        unsigned int         glyphCount;
        hb_glyph_info_t*     glyphInfo = hb_buffer_get_glyph_infos( buf, &glyphCount );
        hb_glyph_position_t* glyphPos = hb_buffer_get_glyph_positions( buf, &glyphCount );

        entry.m_GlyphInfo.assign( glyphInfo, glyphInfo + glyphCount );
        entry.m_GlyphPositions.assign( glyphPos, glyphPos + glyphCount );
        entry.m_Initialized = true;

        hb_buffer_destroy( buf );
        hb_font_destroy( referencedFont );
    }

    return entry;
}


struct CANONICAL_GLYPH_KEY {
    FT_Face        face;
    hb_codepoint_t codepoint;
    bool           forDrawingSheet;
    bool           fakeItalic;
    bool           fakeBold;
    bool           supersub;

    bool operator==( const CANONICAL_GLYPH_KEY& rhs ) const
    {
        return face == rhs.face
                && codepoint == rhs.codepoint
                && forDrawingSheet == rhs.forDrawingSheet
                && fakeItalic == rhs.fakeItalic
                && fakeBold == rhs.fakeBold
                && supersub == rhs.supersub;
    }
};


struct CANONICAL_GLYPH_DATA
{
    std::vector<CONTOUR>              m_Contours;
    std::vector<int>                  m_OutlineContourIdx;
    // (contourIdx, parentOutlinePos in m_OutlineContourIdx; -1 if orphan contour promoted to outline)
    std::vector<std::pair<int, int>>  m_HoleContourParents;
    // Flat canonical triangles in unscaled/unrotated FreeType font units (3 * numTris vertices)
    std::vector<VECTOR2D>             m_TriVerts;
    bool                              m_Initialized = false;
};


namespace std
{
    template <>
    struct hash<CANONICAL_GLYPH_KEY>
    {
        std::size_t operator()( const CANONICAL_GLYPH_KEY& k ) const
        {
            return hash_val( k.face, k.codepoint, k.forDrawingSheet, k.fakeItalic, k.fakeBold,
                             k.supersub );
        }
    };
}


// Must be called with OUTLINE_FONT::m_freeTypeMutex held!
static const CANONICAL_GLYPH_DATA& getCanonicalGlyphUnlocked(
        FT_Face aFace, hb_codepoint_t aCodepoint, double aScaler, double aHbAdvance,
        bool aForDrawingSheet, bool aFakeItal, bool aFakeBold, bool aSupersub )
{
    static std::unordered_map<CANONICAL_GLYPH_KEY, CANONICAL_GLYPH_DATA> s_canonicalGlyphCache;
    if( s_canonicalGlyphCache.size() > 8192 )
        s_canonicalGlyphCache.clear();

    const CANONICAL_GLYPH_KEY key = { aFace, aCodepoint, aForDrawingSheet, aFakeItal, aFakeBold,
                                      aSupersub };
    CANONICAL_GLYPH_DATA& entry = s_canonicalGlyphCache[key];

    if( entry.m_Initialized )
        return entry;

    if( aFakeItal )
    {
        FT_Matrix matrix;
        const float angle = (float)( -M_PI * 12.0f ) / 180.0f;
        matrix.xx = (FT_Fixed) ( cos( angle ) * 0x10000L );
        matrix.xy = (FT_Fixed) ( -sin( angle ) * 0x10000L );
        matrix.yx = (FT_Fixed) ( 0 * 0x10000L );
        matrix.yy = (FT_Fixed) ( 1 * 0x10000L );

        FT_Set_Transform( aFace, &matrix, nullptr );
    }
    else
    {
        FT_Set_Transform( aFace, nullptr, nullptr );
    }

    FT_Load_Glyph( aFace, aCodepoint, FT_LOAD_NO_BITMAP );

    if( aFakeBold )
        FT_Outline_Embolden( &aFace->glyph->outline, 1 << 6 );

    OUTLINE_DECOMPOSER decomposer( aFace->glyph->outline );

    if( !decomposer.OutlineToSegments( &entry.m_Contours ) )
    {
        BOX2D tofuBox( { aScaler * 0.03, 0.0 },
                       { aHbAdvance - aScaler * 0.02, aScaler * 0.72 } );

        entry.m_Contours.clear();

        CONTOUR outline;
        outline.m_Winding = 1;
        outline.m_Orientation = FT_ORIENTATION_TRUETYPE;
        outline.m_Points.push_back( tofuBox.GetPosition() );
        outline.m_Points.push_back( { tofuBox.GetSize().x, tofuBox.GetPosition().y } );
        outline.m_Points.push_back( tofuBox.GetSize() );
        outline.m_Points.push_back( { tofuBox.GetPosition().x, tofuBox.GetSize().y } );
        entry.m_Contours.push_back( std::move( outline ) );

        CONTOUR hole;
        tofuBox.Move( { aScaler * 0.06, aScaler * 0.06 } );
        tofuBox.SetSize( { tofuBox.GetWidth() - aScaler * 0.06,
                           tofuBox.GetHeight() - aScaler * 0.06 } );
        hole.m_Winding = 1;
        hole.m_Orientation = FT_ORIENTATION_NONE;
        hole.m_Points.push_back( tofuBox.GetPosition() );
        hole.m_Points.push_back( { tofuBox.GetSize().x, tofuBox.GetPosition().y } );
        hole.m_Points.push_back( tofuBox.GetSize() );
        hole.m_Points.push_back( { tofuBox.GetPosition().x, tofuBox.GetSize().y } );
        entry.m_Contours.push_back( std::move( hole ) );
    }

    // Build canonical polygon ONCE in 1000x scaled integer font units so hole-parent matching and
    // polygon triangulation are computed exactly once per character across ALL sizes/angles/mirrors.
    constexpr double kCanonScale    = 1000.0;
    constexpr double kInvCanonScale = 1.0 / kCanonScale;

    if( !entry.m_Contours.empty() )
    {
        SHAPE_POLY_SET canonPoly;
        std::vector<std::pair<int, SHAPE_LINE_CHAIN>> holeChains;

        for( int ci = 0; ci < static_cast<int>( entry.m_Contours.size() ); ++ci )
        {
            const CONTOUR& c = entry.m_Contours[ci];
            if( c.m_Points.size() < 3 )
                continue;

            SHAPE_LINE_CHAIN chain;
            chain.ReservePoints( c.m_Points.size() );
            for( const VECTOR2D& pt : c.m_Points )
                chain.Append( KiROUND( pt.x * kCanonScale ), KiROUND( pt.y * kCanonScale ) );
            chain.SetClosed( true );

            if( contourIsHole( c ) )
            {
                holeChains.emplace_back( ci, std::move( chain ) );
            }
            else
            {
                entry.m_OutlineContourIdx.push_back( ci );
                canonPoly.AddOutline( std::move( chain ) );
            }
        }

        for( auto& [ci, hChain] : holeChains )
        {
            int parentIdx = -1;
            if( hChain.PointCount() > 0 )
            {
                const VECTOR2I probe = hChain.GetPoint( 0 );
                for( int oi = 0; oi < canonPoly.OutlineCount(); ++oi )
                {
                    if( canonPoly.Outline( oi ).PointInside( probe ) )
                    {
                        parentIdx = oi;
                        canonPoly.AddHole( std::move( hChain ), oi );
                        break;
                    }
                }
                if( parentIdx < 0 )
                {
                    canonPoly.AddOutline( std::move( hChain ) );
                }
            }
            entry.m_HoleContourParents.emplace_back( ci, parentIdx );
        }

        if( canonPoly.OutlineCount() > 0 )
        {
            canonPoly.CacheTriangulation( false, false );

            size_t totalTris = 0;
            for( unsigned int pi = 0; pi < canonPoly.TriangulatedPolyCount(); ++pi )
                totalTris += canonPoly.TriangulatedPolygon( pi )->GetTriangleCount();

            entry.m_TriVerts.reserve( totalTris * 3 );
            for( unsigned int pi = 0; pi < canonPoly.TriangulatedPolyCount(); ++pi )
            {
                const SHAPE_POLY_SET::TRIANGULATED_POLYGON* poly = canonPoly.TriangulatedPolygon( pi );
                for( size_t ti = 0; ti < poly->GetTriangleCount(); ++ti )
                {
                    VECTOR2I a, b, c;
                    poly->GetTriangle( ti, a, b, c );
                    entry.m_TriVerts.emplace_back( a.x * kInvCanonScale, a.y * kInvCanonScale );
                    entry.m_TriVerts.emplace_back( b.x * kInvCanonScale, b.y * kInvCanonScale );
                    entry.m_TriVerts.emplace_back( c.x * kInvCanonScale, c.y * kInvCanonScale );
                }
            }
        }
    }

    entry.m_Initialized = true;
    return entry;
}


namespace
{
const std::array<uint8_t, 256>& getSmallGlyphPerceptualLut()
{
    static const std::array<uint8_t, 256> s_lut = []()
    {
        std::array<uint8_t, 256> tbl{};
        tbl[0]   = 0;
        tbl[255] = 255;
        for( int i = 1; i < 255; ++i )
        {
            const double boosted = std::pow( static_cast<double>( i ) / 255.0, 0.78 ) * 255.0;
            tbl[static_cast<size_t>( i )] =
                    static_cast<uint8_t>( std::clamp( std::lround( boosted ), 0L, 255L ) );
        }
        return tbl;
    }();
    return s_lut;
}

bool classifyOrthogonalAngle( const EDA_ANGLE& aNormAngle, uint8_t& aOutQuarter )
{
    if( aNormAngle.IsZero() )
    {
        aOutQuarter = 0;
        return true;
    }
    if( aNormAngle == ANGLE_90 )
    {
        aOutQuarter = 1;
        return true;
    }
    if( aNormAngle == ANGLE_180 )
    {
        aOutQuarter = 2;
        return true;
    }
    if( aNormAngle == ANGLE_270 )
    {
        aOutQuarter = 3;
        return true;
    }
    return false;
}
} // namespace


void OUTLINE_FONT::RegisterOutlineGlyphMeta( OUTLINE_GLYPH*             aGlyph,
                                             const HintedGlyphQuadDesc& aDesc )
{
    if( aGlyph )
        aGlyph->SetHintedMeta( aDesc );
}


bool OUTLINE_FONT::LookupOutlineGlyphMeta( const OUTLINE_GLYPH* aGlyph,
                                           HintedGlyphQuadDesc& aOutDesc )
{
    return aGlyph && aGlyph->GetHintedMeta( aOutDesc );
}


const HintedGlyphBitmap* OUTLINE_FONT::GetHintedGlyph( uint32_t aGlyphIndex, int aEmPxW,
                                                       int aEmPxH, bool aSupersub ) const
{
    const int clampedW = std::clamp( aEmPxW, 2, 96 );
    const int clampedH = std::clamp( aEmPxH, 2, 96 );

    const HintedGlyphCacheKey key{
        aGlyphIndex,
        static_cast<uint16_t>( clampedW ),
        static_cast<uint16_t>( clampedH ),
        static_cast<uint8_t>( aSupersub ? 1 : 0 )
    };

    std::lock_guard<std::mutex> guard( m_freeTypeMutex );

    if( !m_face )
        return nullptr;

    const auto found = m_hintedGlyphCache.find( key );
    if( found != m_hintedGlyphCache.end() )
        return found->second.get();

    if( m_hintedGlyphCache.size() > 4096 )
        m_hintedGlyphCache.clear();

    // Always restore master char size & identity transform before releasing m_freeTypeMutex so
    // getCanonicalGlyphUnlocked() and HarfBuzz shaping never observe pixel-sized face metrics.
    struct ScopedMasterFaceRestore
    {
        FT_Face face;
        int     masterCharSize;

        ~ScopedMasterFaceRestore()
        {
            FT_Set_Transform( face, nullptr, nullptr );
            FT_Set_Char_Size( face, 0, masterCharSize, GLYPH_RESOLUTION, 0 );
        }
    } restoreGuard{ m_face, faceSize() };

    if( FT_Set_Pixel_Sizes( m_face, static_cast<FT_UInt>( clampedW ),
                            static_cast<FT_UInt>( clampedH ) ) != 0 )
    {
        return nullptr;
    }

    if( m_fakeItal )
    {
        FT_Matrix   matrix;
        const float angle = static_cast<float>( -M_PI * 12.0f ) / 180.0f;
        matrix.xx         = static_cast<FT_Fixed>( std::cos( angle ) * 0x10000L );
        matrix.xy         = static_cast<FT_Fixed>( -std::sin( angle ) * 0x10000L );
        matrix.yx         = 0;
        matrix.yy         = 0x10000L;
        FT_Set_Transform( m_face, &matrix, nullptr );
    }
    else
    {
        FT_Set_Transform( m_face, nullptr, nullptr );
    }

    // Use FreeType's modern light auto-hinter (vertical stem/baseline grid-fitting without legacy
    // 1-bit monochrome TrueType bytecode pinching on serif faces like Times New Roman at < 16 ppem),
    // and never artificially embolden non-fake-bold outlines so inner counters of '0'/'8'/'e' stay open.
    const FT_Int32 loadFlags = FT_LOAD_FORCE_AUTOHINT | FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP;
    if( FT_Load_Glyph( m_face, static_cast<FT_UInt>( aGlyphIndex ), loadFlags ) != 0 )
        return nullptr;

    if( m_face->glyph->format == FT_GLYPH_FORMAT_OUTLINE && m_fakeBold )
    {
        const FT_Pos boldStrength = std::max<FT_Pos>( 28, ( clampedH * 64 ) / 22 );
        FT_Outline_Embolden( &m_face->glyph->outline, boldStrength );
    }

    if( FT_Render_Glyph( m_face->glyph, FT_RENDER_MODE_NORMAL ) != 0 )
        return nullptr;

    auto bmp       = std::make_unique<HintedGlyphBitmap>();
    bmp->bearingX  = m_face->glyph->bitmap_left;
    bmp->bearingY  = m_face->glyph->bitmap_top;
    bmp->advanceEm = ( clampedW > 0 )
                             ? ( static_cast<double>( m_face->glyph->advance.x )
                                 / ( 64.0 * static_cast<double>( clampedW ) ) )
                             : 0.0;

    const FT_Bitmap& ftBmp = m_face->glyph->bitmap;
    if( ftBmp.width > 0 && ftBmp.rows > 0 && ftBmp.buffer
        && ftBmp.pixel_mode == FT_PIXEL_MODE_GRAY )
    {
        bmp->width  = static_cast<int>( ftBmp.width );
        bmp->height = static_cast<int>( ftBmp.rows );
        bmp->stride = ( bmp->width + 3 ) & ~3;
        bmp->alpha.assign( static_cast<size_t>( bmp->stride ) * bmp->height, 0 );

        const bool  applyPerceptualBoost = ( clampedH <= 19 );
        const auto& lut                  = getSmallGlyphPerceptualLut();

        for( int row = 0; row < bmp->height; ++row )
        {
            const unsigned char* srcRow =
                    ( ftBmp.pitch >= 0 )
                            ? ( ftBmp.buffer + row * ftBmp.pitch )
                            : ( ftBmp.buffer + ( bmp->height - 1 - row ) * ( -ftBmp.pitch ) );
            uint8_t* dstRow = bmp->alpha.data() + static_cast<size_t>( row ) * bmp->stride;

            if( applyPerceptualBoost )
            {
                for( int col = 0; col < bmp->width; ++col )
                    dstRow[col] = lut[srcRow[col]];
            }
            else
            {
                for( int col = 0; col < bmp->width; ++col )
                    dstRow[col] = srcRow[col];
            }
        }
    }

    const HintedGlyphBitmap* outPtr = bmp.get();
    m_hintedGlyphCache.emplace( key, std::move( bmp ) );
    return outPtr;
}


// Calibrate optical metrics for CJK/rounded UI fonts on CAD canvases:
// Standard TrueType CJK families have taller cap-height (0.733 vs Arial 0.716) and wider Latin
// advances (~25.5 vs KiCad osifont 20.8 at 1.4x), causing long FPGA pin names to collide across
// symbol bodies. Matching KiCad's engineering optical box keeps text sharp and overlap-free
// consistently across OpenGL, selection hit-tests, and PDF/SVG exports.
static VECTOR2D outlineOpticalScaleForFont( const wxString& aFontName, double aDefaultComp )
{
    if( aFontName.IsSameAs( wxS( "Resource Han Rounded CN" ), false )
        || aFontName.IsSameAs( wxS( "Resource Han Rounded CN Medium" ), false )
        || aFontName.IsSameAs( wxS( "Sarasa UI SC" ), false ) )
    {
        return VECTOR2D( 1.18, 1.26 );
    }
    return VECTOR2D( aDefaultComp, aDefaultComp );
}


VECTOR2I OUTLINE_FONT::getTextAsGlyphsUnlocked( BOX2I* aBBox,
                                                std::vector<std::unique_ptr<GLYPH>>* aGlyphs,
                                                const wxString& aText, const VECTOR2I& aSize,
                                                const VECTOR2I& aPosition, const EDA_ANGLE& aAngle,
                                                bool aMirror, const VECTOR2I& aOrigin,
                                                TEXT_STYLE_FLAGS aTextStyle ) const
{
    VECTOR2D glyphSize = aSize;
    FT_Face  face = m_face;
    double   scaler = faceSize();
    bool     supersub = IsSuperscript( aTextStyle ) || IsSubscript( aTextStyle );

    if( supersub )
        scaler = subscriptSize();

    // set glyph resolution so that FT_Load_Glyph() results are good enough for decomposing
    FT_Set_Char_Size( face, 0, scaler, GLYPH_RESOLUTION, 0 );

    const HARFBUZZ_CACHE_ENTRY& hbShape = getHarfbuzzShape( face, aText, scaler );

    unsigned int glyphCount = static_cast<unsigned int>( hbShape.m_GlyphInfo.size() );
    const hb_glyph_info_t* glyphInfo = hbShape.m_GlyphInfo.data();
    const hb_glyph_position_t* glyphPos = hbShape.m_GlyphPositions.data();

    const VECTOR2D optScale = outlineOpticalScaleForFont( m_fontName, m_outlineFontSizeCompensation );
    VECTOR2D scaleFactor( ( glyphSize.x / faceSize() ) * optScale.x,
                          ( -glyphSize.y / faceSize() ) * optScale.y );

    const double subSuperOffY = IsSubscript( aTextStyle )
                                        ? ( m_subscriptVerticalOffset * scaler )
                                        : ( IsSuperscript( aTextStyle )
                                                    ? ( m_superscriptVerticalOffset * scaler )
                                                    : 0.0 );

    EDA_ANGLE normAngle = aAngle;
    normAngle.Normalize();
    uint8_t      rotQuarter   = 0;
    const bool   isOrthogonal = classifyOrthogonalAngle( normAngle, rotQuarter );
    const bool   hasRotation  = !normAngle.IsZero();
    double       rotCos       = 1.0;
    double       rotSin       = 0.0;
    if( hasRotation )
    {
        if( normAngle == ANGLE_90 )        { rotCos = 0.0;  rotSin = 1.0;  }
        else if( normAngle == ANGLE_180 )  { rotCos = -1.0; rotSin = 0.0;  }
        else if( normAngle == ANGLE_270 )  { rotCos = 0.0;  rotSin = -1.0; }
        else                               { rotCos = normAngle.Cos(); rotSin = normAngle.Sin(); }
    }

    VECTOR2I cursor( 0, 0 );

    if( aGlyphs )
        aGlyphs->reserve( aGlyphs->size() + glyphCount );

    auto transformPt = [&]( const VECTOR2D& v ) -> VECTOR2D
    {
        double px = ( v.x + cursor.x ) * scaleFactor.x + aPosition.x;
        double py = ( v.y + cursor.y + subSuperOffY ) * scaleFactor.y + aPosition.y;

        if( aMirror )
            px = aOrigin.x - ( px - aOrigin.x );

        if( hasRotation )
        {
            const double ox = px - aOrigin.x;
            const double oy = py - aOrigin.y;
            px = ( ox * rotCos ) + ( oy * rotSin ) + aOrigin.x;
            py = ( oy * rotCos ) - ( ox * rotSin ) + aOrigin.y;
        }
        return VECTOR2D( px, py );
    };

    for( unsigned int i = 0; i < glyphCount; i++ )
    {
        if( aGlyphs )
        {
            const double hbAdvance = glyphPos[i].x_advance * GLYPH_SIZE_SCALER;
            const CANONICAL_GLYPH_DATA& glyphData = getCanonicalGlyphUnlocked(
                    face, glyphInfo[i].codepoint, scaler, hbAdvance, m_forDrawingSheet, m_fakeItal,
                    m_fakeBold, supersub );

            std::unique_ptr<OUTLINE_GLYPH> glyph = std::make_unique<OUTLINE_GLYPH>();

            // Build outlines & holes directly from pre-classified canonical indices (no PointInside!)
            for( int ci : glyphData.m_OutlineContourIdx )
            {
                const CONTOUR&   c = glyphData.m_Contours[ci];
                SHAPE_LINE_CHAIN shape;
                shape.ReservePoints( c.m_Points.size() );
                for( const VECTOR2D& v : c.m_Points )
                {
                    const VECTOR2D pt = transformPt( v );
                    shape.Append( pt.x, pt.y );
                }
                shape.SetClosed( true );
                glyph->AddOutline( std::move( shape ) );
            }

            for( const auto& [ci, parentIdx] : glyphData.m_HoleContourParents )
            {
                const CONTOUR&   c = glyphData.m_Contours[ci];
                SHAPE_LINE_CHAIN shape;
                shape.ReservePoints( c.m_Points.size() );
                for( const VECTOR2D& v : c.m_Points )
                {
                    const VECTOR2D pt = transformPt( v );
                    shape.Append( pt.x, pt.y );
                }
                shape.SetClosed( true );

                if( parentIdx >= 0 && parentIdx < glyph->OutlineCount() )
                    glyph->AddHole( std::move( shape ), parentIdx );
                else
                    glyph->AddOutline( std::move( shape ) );
            }

            glyph->CacheTriangulation( false, false );

            if( isOrthogonal && glyph->OutlineCount() > 0 )
            {
                const VECTOR2D anchorWorld = transformPt( VECTOR2D( 0.0, 0.0 ) );
                HintedGlyphQuadDesc desc;
                desc.font         = this;
                desc.glyphIndex   = glyphInfo[i].codepoint;
                desc.rotQuarter   = rotQuarter;
                desc.mirrored     = aMirror;
                desc.supersub     = supersub;
                desc.worldAnchorX = anchorWorld.x;
                desc.worldAnchorY = anchorWorld.y;
                desc.worldCapH    = std::abs( glyphSize.y )
                                    * ( scaler / static_cast<double>( faceSize() ) );
                desc.worldEmW     = std::abs( scaleFactor.x ) * scaler;
                desc.worldEmH     = std::abs( scaleFactor.y ) * scaler;
                RegisterOutlineGlyphMeta( glyph.get(), desc );
            }

            aGlyphs->push_back( std::move( glyph ) );
        }

        const hb_glyph_position_t& pos = glyphPos[i];
        cursor.x += ( pos.x_advance * GLYPH_SIZE_SCALER );
        cursor.y += ( pos.y_advance * GLYPH_SIZE_SCALER );
    }

    int ascender = abs( face->size->metrics.ascender * GLYPH_SIZE_SCALER );
    int descender = abs( face->size->metrics.descender * GLYPH_SIZE_SCALER );

    if( aBBox )
    {
        aBBox->Merge( aPosition - VECTOR2I( 0, ascender * abs( scaleFactor.y ) ) );
        aBBox->Merge( aPosition + VECTOR2I( cursor.x * scaleFactor.x, descender * abs( scaleFactor.y ) ) );
    }

    return VECTOR2I( aPosition.x + cursor.x * scaleFactor.x, aPosition.y - cursor.y * scaleFactor.y );
}


void OUTLINE_FONT::DrawPlainTextDirect( KIGFX::GAL* aGal, const wxString& aText,
                                        const VECTOR2I& aPosition, const VECTOR2I& aSize,
                                        const EDA_ANGLE& aAngle, bool aMirror,
                                        const VECTOR2I& aOrigin,
                                        TEXT_STYLE_FLAGS aTextStyle ) const
{
    if( !aGal || aText.IsEmpty() )
        return;

    constexpr double TAB_WIDTH = 4 * 0.6;

    EDA_ANGLE normAngle = aAngle;
    normAngle.Normalize();
    uint8_t    rotQuarter   = 0;
    const bool isOrthogonal = classifyOrthogonalAngle( normAngle, rotQuarter );
    const bool hasRotation  = !normAngle.IsZero();
    double     rotCos       = 1.0;
    double     rotSin       = 0.0;
    if( hasRotation )
    {
        if( normAngle == ANGLE_90 )        { rotCos = 0.0;  rotSin = 1.0;  }
        else if( normAngle == ANGLE_180 )  { rotCos = -1.0; rotSin = 0.0;  }
        else if( normAngle == ANGLE_270 )  { rotCos = 0.0;  rotSin = -1.0; }
        else                               { rotCos = normAngle.Cos(); rotSin = normAngle.Sin(); }
    }

    HINTED_TEXT_SINK* hintedSink =
            isOrthogonal ? dynamic_cast<HINTED_TEXT_SINK*>( aGal ) : nullptr;
    if( hintedSink && !hintedSink->AcceptsHintedOutlineGlyphs() )
        hintedSink = nullptr;

    struct DirectGlyphSpan
    {
        HintedGlyphQuadDesc desc;
        size_t              triOffset = 0;
        size_t              triCount  = 0;
    };

    thread_local std::vector<VECTOR2D>        s_triBuf;
    thread_local std::vector<DirectGlyphSpan> s_glyphSpans;
    s_triBuf.clear();
    s_glyphSpans.clear();

    const bool supersub = IsSuperscript( aTextStyle ) || IsSubscript( aTextStyle );

    auto appendRun = [&]( const OUTLINE_FONT* aFont, const wxString& aRunText,
                          VECTOR2I& aCurPos )
    {
        if( !aFont || !aFont->m_face || aRunText.IsEmpty() )
            return;

        std::lock_guard<std::mutex> guard( m_freeTypeMutex );

        FT_Face face   = aFont->m_face;
        double  scaler = supersub ? aFont->subscriptSize() : aFont->faceSize();
        FT_Set_Char_Size( face, 0, scaler, GLYPH_RESOLUTION, 0 );

        const HARFBUZZ_CACHE_ENTRY& hbShape = getHarfbuzzShape( face, aRunText, scaler );
        const unsigned int glyphCount = static_cast<unsigned int>( hbShape.m_GlyphInfo.size() );
        const hb_glyph_info_t*     glyphInfo = hbShape.m_GlyphInfo.data();
        const hb_glyph_position_t* glyphPos  = hbShape.m_GlyphPositions.data();

        const VECTOR2D optScale = outlineOpticalScaleForFont( aFont->m_fontName,
                                                              aFont->m_outlineFontSizeCompensation );
        VECTOR2D scaleFactor( ( static_cast<double>( aSize.x ) / aFont->faceSize() ) * optScale.x,
                              ( -static_cast<double>( aSize.y ) / aFont->faceSize() ) * optScale.y );

        const double subSuperOffY = IsSubscript( aTextStyle )
                                            ? ( aFont->m_subscriptVerticalOffset * scaler )
                                            : ( IsSuperscript( aTextStyle )
                                                        ? ( aFont->m_superscriptVerticalOffset * scaler )
                                                        : 0.0 );

        VECTOR2I cursor( 0, 0 );

        for( unsigned int i = 0; i < glyphCount; ++i )
        {
            const double hbAdvance = glyphPos[i].x_advance * GLYPH_SIZE_SCALER;
            const CANONICAL_GLYPH_DATA& gd = getCanonicalGlyphUnlocked(
                    face, glyphInfo[i].codepoint, scaler, hbAdvance, aFont->m_forDrawingSheet,
                    aFont->m_fakeItal, aFont->m_fakeBold, supersub );

            const size_t nVerts = gd.m_TriVerts.size();
            if( nVerts >= 3 )
            {
                const size_t base = s_triBuf.size();
                s_triBuf.resize( base + nVerts );
                const VECTOR2D* src = gd.m_TriVerts.data();
                VECTOR2D*       dst = s_triBuf.data() + base;

                const double baseX = aCurPos.x + cursor.x * scaleFactor.x;
                const double baseY = aCurPos.y + ( cursor.y + subSuperOffY ) * scaleFactor.y;

                if( !aMirror && !hasRotation )
                {
                    for( size_t vi = 0; vi < nVerts; ++vi )
                    {
                        dst[vi].x = baseX + src[vi].x * scaleFactor.x;
                        dst[vi].y = baseY + src[vi].y * scaleFactor.y;
                    }
                }
                else
                {
                    for( size_t vi = 0; vi < nVerts; vi += 3 )
                    {
                        for( size_t k = 0; k < 3; ++k )
                        {
                            double px = baseX + src[vi + k].x * scaleFactor.x;
                            double py = baseY + src[vi + k].y * scaleFactor.y;

                            if( aMirror )
                                px = aOrigin.x - ( px - aOrigin.x );

                            if( hasRotation )
                            {
                                const double ox = px - aOrigin.x;
                                const double oy = py - aOrigin.y;
                                px = ( ox * rotCos ) + ( oy * rotSin ) + aOrigin.x;
                                py = ( oy * rotCos ) - ( ox * rotSin ) + aOrigin.y;
                            }

                            // Keep triangle winding consistent when mirrored
                            const size_t dstK = ( aMirror && k > 0 ) ? ( 3 - k ) : k;
                            dst[vi + dstK].x = px;
                            dst[vi + dstK].y = py;
                        }
                    }
                }

                if( hintedSink )
                {
                    double ax = baseX;
                    double ay = baseY;
                    if( aMirror )
                        ax = aOrigin.x - ( ax - aOrigin.x );
                    if( hasRotation )
                    {
                        const double ox = ax - aOrigin.x;
                        const double oy = ay - aOrigin.y;
                        ax              = ( ox * rotCos ) + ( oy * rotSin ) + aOrigin.x;
                        ay              = ( oy * rotCos ) - ( ox * rotSin ) + aOrigin.y;
                    }

                    DirectGlyphSpan span;
                    span.desc.font         = aFont;
                    span.desc.glyphIndex   = glyphInfo[i].codepoint;
                    span.desc.rotQuarter   = rotQuarter;
                    span.desc.mirrored     = aMirror;
                    span.desc.supersub     = supersub;
                    span.desc.worldAnchorX = ax;
                    span.desc.worldAnchorY = ay;
                    span.desc.worldCapH    = std::abs( static_cast<double>( aSize.y ) )
                                             * ( scaler / static_cast<double>( aFont->faceSize() ) );
                    span.desc.worldEmW     = std::abs( scaleFactor.x ) * scaler;
                    span.desc.worldEmH     = std::abs( scaleFactor.y ) * scaler;
                    span.triOffset         = base;
                    span.triCount          = nVerts;
                    s_glyphSpans.push_back( span );
                }
            }

            cursor.x += static_cast<int>( glyphPos[i].x_advance * GLYPH_SIZE_SCALER );
            cursor.y += static_cast<int>( glyphPos[i].y_advance * GLYPH_SIZE_SCALER );
        }

        aCurPos = VECTOR2I( aCurPos.x + static_cast<int>( cursor.x * scaleFactor.x ),
                            aCurPos.y - static_cast<int>( cursor.y * scaleFactor.y ) );
    };

    VECTOR2I            position        = aPosition;
    wxString            textRun;
    bool                runUsesFallback = false;
    const OUTLINE_FONT* fallbackFont    = nullptr;
    bool                queriedFallback = false;

    auto flushRun = [&]()
    {
        if( textRun.IsEmpty() )
            return;
        appendRun( ( runUsesFallback && fallbackFont ) ? fallbackFont : this, textRun, position );
        textRun.clear();
    };

    for( wxUniChar c : aText )
    {
        if( c == '\t' )
        {
            flushRun();
            runUsesFallback = false;

            const int tabWidth         = KiROUND( aSize.x * TAB_WIDTH );
            const int currentIntrusion = ( tabWidth > 0 ) ? ( ( position.x - aOrigin.x ) % tabWidth ) : 0;
            position.x += tabWidth - currentIntrusion;
            continue;
        }

        bool useFallback = false;
        if( !HasCharGlyph( c ) )
        {
            if( !queriedFallback )
            {
                fallbackFont    = GetFallbackOutlineFont();
                queriedFallback = true;
            }
            if( fallbackFont && fallbackFont->HasCharGlyph( c ) )
                useFallback = true;
        }

        if( !textRun.IsEmpty() && useFallback != runUsesFallback )
            flushRun();

        runUsesFallback = useFallback;
        textRun += c;
    }

    flushRun();

    // Emit outside m_freeTypeMutex so immediate-mode GetHintedGlyph() can safely acquire the lock.
    if( hintedSink )
    {
        for( const DirectGlyphSpan& span : s_glyphSpans )
        {
            hintedSink->EmitHintedOutlineGlyph( span.desc, s_triBuf.data() + span.triOffset,
                                                span.triCount );
        }
    }
    else if( !s_triBuf.empty() )
    {
        aGal->DrawTriangles( s_triBuf.data(), s_triBuf.size() );
    }
}


#undef OUTLINEFONT_RENDER_AS_PIXELS
#ifdef OUTLINEFONT_RENDER_AS_PIXELS
/*
 * WIP: Eeschema (and PDF output?) should use pixel rendering instead of linear segmentation
 */
void OUTLINE_FONT::RenderToOpenGLCanvas( KIGFX::OPENGL_GAL& aGal, const wxString& aString,
                                         const VECTOR2D& aGlyphSize, const VECTOR2I& aPosition,
                                         const EDA_ANGLE& aOrientation, bool aIsMirrored ) const
{
    hb_buffer_t* buf = hb_buffer_create();
    hb_buffer_add_utf8( buf, UTF8( aString ).c_str(), -1, 0, -1 );

    // guess direction, script, and language based on contents
    hb_buffer_guess_segment_properties( buf );

    unsigned int         glyphCount;
    hb_glyph_info_t*     glyphInfo = hb_buffer_get_glyph_infos( buf, &glyphCount );
    hb_glyph_position_t* glyphPos = hb_buffer_get_glyph_positions( buf, &glyphCount );

    std::lock_guard<std::mutex> guard( m_freeTypeMutex );

    hb_font_t* referencedFont = hb_ft_font_create_referenced( m_face );

    hb_shape( referencedFont, buf, nullptr, 0 );

    const double mirror_factor = ( aIsMirrored ? 1 : -1 );
    const double x_scaleFactor = mirror_factor * aGlyphSize.x / mScaler;
    const double y_scaleFactor = aGlyphSize.y / mScaler;

    hb_position_t cursor_x = 0;
    hb_position_t cursor_y = 0;

    for( unsigned int i = 0; i < glyphCount; i++ )
    {
        const hb_glyph_position_t& pos = glyphPos[i];
        int                  codepoint = glyphInfo[i].codepoint;

        FT_Error e = FT_Load_Glyph( m_face, codepoint, FT_LOAD_DEFAULT );
        // TODO handle FT_Load_Glyph error

        FT_Glyph glyph;
        e = FT_Get_Glyph( m_face->glyph, &glyph );
        // TODO handle FT_Get_Glyph error

        wxPoint pt( aPosition );
        pt.x += ( cursor_x >> 6 ) * x_scaleFactor;
        pt.y += ( cursor_y >> 6 ) * y_scaleFactor;

        cursor_x += pos.x_advance;
        cursor_y += pos.y_advance;
    }

    hb_buffer_destroy( buf );
}

#endif //OUTLINEFONT_RENDER_AS_PIXELS
