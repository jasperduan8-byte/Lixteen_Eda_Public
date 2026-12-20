#pragma once

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>

namespace lixteen::workbench
{

enum class PcbMoveUnit
{
    Mm = 0,
    Mil,
    Inch,
    Um
};

struct PcbMoveCommandResult
{
    bool        ok          = false;
    bool        empty       = false;
    bool        incomplete  = false;
    bool        hasRelX     = false;
    bool        hasRelY     = false;
    bool        hasAbsX     = false;
    bool        hasAbsY     = false;
    bool        hasRotate   = false;
    bool        hasFlip     = false;
    double      relXMm      = 0.0;
    double      relYMm      = 0.0;
    double      absXMm      = 0.0;
    double      absYMm      = 0.0;
    double      rotateDeg   = 0.0;
    double      relXUser    = 0.0;
    double      relYUser    = 0.0;
    double      absXUser    = 0.0;
    double      absYUser    = 0.0;
    std::string errorMsg;
};

inline double PcbMoveUnitToMmFactor( PcbMoveUnit aUnit ) noexcept
{
    switch( aUnit )
    {
    case PcbMoveUnit::Mm:   return 1.0;
    case PcbMoveUnit::Mil:  return 0.0254;
    case PcbMoveUnit::Inch: return 25.4;
    case PcbMoveUnit::Um:   return 0.001;
    }
    return 1.0;
}

inline PcbMoveCommandResult ParsePcbMoveCommand( std::string_view aInput,
                                                 PcbMoveUnit      aDefaultUnit = PcbMoveUnit::Mm )
{
    PcbMoveCommandResult out;

    auto isSep = []( char c ) -> bool {
        return std::isspace( static_cast<unsigned char>( c ) ) || c == ',' || c == ';' || c == '=';
    };

    size_t i   = 0;
    const size_t n = aInput.size();
    while( i < n && std::isspace( static_cast<unsigned char>( aInput[i] ) ) )
        ++i;

    if( i >= n )
    {
        out.empty = true;
        return out;
    }

    const double defaultToMm = PcbMoveUnitToMmFactor( aDefaultUnit );
    bool         anyParsed   = false;

    while( i < n )
    {
        while( i < n && isSep( aInput[i] ) )
            ++i;
        if( i >= n )
            break;

        // Parse command keyword: ix / iy / dx / dy / x / y (case-insensitive)
        size_t kwStart = i;
        while( i < n && std::isalpha( static_cast<unsigned char>( aInput[i] ) ) )
            ++i;

        if( i == kwStart )
        {
            out.errorMsg = "语法无效：请以 ix / iy / x / y 开头（如 ix 5 或 iy10）";
            return out;
        }

        std::string kw;
        kw.reserve( i - kwStart );
        for( size_t k = kwStart; k < i; ++k )
            kw.push_back( static_cast<char>( std::tolower( static_cast<unsigned char>( aInput[k] ) ) ) );

        enum class AxisCmd { RelX, RelY, AbsX, AbsY, RotateDeg };
        AxisCmd axisCmd;
        if( kw == "f" || kw == "flip" || kw == "mirror" )
        {
            out.hasFlip = true;
            anyParsed   = true;
            continue;
        }
        else if( kw == "r" || kw == "rot" || kw == "rotate" )
            axisCmd = AxisCmd::RotateDeg;
        else if( kw == "ix" || kw == "dx" || kw == "mx" )
            axisCmd = AxisCmd::RelX;
        else if( kw == "iy" || kw == "dy" || kw == "my" )
            axisCmd = AxisCmd::RelY;
        else if( kw == "x" )
            axisCmd = AxisCmd::AbsX;
        else if( kw == "y" )
            axisCmd = AxisCmd::AbsY;
        else if( kw == "i" || kw == "d" || kw == "m" || kw == "fl" || kw == "fli" || kw == "ro" )
        {
            out.incomplete = true;
            return out;
        }
        else
        {
            out.errorMsg = "未知指令 '" + kw + "'：支持 ix / iy / x / y / r <角度> / flip";
            return out;
        }

        while( i < n && isSep( aInput[i] ) )
            ++i;

        if( i >= n )
        {
            out.incomplete = true;
            return out;
        }

        // Parse numeric value (supports leading +/-, decimals, and optional attached unit suffix).
        const size_t numStart = i;
        bool         hasSign  = false;
        if( aInput[i] == '+' || aInput[i] == '-' )
        {
            hasSign = true;
            ++i;
        }

        if( i >= n )
        {
            out.incomplete = true;
            return out;
        }

        // Handle ".5" or "-.5" gracefully
        bool hasDigit = false;
        while( i < n && std::isdigit( static_cast<unsigned char>( aInput[i] ) ) )
        {
            hasDigit = true;
            ++i;
        }
        if( i < n && aInput[i] == '.' )
        {
            ++i;
            while( i < n && std::isdigit( static_cast<unsigned char>( aInput[i] ) ) )
            {
                hasDigit = true;
                ++i;
            }
        }

        if( !hasDigit )
        {
            if( hasSign || aInput[numStart] == '.' )
            {
                out.incomplete = true;
                return out;
            }
            out.errorMsg = "指令 '" + kw + "' 缺少有效数值（例如 " + kw + " 5）";
            return out;
        }

        std::string numStr( aInput.substr( numStart, i - numStart ) );
        char*       endPtr = nullptr;
        const double val   = std::strtod( numStr.c_str(), &endPtr );
        if( !endPtr || endPtr == numStr.c_str() || !std::isfinite( val ) )
        {
            out.errorMsg = "无效数值 '" + numStr + "'";
            return out;
        }

        // Peek optional explicit unit suffix (either immediately attached like "5mm" or space-separated "5 mm")
        size_t savePos = i;
        while( i < n && std::isspace( static_cast<unsigned char>( aInput[i] ) ) )
            ++i;

        double toMm = defaultToMm;
        if( i < n && std::isalpha( static_cast<unsigned char>( aInput[i] ) ) )
        {
            size_t uStart = i;
            while( i < n && std::isalpha( static_cast<unsigned char>( aInput[i] ) ) )
                ++i;
            std::string uTok;
            for( size_t k = uStart; k < i; ++k )
                uTok.push_back( static_cast<char>( std::tolower( static_cast<unsigned char>( aInput[k] ) ) ) );

            if( uTok == "mm" )
                toMm = 1.0;
            else if( uTok == "mil" || uTok == "mils" )
                toMm = 0.0254;
            else if( uTok == "in" || uTok == "inch" || uTok == "inches" )
                toMm = 25.4;
            else if( uTok == "um" )
                toMm = 0.001;
            else if( axisCmd == AxisCmd::RotateDeg && ( uTok == "deg" || uTok == "d" ) )
                toMm = 1.0;
            else
            {
                // Not a unit token — rewind so next loop parses it as another axis keyword (e.g. "ix5iy10")
                i = savePos;
            }
        }
        else
        {
            i = savePos;
        }

        const double valMm   = val * toMm;
        const double valUser = valMm / defaultToMm;

        switch( axisCmd )
        {
        case AxisCmd::RelX:
            out.hasRelX = true;
            out.relXMm += valMm;
            out.relXUser += valUser;
            break;
        case AxisCmd::RelY:
            out.hasRelY = true;
            out.relYMm += valMm;
            out.relYUser += valUser;
            break;
        case AxisCmd::AbsX:
            out.hasAbsX  = true;
            out.absXMm   = valMm;
            out.absXUser = valUser;
            break;
        case AxisCmd::AbsY:
            out.hasAbsY  = true;
            out.absYMm   = valMm;
            out.absYUser = valUser;
            break;
        case AxisCmd::RotateDeg:
            out.hasRotate = true;
            out.rotateDeg += val;
            break;
        }
        anyParsed = true;
    }

    out.ok = anyParsed;
    return out;
}

} // namespace lixteen::workbench
