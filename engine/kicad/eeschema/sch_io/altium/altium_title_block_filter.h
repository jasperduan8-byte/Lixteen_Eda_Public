/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <algorithm>
#include <io/altium/altium_parser_utils.h>
#include <map>
#include <set>
#include <vector>

#include "altium_parser_sch.h"

// A SchDoc can contain the ANSI template's approval grid AND the customer's
// own filled-in grid. Defer only graphical children of a template. Record
// numbers and every electrical record remain in their original stream order.
class ALTIUM_TITLE_BLOCK_FILTER
{
    using PROPS = std::map<wxString, wxString>;
    using KIND = ALTIUM_SCH_RECORD;

    struct BOX
    {
        int left, bottom, right, top;

        bool Contains( int x, int y ) const
        {
            return left <= x && x <= right && bottom <= y && y <= top;
        }
    };

    struct GRAPHIC
    {
        int   index;
        int   owner;
        KIND  kind;
        PROPS props;
    };

    static int number( const PROPS& p, const wxString& key, int missing = 0 )
    {
        return ALTIUM_PROPS_UTILS::ReadInt( p, key, missing );
    }

    static bool inside( const GRAPHIC& g, const BOX& box )
    {
        const auto& p = g.props;

        if( g.kind == KIND::POLYLINE )
        {
            const int count = number( p, "LOCATIONCOUNT" );

            if( count < 2 || size_t( count ) > p.size() )
                return false;

            for( int i = 1; i <= count; ++i )
            {
                if( !box.Contains( number( p, wxString::Format( "X%d", i ) ),
                                   number( p, wxString::Format( "Y%d", i ) ) ) )
                    return false;
            }

            return true;
        }

        return box.Contains( number( p, "LOCATION.X" ), number( p, "LOCATION.Y" ) ) &&
               ( g.kind != KIND::IMAGE ||
                 box.Contains( number( p, "CORNER.X" ), number( p, "CORNER.Y" ) ) );
    }

    static wxString label( const PROPS& p )
    {
        return ALTIUM_PROPS_UTILS::ReadString( p, "TEXT", "" ).Trim().Trim( false ).Upper();
    }

    // Both grids have a top-left L and share the frame's bottom edge.
    // Reject incomplete or ambiguous evidence rather than dropping a logo,
    // border, revision table or plain text on the strength of its location.
    bool overlapsTitle( int owner, BOX& result ) const
    {
        for( const GRAPHIC& g : m_graphics )
        {
            if( g.owner != owner || g.kind != KIND::POLYLINE )
                continue;

            BOX box{};
            if( !corner( g.props, box ) )
                continue;

            for( const GRAPHIC& line : m_graphics )
            {
                if( line.owner != owner || line.kind != KIND::POLYLINE ||
                    number( line.props, "LOCATIONCOUNT" ) != 2 ||
                    number( line.props, "Y1" ) != box.top || number( line.props, "Y2" ) != box.top )
                    continue;

                const int x1 = number( line.props, "X1" );
                const int x2 = number( line.props, "X2" );
                if( std::min( x1, x2 ) == box.right )
                    box.right = std::max( x1, x2 );
            }

            std::set<wxString> tags;
            for( const GRAPHIC& item : m_graphics )
            {
                if( item.owner == owner && item.kind == KIND::LABEL && inside( item, box ) )
                    tags.insert( label( item.props ) );
            }

            if( !tags.count( "APPROVALS" ) || !tags.count( "=DRAWNBY" ) ||
                !tags.count( "=TITLE" ) || !tags.count( "=SHEETTOTAL" ) )
                continue;

            for( const BOX& custom : m_corners )
            {
                if( custom.bottom != box.bottom || custom.left >= box.right ||
                    custom.right <= box.left || custom.top <= box.bottom )
                    continue;

                std::set<wxString> fields;
                int values = 0;
                for( const auto& [pos, text] : m_labels )
                {
                    if( !custom.Contains( pos.first, pos.second ) )
                        continue;

                    fields.insert( text );
                    if( !text.empty() && !text.StartsWith( "=" ) && text != "*" )
                        ++values;
                }

                if( fields.count( "DRAWN" ) && fields.count( "CHECKED" ) &&
                    fields.count( "APPD" ) && fields.count( "DATE" ) &&
                    fields.count( "DWG. NO." ) && values >= 10 )
                {
                    result = box;
                    return true;
                }
            }
        }
        return false;
    }

    static bool corner( const PROPS& p, BOX& box )
    {
        if( number( p, "LOCATIONCOUNT" ) != 3 )
            return false;

        box = { number( p, "X2" ), number( p, "Y3" ), number( p, "X1" ), number( p, "Y2" ) };
        return number( p, "Y1" ) == box.top && number( p, "X3" ) == box.left &&
               box.left > 0 && box.bottom > 0 && box.right > box.left && box.top > box.bottom;
    }

public:
    bool Defer( int index, PROPS& p )
    {
        const auto kind = static_cast<KIND>( number( p, "RECORD", -1 ) );

        if( kind == KIND::TEMPLATE )
            m_templates.insert( index );

        if( kind != KIND::LABEL && kind != KIND::POLYLINE && kind != KIND::IMAGE )
            return false;

        const int owner = number( p, "OWNERINDEX", -1 );
        if( m_templates.count( owner ) )
        {
            m_graphics.push_back( { index, owner, kind, std::move( p ) } );
            return true;
        }

        if( owner < 0 )
        {
            BOX box{};
            if( kind == KIND::POLYLINE && corner( p, box ) )
                m_corners.push_back( box );
            if( kind == KIND::LABEL )
                m_labels.push_back( { { number( p, "LOCATION.X" ), number( p, "LOCATION.Y" ) }, label( p ) } );
        }
        return false;
    }

    template<typename Emit>
    int Flush( Emit emit )
    {
        std::map<int, BOX> conflicts;
        for( int owner : m_templates )
        {
            BOX box{};
            if( overlapsTitle( owner, box ) )
                conflicts.emplace( owner, box );
        }

        int omitted = 0;
        for( auto& g : m_graphics )
        {
            auto it = conflicts.find( g.owner );
            if( it != conflicts.end() && inside( g, it->second ) )
                ++omitted;
            else
                emit( g.index, g.props );
        }

        *this = {};
        return omitted;
    }

private:
    std::set<int> m_templates;
    std::vector<GRAPHIC> m_graphics;
    std::vector<BOX> m_corners;
    std::vector<std::pair<std::pair<int, int>, wxString>> m_labels;
};
