#include <lixteen/sch/sch_module_repeat_engine.h>

#include <algorithm>
#include <cctype>
#include <sstream>

namespace lixteen::sch
{
namespace
{

std::string ToUpperAscii( const std::string& aIn )
{
    std::string out;
    out.reserve( aIn.size() );
    for( unsigned char ch : aIn )
        out.push_back( static_cast<char>( std::toupper( ch ) ) );
    return out;
}

std::string TrimAscii( const std::string& aIn )
{
    size_t s = 0;
    while( s < aIn.size() && std::isspace( static_cast<unsigned char>( aIn[s] ) ) )
        ++s;
    size_t e = aIn.size();
    while( e > s && std::isspace( static_cast<unsigned char>( aIn[e - 1] ) ) )
        --e;
    return aIn.substr( s, e - s );
}

bool StartsWith( const std::string& aStr, const char* aPrefix )
{
    const size_t n = std::char_traits<char>::length( aPrefix );
    return aStr.size() >= n && aStr.compare( 0, n, aPrefix ) == 0;
}

bool EndsWith( const std::string& aStr, const char* aSuffix )
{
    const size_t n = std::char_traits<char>::length( aSuffix );
    return aStr.size() >= n && aStr.compare( aStr.size() - n, n, aSuffix ) == 0;
}

std::string EscapeToken( const std::string& aIn )
{
    std::string out;
    out.reserve( aIn.size() );
    for( char c : aIn )
    {
        if( c == ';' || c == ':' || c == '\\' )
            out.push_back( '\\' );
        out.push_back( c );
    }
    return out;
}

std::vector<std::string> SplitEscaped( const std::string& aIn, char aDelim )
{
    std::vector<std::string> parts;
    std::string              cur;
    bool                     esc = false;
    for( char c : aIn )
    {
        if( esc )
        {
            cur.push_back( c );
            esc = false;
            continue;
        }
        if( c == '\\' )
        {
            esc = true;
            continue;
        }
        if( c == aDelim )
        {
            parts.push_back( cur );
            cur.clear();
            continue;
        }
        cur.push_back( c );
    }
    parts.push_back( cur );
    return parts;
}

int ClampRepeatCount( int aCount )
{
    if( aCount < 1 )
        return 1;
    if( aCount > 64 )
        return 64;
    return aCount;
}

} // namespace


std::string RefRuleToString( ModuleRefRule aRule )
{
    switch( aRule )
    {
    case ModuleRefRule::Ch100:      return "ch100";
    case ModuleRefRule::Suffix:     return "suffix";
    case ModuleRefRule::Sequential: return "seq";
    }
    return "ch100";
}


ModuleRefRule ParseRefRule( const std::string& aStr )
{
    const std::string s = ToUpperAscii( TrimAscii( aStr ) );
    if( s == "SUFFIX" )
        return ModuleRefRule::Suffix;
    if( s == "SEQ" || s == "SEQUENTIAL" )
        return ModuleRefRule::Sequential;
    return ModuleRefRule::Ch100;
}


std::string NetSuffixToString( ModuleNetSuffix aSuffix )
{
    switch( aSuffix )
    {
    case ModuleNetSuffix::Underscore: return "underscore";
    case ModuleNetSuffix::Ch:         return "ch";
    case ModuleNetSuffix::Plain:      return "plain";
    }
    return "underscore";
}


ModuleNetSuffix ParseNetSuffix( const std::string& aStr )
{
    const std::string s = ToUpperAscii( TrimAscii( aStr ) );
    if( s == "CH" || s == "_CH" )
        return ModuleNetSuffix::Ch;
    if( s == "PLAIN" || s == "NUM" )
        return ModuleNetSuffix::Plain;
    return ModuleNetSuffix::Underscore;
}


ModulePortRole ClassifyPortNetRole( const std::string& aNetName, bool aIsPowerSymbol )
{
    if( aIsPowerSymbol )
        return ModulePortRole::Shared;

    const std::string u = ToUpperAscii( TrimAscii( aNetName ) );
    if( u.empty() )
        return ModulePortRole::Internal;

    // Power / Ground rails
    if( u[0] == '+' || u[0] == '-' )
        return ModulePortRole::Shared;

    static const char* const kSharedExact[] = {
        "GND", "AGND", "DGND", "PGND", "SGND", "CGND", "GND_ISO", "GNDA", "GNDD",
        "VSS", "AVSS", "DVSS", "VCC", "VDD", "AVCC", "AVDD", "DVCC", "DVDD",
        "VBUS", "VBAT", "VSYS", "VIN", "VOUT_SYS", "VREF", "AREF",
        "3V3", "5V", "12V", "24V", "1V8", "3.3V", "5.0V", "12.0V", "24.0V",
        "SCL", "SDA", "SCK", "SCLK", "MISO", "MOSI", "CANH", "CANL", "CAN_H", "CAN_L",
        "RST", "NRST", "RESET", "NRESET", "RST_N", "EN_ALL", "SYS_CLK", "MCLK", "CLK"
    };
    for( const char* tok : kSharedExact )
    {
        if( u == tok )
            return ModulePortRole::Shared;
    }

    if( StartsWith( u, "GND" ) || EndsWith( u, "_GND" ) || EndsWith( u, "GND" )
        || StartsWith( u, "VCC" ) || StartsWith( u, "VDD" ) || StartsWith( u, "VBUS" )
        || StartsWith( u, "VBAT" ) || StartsWith( u, "I2C_" ) || StartsWith( u, "SPI_CLK" )
        || StartsWith( u, "SPI_SCK" ) || StartsWith( u, "SPI_MISO" ) || StartsWith( u, "SPI_MOSI" ) )
    {
        return ModulePortRole::Shared;
    }

    return ModulePortRole::PerChannel;
}


std::string ExtractPortBaseAndSuffix( const std::string& aRawLabel, ModuleNetSuffix* aDetectedSuffix )
{
    const std::string s = TrimAscii( aRawLabel );
    if( s.empty() )
        return {};

    // Strip KiCad bus vector range if someone selected a bus label like "PWM_[1..8]" or "PWM_CH[1..8]"
    const size_t lbr = s.find( '[' );
    if( lbr != std::string::npos && s.find( ".." ) != std::string::npos && s.back() == ']' )
    {
        std::string pfx = s.substr( 0, lbr );
        const std::string uPfx = ToUpperAscii( pfx );
        if( uPfx.size() > 3 && uPfx.compare( uPfx.size() - 3, 3, "_CH" ) == 0 )
        {
            if( aDetectedSuffix )
                *aDetectedSuffix = ModuleNetSuffix::Ch;
            return pfx.substr( 0, pfx.size() - 3 );
        }
        if( !pfx.empty() && pfx.back() == '_' )
        {
            if( aDetectedSuffix )
                *aDetectedSuffix = ModuleNetSuffix::Underscore;
            return pfx.substr( 0, pfx.size() - 1 );
        }
        if( aDetectedSuffix )
            *aDetectedSuffix = ModuleNetSuffix::Plain;
        return pfx;
    }

    // Count trailing ASCII digits
    size_t digitStart = s.size();
    while( digitStart > 0 && std::isdigit( static_cast<unsigned char>( s[digitStart - 1] ) ) )
        --digitStart;

    if( digitStart > 0 && digitStart < s.size() )
    {
        const std::string head = s.substr( 0, digitStart );
        const std::string uHead = ToUpperAscii( head );

        // Pattern: PWM_CH1 -> base "PWM", suffix Ch
        if( uHead.size() > 3 && uHead.compare( uHead.size() - 3, 3, "_CH" ) == 0 )
        {
            if( aDetectedSuffix )
                *aDetectedSuffix = ModuleNetSuffix::Ch;
            return head.substr( 0, head.size() - 3 );
        }
        // Pattern: PWM_1 -> base "PWM", suffix Underscore
        if( head.size() > 1 && head.back() == '_' )
        {
            if( aDetectedSuffix )
                *aDetectedSuffix = ModuleNetSuffix::Underscore;
            return head.substr( 0, head.size() - 1 );
        }
        // Pattern: PWM1 -> base "PWM", suffix Plain (avoid stripping rails like 3V3)
        if( std::isalpha( static_cast<unsigned char>( head.back() ) ) && head.size() >= 2 )
        {
            if( aDetectedSuffix )
                *aDetectedSuffix = ModuleNetSuffix::Plain;
            return head;
        }
    }

    if( aDetectedSuffix )
        *aDetectedSuffix = ModuleNetSuffix::Underscore;
    return s;
}


std::string FormatChannelNetName( const std::string& aBase,
                                  ModuleNetSuffix    aSuffix,
                                  int                aStartIndex,
                                  int                aChannelOrdinal )
{
    const int chNum = aStartIndex + aChannelOrdinal;
    switch( aSuffix )
    {
    case ModuleNetSuffix::Underscore:
        return aBase + "_" + std::to_string( chNum );
    case ModuleNetSuffix::Ch:
        return aBase + "_CH" + std::to_string( chNum );
    case ModuleNetSuffix::Plain:
        return aBase + std::to_string( chNum );
    }
    return aBase + "_" + std::to_string( chNum );
}


std::string FormatBusVectorLabel( const std::string& aBase,
                                  ModuleNetSuffix    aSuffix,
                                  int                aStartIndex,
                                  int                aRepeatCount )
{
    const int n = ClampRepeatCount( aRepeatCount );
    if( n <= 1 )
        return FormatChannelNetName( aBase, aSuffix, aStartIndex, 0 );

    const int first = aStartIndex;
    const int last  = aStartIndex + n - 1;
    std::string pfx = aBase;
    if( aSuffix == ModuleNetSuffix::Underscore )
        pfx += "_";
    else if( aSuffix == ModuleNetSuffix::Ch )
        pfx += "_CH";
    return pfx + "[" + std::to_string( first ) + ".." + std::to_string( last ) + "]";
}


std::pair<std::string, int> SplitRefPrefixAndNumber( const std::string& aRef )
{
    const std::string s = TrimAscii( aRef );
    if( s.empty() )
        return { "U", 1 };

    // Handle RefDes with underscore suffix like "R1_1" -> prefix "R", base 1
    size_t prefixEnd = 0;
    while( prefixEnd < s.size() && !std::isdigit( static_cast<unsigned char>( s[prefixEnd] ) ) && s[prefixEnd] != '?' )
        ++prefixEnd;

    std::string prefix = s.substr( 0, prefixEnd );
    if( prefix.empty() )
        prefix = "U";

    size_t numEnd = prefixEnd;
    while( numEnd < s.size() && std::isdigit( static_cast<unsigned char>( s[numEnd] ) ) )
        ++numEnd;

    int num = 1;
    if( numEnd > prefixEnd )
    {
        try
        {
            num = std::stoi( s.substr( prefixEnd, numEnd - prefixEnd ) );
        }
        catch( ... )
        {
            num = 1;
        }
    }
    return { prefix, std::max( 1, num ) };
}


std::string ComputeChannelRefDes( const std::string&           aPrefix,
                                  int                          aSlotInPrefix,
                                  int                          aCountInPrefix,
                                  int                          aChannelOrdinal,
                                  int                          aStartIndex,
                                  ModuleRefRule                aRule,
                                  const std::set<std::string>& aReservedRefs )
{
    const std::string prefix = aPrefix.empty() ? "U" : aPrefix;
    const int         slot   = std::max( 1, aSlotInPrefix );
    const int         stride = std::max( 1, aCountInPrefix );
    const int         chNum  = aStartIndex + aChannelOrdinal;

    auto makeCandidate = [&]( int aOffset ) -> std::string
    {
        if( aRule == ModuleRefRule::Ch100 )
        {
            const int bank = ( aStartIndex <= 0 ? ( aChannelOrdinal + 1 ) : chNum ) + aOffset;
            return prefix + std::to_string( bank * 100 + slot );
        }
        if( aRule == ModuleRefRule::Suffix )
        {
            if( aOffset == 0 )
                return prefix + std::to_string( slot ) + "_" + std::to_string( chNum );
            return prefix + std::to_string( slot ) + "_" + std::to_string( chNum + aOffset );
        }
        // Sequential
        return prefix + std::to_string( aChannelOrdinal * stride + slot + aOffset );
    };

    for( int offset = 0; offset < 1000; ++offset )
    {
        const std::string cand = makeCandidate( offset );
        if( aReservedRefs.find( cand ) == aReservedRefs.end() )
            return cand;
    }
    return makeCandidate( 1000 );
}


std::string SerializePortSpecs( const std::vector<ModulePortSpec>& aPorts )
{
    std::ostringstream oss;
    bool               first = true;
    for( const auto& p : aPorts )
    {
        if( p.base_name.empty() )
            continue;
        if( !first )
            oss << ';';
        first = false;
        const char sideCh = ( p.side == ModulePortSide::Right ) ? 'R' : 'L';
        const char roleCh = ( p.role == ModulePortRole::Shared )
                                ? 'S'
                                : ( p.role == ModulePortRole::Internal ? 'I' : 'P' );
        oss << EscapeToken( p.base_name ) << ':' << sideCh << ':' << roleCh << ':' << ( p.is_power_symbol ? '1' : '0' );
    }
    return oss.str();
}


std::vector<ModulePortSpec> ParsePortSpecs( const std::string& aSerialized )
{
    std::vector<ModulePortSpec> out;
    if( TrimAscii( aSerialized ).empty() )
        return out;

    for( const std::string& entry : SplitEscaped( aSerialized, ';' ) )
    {
        if( TrimAscii( entry ).empty() )
            continue;
        const auto fields = SplitEscaped( entry, ':' );
        if( fields.empty() || TrimAscii( fields[0] ).empty() )
            continue;
        ModulePortSpec p;
        p.base_name      = TrimAscii( fields[0] );
        p.original_label = p.base_name;
        if( fields.size() >= 2 && !fields[1].empty() && ( fields[1][0] == 'R' || fields[1][0] == 'r' ) )
            p.side = ModulePortSide::Right;
        if( fields.size() >= 3 && !fields[2].empty() )
        {
            if( fields[2][0] == 'S' || fields[2][0] == 's' )
                p.role = ModulePortRole::Shared;
            else if( fields[2][0] == 'I' || fields[2][0] == 'i' )
                p.role = ModulePortRole::Internal;
            else
                p.role = ModulePortRole::PerChannel;
        }
        if( fields.size() >= 4 && !fields[3].empty() && fields[3][0] == '1' )
            p.is_power_symbol = true;
        out.push_back( std::move( p ) );
    }
    return out;
}


std::string SanitizeModuleSlug( const std::string& aModuleName )
{
    std::string out;
    for( unsigned char ch : aModuleName )
    {
        if( std::isalnum( ch ) || ch == '_' || ch == '-' )
            out.push_back( static_cast<char>( ch ) );
        else if( ch == ' ' || ch == '.' || ch == '/' || ch == '\\' )
            out.push_back( '_' );
    }
    while( !out.empty() && out.front() == '_' )
        out.erase( out.begin() );
    while( !out.empty() && out.back() == '_' )
        out.pop_back();

    if( out.empty() )
        out = "module_block";
    return out;
}


PlannedOuterBlock PlanOuterBlockGeometry( const RepeatModuleSpec& aSpec )
{
    const int64_t G = kSchGrid100MilIU;
    const int     n = ClampRepeatCount( aSpec.repeat_count );

    std::vector<const ModulePortSpec*> leftPorts;
    std::vector<const ModulePortSpec*> rightPorts;
    for( const auto& p : aSpec.ports )
    {
        if( p.role != ModulePortRole::PerChannel )
            continue;
        if( p.side == ModulePortSide::Right )
            rightPorts.push_back( &p );
        else
            leftPorts.push_back( &p );
    }

    const int maxSidePins = static_cast<int>( std::max( leftPorts.size(), rightPorts.size() ) );
    const int pinRows     = std::max( 2, maxSidePins );

    // Crisp compact proportions: width ~ 38.1 mm (1500 mil), height scales cleanly with pins.
    // Leaves generous centered room for the header pills and summary text inside the stacked card.
    const int64_t widthGrid  = 16; // 1600 mil = 40.64 mm
    const int64_t heightGrid = std::max<int64_t>( 9, static_cast<int64_t>( pinRows ) * 2 + 5 );

    PlannedOuterBlock plan;
    plan.width_iu  = widthGrid * G;
    plan.height_iu = heightGrid * G;

    const int64_t firstPinY = 4 * G;
    for( size_t i = 0; i < leftPorts.size(); ++i )
    {
        PlannedPinPos pin;
        pin.port_base = leftPorts[i]->base_name;
        pin.pin_name  = FormatBusVectorLabel( leftPorts[i]->base_name, aSpec.net_suffix, aSpec.start_index, n );
        pin.side      = ModulePortSide::Left;
        pin.x_iu      = 0;
        pin.y_iu      = firstPinY + static_cast<int64_t>( i ) * 2 * G;
        plan.pins.push_back( std::move( pin ) );
    }
    for( size_t i = 0; i < rightPorts.size(); ++i )
    {
        PlannedPinPos pin;
        pin.port_base = rightPorts[i]->base_name;
        pin.pin_name  = FormatBusVectorLabel( rightPorts[i]->base_name, aSpec.net_suffix, aSpec.start_index, n );
        pin.side      = ModulePortSide::Right;
        pin.x_iu      = plan.width_iu;
        pin.y_iu      = firstPinY + static_cast<int64_t>( i ) * 2 * G;
        plan.pins.push_back( std::move( pin ) );
    }

    return plan;
}


PlannedWrapperLayout PlanWrapperSheetLayout( const RepeatModuleSpec& aSpec )
{
    const int64_t G = kSchGrid100MilIU;
    const int     n = ClampRepeatCount( aSpec.repeat_count );

    std::vector<const ModulePortSpec*> leftPorts;
    std::vector<const ModulePortSpec*> rightPorts;
    for( const auto& p : aSpec.ports )
    {
        if( p.role != ModulePortRole::PerChannel )
            continue;
        if( p.side == ModulePortSide::Right )
            rightPorts.push_back( &p );
        else
            leftPorts.push_back( &p );
    }

    const int L = static_cast<int>( leftPorts.size() );
    const int R = static_cast<int>( rightPorts.size() );
    const int maxPins = std::max( 1, std::max( L, R ) );

    const int64_t originX = 16 * G; // 40.64 mm from left margin
    const int64_t originY = 12 * G; // 30.48 mm from top margin

    const int64_t childW  = 10 * G;
    const int64_t childH  = static_cast<int64_t>( maxPins + 2 ) * G;
    const int64_t rowStep = childH + 2 * G;

    const int64_t busPitch   = 3 * G;
    const int64_t leftBusCnt = std::max( 1, L );
    const int64_t childX     = originX + leftBusCnt * busPitch + 6 * G;
    const int64_t firstRowY  = originY + 4 * G;

    PlannedWrapperLayout layout;
    layout.child_sheets.reserve( static_cast<size_t>( n ) );

    for( int k = 0; k < n; ++k )
    {
        const int64_t cy = firstRowY + static_cast<int64_t>( k ) * rowStep;

        PlannedChildSheet cs;
        cs.channel_ordinal = k;
        cs.channel_number  = aSpec.start_index + k;
        cs.sheet_name      = "CH" + std::to_string( cs.channel_number );
        cs.x               = childX;
        cs.y               = cy;
        cs.w               = childW;
        cs.h               = childH;

        for( int i = 0; i < L; ++i )
        {
            const int64_t pinY = cy + static_cast<int64_t>( i + 1 ) * G;
            PlannedPinPos pp;
            pp.port_base = leftPorts[static_cast<size_t>( i )]->base_name;
            pp.pin_name  = leftPorts[static_cast<size_t>( i )]->base_name;
            pp.side      = ModulePortSide::Left;
            pp.x_iu      = childX;
            pp.y_iu      = pinY;
            cs.pins.push_back( pp );

            const std::string chNet = FormatChannelNetName( pp.port_base, aSpec.net_suffix, aSpec.start_index, k );
            const int64_t     busX  = originX + static_cast<int64_t>( i ) * busPitch;

            if( n >= 2 )
            {
                // Horizontal wire stub from bus entry end (busX + G, pinY) -> child sheet pin (childX, pinY)
                layout.wires.push_back( { busX + G, pinY, childX, pinY, false } );
                // 45-deg bus entry from vertical bus (busX, pinY - G) -> wire stub (busX + G, pinY)
                layout.bus_entries.push_back( { busX, pinY - G, G, G } );
                // Global SCH_LABEL on wire stub so MCU/Connector on any sheet connects seamlessly
                layout.labels.push_back( { chNet, childX - 2 * G, pinY, 0, false } );
            }
            else
            {
                // Single-channel: direct horizontal stub with both global SCH_LABEL and matching SCH_HIERLABEL
                layout.wires.push_back( { childX - 6 * G, pinY, childX, pinY, false } );
                layout.labels.push_back( { chNet, childX - 2 * G, pinY, 0, false } );
                layout.labels.push_back( { chNet, childX - 6 * G, pinY, 2, true } );
            }
        }

        for( int j = 0; j < R; ++j )
        {
            const int64_t pinY = cy + static_cast<int64_t>( j + 1 ) * G;
            PlannedPinPos pp;
            pp.port_base = rightPorts[static_cast<size_t>( j )]->base_name;
            pp.pin_name  = rightPorts[static_cast<size_t>( j )]->base_name;
            pp.side      = ModulePortSide::Right;
            pp.x_iu      = childX + childW;
            pp.y_iu      = pinY;
            cs.pins.push_back( pp );

            const std::string chNet = FormatChannelNetName( pp.port_base, aSpec.net_suffix, aSpec.start_index, k );
            const int64_t     busX  = childX + childW + 6 * G + static_cast<int64_t>( j ) * busPitch;

            if( n >= 2 )
            {
                // Horizontal wire stub from child sheet pin -> bus entry end (busX - G, pinY)
                layout.wires.push_back( { childX + childW, pinY, busX - G, pinY, false } );
                // 45-deg bus entry from vertical bus (busX, pinY - G) -> wire stub (busX - G, pinY)
                layout.bus_entries.push_back( { busX, pinY - G, -G, G } );
                // Global SCH_LABEL on wire stub
                layout.labels.push_back( { chNet, childX + childW + 2 * G, pinY, 0, false } );
            }
            else
            {
                layout.wires.push_back( { childX + childW, pinY, childX + childW + 6 * G, pinY, false } );
                layout.labels.push_back( { chNet, childX + childW + 2 * G, pinY, 0, false } );
                layout.labels.push_back( { chNet, childX + childW + 6 * G, pinY, 0, true } );
            }
        }

        layout.child_sheets.push_back( std::move( cs ) );
    }

    // Add vertical LAYER_BUS trunks + vector SCH_HIERLABEL headers for N >= 2
    if( n >= 2 )
    {
        const int64_t lastRowY = firstRowY + static_cast<int64_t>( n - 1 ) * rowStep;

        for( int i = 0; i < L; ++i )
        {
            const int64_t     busX   = originX + static_cast<int64_t>( i ) * busPitch;
            const int64_t     endY   = lastRowY + static_cast<int64_t>( i ) * G;
            const std::string busLbl = FormatBusVectorLabel(
                    leftPorts[static_cast<size_t>( i )]->base_name, aSpec.net_suffix, aSpec.start_index, n );
            layout.wires.push_back( { busX, originY, busX, endY, true } );
            layout.labels.push_back( { busLbl, busX, originY, 1, true } );
        }

        for( int j = 0; j < R; ++j )
        {
            const int64_t     busX   = childX + childW + 6 * G + static_cast<int64_t>( j ) * busPitch;
            const int64_t     endY   = lastRowY + static_cast<int64_t>( j ) * G;
            const std::string busLbl = FormatBusVectorLabel(
                    rightPorts[static_cast<size_t>( j )]->base_name, aSpec.net_suffix, aSpec.start_index, n );
            layout.wires.push_back( { busX, originY, busX, endY, true } );
            layout.labels.push_back( { busLbl, busX, originY, 1, true } );
        }
    }

    return layout;
}


ModuleConnectivityAudit AuditModuleConnectivity(
        const RepeatModuleSpec&          aSpec,
        const std::map<std::string, int>& aExternalNetUseCounts )
{
    ModuleConnectivityAudit res;
    const int               n = ClampRepeatCount( aSpec.repeat_count );
    res.total_channels        = n;

    std::vector<const ModulePortSpec*> perChPorts;
    for( const auto& p : aSpec.ports )
    {
        if( p.role == ModulePortRole::PerChannel && !p.base_name.empty() )
            perChPorts.push_back( &p );
    }

    std::set<std::string> seenChannelNets;
    std::vector<bool>     chClosed( static_cast<size_t>( n ), true );

    for( const ModulePortSpec* port : perChPorts )
    {
        for( int k = 0; k < n; ++k )
        {
            const std::string netName = FormatChannelNetName(
                    port->base_name, aSpec.net_suffix, aSpec.start_index, k );
            ++res.total_expected_nets;

            if( !seenChannelNets.insert( netName ).second )
                res.duplicate_nets.push_back( netName );

            auto it = aExternalNetUseCounts.find( netName );
            if( it != aExternalNetUseCounts.end() && it->second > 0 )
            {
                ++res.connected_nets;
            }
            else
            {
                chClosed[static_cast<size_t>( k )] = false;
                MissingChannelNet m;
                m.port_base       = port->base_name;
                m.channel_ordinal = k;
                m.channel_number  = aSpec.start_index + k;
                m.net_name        = netName;
                res.missing_nets.push_back( std::move( m ) );
            }
        }
    }

    for( bool ok : chClosed )
    {
        if( ok )
            ++res.closed_channels;
    }

    if( res.total_expected_nets == 0 )
    {
        res.summary_zh = "无独立信号端口（仅含共享电源/内部网络）";
    }
    else if( res.IsAllClosed() )
    {
        res.summary_zh = "全闭环 " + std::to_string( res.closed_channels ) + "/"
                         + std::to_string( res.total_channels ) + " 路";
    }
    else
    {
        std::ostringstream oss;
        oss << "漏连 " << res.missing_nets.size() << " 处";
        if( !res.missing_nets.empty() )
        {
            oss << " (";
            const size_t showN = std::min<size_t>( res.missing_nets.size(), 3 );
            for( size_t i = 0; i < showN; ++i )
            {
                if( i > 0 )
                    oss << ", ";
                oss << res.missing_nets[i].net_name;
            }
            if( res.missing_nets.size() > showN )
                oss << "...";
            oss << ")";
        }
        res.summary_zh = oss.str();
    }

    return res;
}


std::vector<FanoutAssignment> PlanExternalPinFanoutSequence(
        const std::string&           aPortBase,
        int                          aRepeatCount,
        int                          aStartIndex,
        ModuleNetSuffix              aSuffix,
        const std::set<std::string>& aAlreadyConnectedExternally,
        bool                         aOnlyMissing,
        int                          aPinStep,
        bool                         aReverseOrder )
{
    const int n    = ClampRepeatCount( aRepeatCount );
    const int step = std::max( 1, aPinStep );

    std::vector<FanoutAssignment> raw;
    raw.reserve( static_cast<size_t>( n ) );

    for( int k = 0; k < n; ++k )
    {
        const std::string net = FormatChannelNetName( aPortBase, aSuffix, aStartIndex, k );
        if( aOnlyMissing && aAlreadyConnectedExternally.count( net ) > 0 )
            continue;
        FanoutAssignment fa;
        fa.channel_ordinal = k;
        fa.channel_number  = aStartIndex + k;
        fa.net_name        = net;
        raw.push_back( std::move( fa ) );
    }

    if( aReverseOrder )
        std::reverse( raw.begin(), raw.end() );

    for( size_t i = 0; i < raw.size(); ++i )
        raw[i].pin_slot_offset = static_cast<int>( i ) * step;

    return raw;
}

} // namespace lixteen::sch
