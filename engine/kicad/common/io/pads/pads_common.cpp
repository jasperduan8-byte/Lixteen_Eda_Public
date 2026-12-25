/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <io/pads/pads_common.h>

#include <cstdint>
#include <sstream>
#include <iomanip>
#include <fstream>
#include <exception>
#include <algorithm>
#include <cmath>
#include <limits>


#include <cstddef>
#include <string>
#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/fontenc.h>
#include <wx/log.h>
#include <wx/strconv.h>

#ifdef _WIN32
#include <wx/msw/wrapwin.h>
#endif

namespace PADS_COMMON
{

KIID GenerateDeterministicUuid( const std::string& aIdentifier )
{
    // Use FNV-1a hash algorithm to generate a 128-bit hash from the identifier string.
    // This produces deterministic output for the same input, enabling cross-probe
    // linking between schematic and PCB imports.

    // FNV-1a parameters for 64-bit
    const uint64_t FNV_PRIME = 0x00000100000001B3ULL;
    const uint64_t FNV_OFFSET = 0xcbf29ce484222325ULL;

    // Hash the identifier twice with different salts to get 128 bits
    uint64_t hash1 = FNV_OFFSET;
    uint64_t hash2 = FNV_OFFSET;

    // First hash with "PADS1:" prefix
    std::string salt1 = "PADS1:" + aIdentifier;

    for( char c : salt1 )
    {
        hash1 ^= static_cast<uint8_t>( c );
        hash1 *= FNV_PRIME;
    }

    // Second hash with "PADS2:" prefix
    std::string salt2 = "PADS2:" + aIdentifier;

    for( char c : salt2 )
    {
        hash2 ^= static_cast<uint8_t>( c );
        hash2 *= FNV_PRIME;
    }

    // Format as UUID string (xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx)
    // Version 4 UUID format with deterministic values
    std::ostringstream ss;
    ss << std::hex << std::setfill( '0' );

    // First 8 hex chars from hash1
    ss << std::setw( 8 ) << ( hash1 >> 32 );
    ss << '-';

    // Next 4 hex chars from hash1
    ss << std::setw( 4 ) << ( ( hash1 >> 16 ) & 0xFFFF );
    ss << '-';

    // Version 4 UUID: set version bits
    uint16_t version = ( ( hash1 & 0xFFFF ) & 0x0FFF ) | 0x4000;
    ss << std::setw( 4 ) << version;
    ss << '-';

    // Variant bits: set to 10xx (RFC 4122 variant)
    uint16_t variant = ( ( hash2 >> 48 ) & 0x3FFF ) | 0x8000;
    ss << std::setw( 4 ) << variant;
    ss << '-';

    // Last 12 hex chars from hash2
    ss << std::setw( 12 ) << ( hash2 & 0xFFFFFFFFFFFFULL );

    return KIID( ss.str() );
}


PADS_FILE_TYPE DetectPadsFileType( const wxString& aFilePath )
{
    std::ifstream file( aFilePath.fn_str(), std::ios::binary );

    if( !file.is_open() )
        return PADS_FILE_TYPE::UNKNOWN;

    // Check PADS binary SDB headers (0x00 0xFF = Layout PCB, 0x00 0xFE = Logic Schematic)
    // and verify the fixed 38-byte footer GUID in the trailing 42 bytes.
    char hdr[4] = {};
    file.read( hdr, sizeof( hdr ) );

    if( file.gcount() >= 4 && static_cast<unsigned char>( hdr[0] ) == 0x00
        && ( static_cast<unsigned char>( hdr[1] ) == 0xFF
             || static_cast<unsigned char>( hdr[1] ) == 0xFE ) )
    {
        const bool isPcb = ( static_cast<unsigned char>( hdr[1] ) == 0xFF );
        file.seekg( 0, std::ios::end );
        const std::streamoff fileSize = file.tellg();

        if( fileSize >= 64 )
        {
            const std::streamoff tailLen = std::min<std::streamoff>( fileSize, 64 );
            std::string          tail( static_cast<size_t>( tailLen ), '\0' );
            file.seekg( fileSize - tailLen, std::ios::beg );
            file.read( tail.data(), tailLen );

            if( isPcb && tail.find( "{2FE18320-6448-11d1-A412-000000000000}" ) != std::string::npos )
                return PADS_FILE_TYPE::PCB_BINARY;

            if( !isPcb && tail.find( "{F4997D70-AF8A-11D0-A373-000000000000}" ) != std::string::npos )
                return PADS_FILE_TYPE::SCHEMATIC_BINARY;
        }
    }

    file.clear();
    file.seekg( 0, std::ios::beg );

    std::string line;

    if( !std::getline( file, line ) )
        return PADS_FILE_TYPE::UNKNOWN;

    // PADS PowerPCB (PCB) files start with *PADS-POWERPCB or !PADS-POWERPCB,
    // optionally followed by a version and code page suffix before the
    // closing asterisk.
    if( line.rfind( "*PADS-POWERPCB", 0 ) == 0
        || line.rfind( "!PADS-POWERPCB", 0 ) == 0 )
        return PADS_FILE_TYPE::PCB_ASCII;

    // PADS Router PCB files start with *PADS2000 or !PADS2000, with an
    // optional version suffix.
    if( line.rfind( "*PADS2000", 0 ) == 0
        || line.rfind( "!PADS2000", 0 ) == 0 )
        return PADS_FILE_TYPE::PCB_ASCII;

    // PADS Logic schematic files start with *PADS-POWERLOGIC or !PADS-POWERLOGIC.
    // The header tag may include a version and code page suffix before the
    // closing asterisk (e.g. *PADS-POWERLOGIC-V9.5* or *PADS-LOGIC-V9.0-CP1250*),
    // so match the prefix only. Anchor at position 0 to avoid matching the
    // token anywhere other than the start of the header line.
    if( line.rfind( "*PADS-POWERLOGIC", 0 ) == 0
        || line.rfind( "!PADS-POWERLOGIC", 0 ) == 0 )
        return PADS_FILE_TYPE::SCHEMATIC_ASCII;

    if( line.rfind( "*PADS-LOGIC", 0 ) == 0
        || line.rfind( "!PADS-LOGIC", 0 ) == 0 )
        return PADS_FILE_TYPE::SCHEMATIC_ASCII;

    return PADS_FILE_TYPE::UNKNOWN;
}


RELATED_FILES FindRelatedPadsFiles( const wxString& aFilePath )
{
    RELATED_FILES result;

    wxFileName sourceFn( aFilePath );

    if( !sourceFn.IsOk() || !sourceFn.FileExists() )
        return result;

    PADS_FILE_TYPE sourceType = DetectPadsFileType( aFilePath );

    if( sourceType == PADS_FILE_TYPE::UNKNOWN )
        return result;

    const bool sourceIsPcb = ( sourceType == PADS_FILE_TYPE::PCB_ASCII
                               || sourceType == PADS_FILE_TYPE::PCB_BINARY );
    const bool sourceIsSch = ( sourceType == PADS_FILE_TYPE::SCHEMATIC_ASCII
                               || sourceType == PADS_FILE_TYPE::SCHEMATIC_BINARY );

    // Set the source file in the appropriate field
    if( sourceIsPcb )
        result.pcbFile = aFilePath;
    else if( sourceIsSch )
        result.schematicFile = aFilePath;

    wxString sourceDir = sourceFn.GetPath();
    wxString sourceBase = sourceFn.GetName();

    // Get list of potential related files in the same directory
    wxDir dir( sourceDir );

    if( !dir.IsOpened() )
        return result;

    // Common PADS file extensions to check
    static const std::vector<wxString> extensions = { wxS( "pcb" ), wxS( "PCB" ), wxS( "sch" ),
                                                      wxS( "SCH" ), wxS( "asc" ), wxS( "ASC" ),
                                                      wxS( "txt" ), wxS( "TXT" ) };

    wxString filename;
    bool cont = dir.GetFirst( &filename );

    while( cont )
    {
        wxFileName candidateFn( sourceDir, filename );
        wxString candidatePath = candidateFn.GetFullPath();

        // Skip the source file itself
        if( candidatePath == aFilePath )
        {
            cont = dir.GetNext( &filename );
            continue;
        }

        // Check if this file matches any of our extensions
        wxString ext = candidateFn.GetExt().Lower();
        bool validExt = false;

        for( const wxString& validExtension : extensions )
        {
            if( ext == validExtension.Lower() )
            {
                validExt = true;
                break;
            }
        }

        if( !validExt )
        {
            cont = dir.GetNext( &filename );
            continue;
        }

        // Prioritize files with matching base names
        bool matchingBase = ( candidateFn.GetName() == sourceBase );

        PADS_FILE_TYPE candidateType = DetectPadsFileType( candidatePath );
        const bool     candidateIsPcb = ( candidateType == PADS_FILE_TYPE::PCB_ASCII
                                          || candidateType == PADS_FILE_TYPE::PCB_BINARY );
        const bool     candidateIsSch = ( candidateType == PADS_FILE_TYPE::SCHEMATIC_ASCII
                                          || candidateType == PADS_FILE_TYPE::SCHEMATIC_BINARY );

        // If we imported PCB, look for schematic
        if( sourceIsPcb && candidateIsSch )
        {
            if( matchingBase || result.schematicFile.IsEmpty() )
            {
                result.schematicFile = candidatePath;

                // If we found a matching base name, stop looking
                if( matchingBase )
                {
                    cont = dir.GetNext( &filename );
                    continue;
                }
            }
        }
        // If we imported schematic, look for PCB
        else if( sourceIsSch && candidateIsPcb )
        {
            if( matchingBase || result.pcbFile.IsEmpty() )
            {
                result.pcbFile = candidatePath;

                // If we found a matching base name, stop looking
                if( matchingBase )
                {
                    cont = dir.GetNext( &filename );
                    continue;
                }
            }
        }

        cont = dir.GetNext( &filename );
    }

    return result;
}

int ParseInt( const std::string& aStr, int aDefault, const std::string& aContext )
{
    try
    {
        return std::stoi( aStr );
    }
    catch( const std::exception& )
    {
        if( !aContext.empty() )
        {
            wxLogTrace( wxT( "PADS" ), wxT( "Parse error in %s: '%s' is not a valid integer" ),
                        wxString::FromUTF8( aContext ), wxString::FromUTF8( aStr ) );
        }

        return aDefault;
    }
}


double ParseDouble( const std::string& aStr, double aDefault, const std::string& aContext )
{
    try
    {
        return std::stod( aStr );
    }
    catch( const std::exception& )
    {
        if( !aContext.empty() )
        {
            wxLogTrace( wxT( "PADS" ), wxT( "Parse error in %s: '%s' is not a valid number" ),
                        wxString::FromUTF8( aContext ), wxString::FromUTF8( aStr ) );
        }

        return aDefault;
    }
}


namespace
{

bool IsStrictPadsUtf8( const char* aData, std::size_t aLen, bool& aOutPureAscii ) noexcept
{
    aOutPureAscii   = true;
    std::size_t idx = 0;

    while( idx < aLen )
    {
        const unsigned char c0 = static_cast<unsigned char>( aData[idx] );
        if( c0 < 0x80 )
        {
            ++idx;
            continue;
        }

        aOutPureAscii = false;

        if( c0 >= 0xC2 && c0 <= 0xDF )
        {
            if( idx + 1 >= aLen || ( static_cast<unsigned char>( aData[idx + 1] ) & 0xC0 ) != 0x80 )
                return false;
            idx += 2;
        }
        else if( c0 >= 0xE0 && c0 <= 0xEF )
        {
            if( idx + 2 >= aLen )
                return false;
            const unsigned char c1 = static_cast<unsigned char>( aData[idx + 1] );
            const unsigned char c2 = static_cast<unsigned char>( aData[idx + 2] );
            if( ( c1 & 0xC0 ) != 0x80 || ( c2 & 0xC0 ) != 0x80 )
                return false;
            if( ( c0 == 0xE0 && c1 < 0xA0 ) || ( c0 == 0xED && c1 >= 0xA0 ) )
                return false;
            idx += 3;
        }
        else if( c0 >= 0xF0 && c0 <= 0xF4 )
        {
            if( idx + 3 >= aLen )
                return false;
            const unsigned char c1 = static_cast<unsigned char>( aData[idx + 1] );
            const unsigned char c2 = static_cast<unsigned char>( aData[idx + 2] );
            const unsigned char c3 = static_cast<unsigned char>( aData[idx + 3] );
            if( ( c1 & 0xC0 ) != 0x80 || ( c2 & 0xC0 ) != 0x80 || ( c3 & 0xC0 ) != 0x80 )
                return false;
            if( ( c0 == 0xF0 && c1 < 0x90 ) || ( c0 == 0xF4 && c1 > 0x8F ) )
                return false;
            idx += 4;
        }
        else
        {
            return false;
        }
    }

    return true;
}

bool IsIsolatedPadsLatin1UnitByte( const char* aData, std::size_t aLen ) noexcept
{
    for( std::size_t i = 0; i < aLen; ++i )
    {
        const unsigned char b = static_cast<unsigned char>( aData[i] );
        if( b < 0x80 )
            continue;

        if( ( i + 1 < aLen && static_cast<unsigned char>( aData[i + 1] ) >= 0x80 )
            || ( i > 0 && static_cast<unsigned char>( aData[i - 1] ) >= 0x80 ) )
        {
            return false;
        }

        if( b == 0xB5 && i + 1 < aLen )
        {
            const char u = aData[i + 1];
            if( u == 'F' || u == 'f' || u == 'H' || u == 'A' || u == 'V' || u == 'W'
                || u == 's' || u == 'S' || u == 'm' || u == 'M' || u == 'C' || u == 'g' || u == 'L' )
            {
                continue;
            }
        }

        if( b == 0xB0 )
        {
            if( i + 1 >= aLen )
                continue;
            const char u = aData[i + 1];
            if( u == 'C' || u == 'F' || u == 'K' || u == ' ' || ( u >= '0' && u <= '9' ) )
                continue;
        }

        return false;
    }

    return true;
}

} // namespace


wxString ConvertInvertedNetName( const std::string& aNetName )
{
    if( aNetName.empty() )
        return wxString();

    if( aNetName[0] == '/' )
        return wxT( "~{" ) + ConvertText( aNetName.substr( 1 ) ) + wxT( "}" );

    return ConvertText( aNetName );
}


wxString ConvertText( const std::string& aText )
{
    if( aText.empty() )
        return wxString();

    bool       pureAscii = true;
    const bool validUtf8 = IsStrictPadsUtf8( aText.data(), aText.size(), pureAscii );
    if( pureAscii || validUtf8 )
        return wxString::FromUTF8( aText.data(), aText.size() );

    if( !IsIsolatedPadsLatin1UnitByte( aText.data(), aText.size() ) )
    {
#ifdef _WIN32
        for( const UINT cp : { 54936U /* GB18030 */, 936U /* CP936 / GBK */ } )
        {
            const int wlen = ::MultiByteToWideChar(
                    cp, MB_ERR_INVALID_CHARS, aText.data(), static_cast<int>( aText.size() ), nullptr, 0 );
            if( wlen > 0 )
            {
                std::wstring ws( static_cast<std::size_t>( wlen ), L'\0' );
                if( ::MultiByteToWideChar( cp, MB_ERR_INVALID_CHARS, aText.data(),
                                           static_cast<int>( aText.size() ), ws.data(), wlen ) == wlen )
                {
                    return wxString( ws.data(), ws.size() );
                }
            }
        }
#else
        static wxCSConv convCp936( wxFONTENCODING_CP936 );
        if( convCp936.IsOk() )
        {
            wxString gbDecoded( aText.data(), convCp936, aText.size() );
            if( !gbDecoded.IsEmpty() )
                return gbDecoded;
        }
#endif
    }

    wxCSConv cp1252( wxFONTENCODING_CP1252 );
    wxString result( aText.data(), cp1252, aText.size() );

    // Latin-1 maps every byte one-to-one when CP1252 has no mapping.
    if( result.IsEmpty() )
        result = wxString( aText.data(), wxConvISO8859_1, aText.size() );

    return result;
}


LINE_STYLE PadsLineStyleToKiCad( int aPadsStyle )
{
    int8_t s = static_cast<int8_t>( aPadsStyle & 0xFF );

    switch( s )
    {
    case 0:   return LINE_STYLE::DASH;
    case 1:   return LINE_STYLE::SOLID;
    case -1:  return LINE_STYLE::SOLID;
    case -2:  return LINE_STYLE::DASH;
    case -3:  return LINE_STYLE::DOT;
    case -4:  return LINE_STYLE::DASHDOT;
    case -5:  return LINE_STYLE::DASHDOTDOT;
    default:  return LINE_STYLE::SOLID;
    }
}



void DecodeJustification( int aJustification, GR_TEXT_H_ALIGN_T& aHJustify,
                          GR_TEXT_V_ALIGN_T& aVJustify )
{
    int hCode = 0;
    int vGroup = 0;

    if( aJustification >= 8 )
    {
        vGroup = 2;  // middle
        hCode = aJustification - 8;
    }
    else if( aJustification >= 2 )
    {
        vGroup = 1;  // top
        hCode = aJustification - 2;
    }
    else
    {
        vGroup = 0;  // bottom
        hCode = aJustification;
    }

    switch( hCode )
    {
    default:
    case 0: aHJustify = GR_TEXT_H_ALIGN_LEFT;   break;
    case 1: aHJustify = GR_TEXT_H_ALIGN_RIGHT;  break;
    case 4: aHJustify = GR_TEXT_H_ALIGN_CENTER; break;
    }

    switch( vGroup )
    {
    default:
    case 0: aVJustify = GR_TEXT_V_ALIGN_BOTTOM; break;
    case 1: aVJustify = GR_TEXT_V_ALIGN_TOP;    break;
    case 2: aVJustify = GR_TEXT_V_ALIGN_CENTER; break;
    }
}


int PadsScaleCoord( double aVal, bool aIsX, double aOriginX, double aOriginY, double aScaleFactor )
{
    double origin = aIsX ? aOriginX : aOriginY;

    long long origin_nm = static_cast<long long>( std::round( origin * aScaleFactor ) );
    long long val_nm = static_cast<long long>( std::round( aVal * aScaleFactor ) );

    long long result = aIsX ? ( val_nm - origin_nm ) : ( origin_nm - val_nm );

    return static_cast<int>( std::clamp<long long>( result, std::numeric_limits<int>::min(),
                                                    std::numeric_limits<int>::max() ) );
}

} // namespace PADS_COMMON
