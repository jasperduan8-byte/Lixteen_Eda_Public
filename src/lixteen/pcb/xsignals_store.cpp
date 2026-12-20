#include "lixteen/pcb/xsignals_store.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>

namespace lixteen::pcb
{

std::filesystem::path XSignalsPathForBoardOrProject( const std::filesystem::path& aBoardOrProjPath )
{
    if( aBoardOrProjPath.empty() )
        return {};
    std::filesystem::path p = aBoardOrProjPath;
    p.replace_extension( ".lixteen_xsignals.json" );
    return p;
}

bool ParseXSignalGroupsJsonText( const std::string&             aJsonText,
                                 std::vector<XSignalGroupSpec>& aOutGroups )
{
    aOutGroups.clear();
    if( aJsonText.empty() )
        return false;

    const nlohmann::json root = nlohmann::json::parse( aJsonText, nullptr, false );
    if( root.is_discarded() || !root.is_object() || !root.contains( "groups" ) || !root["groups"].is_array() )
        return false;

    for( const auto& jg : root["groups"] )
    {
        if( !jg.is_object() )
            continue;
        XSignalGroupSpec g;
        g.group_name     = jg.value( "name", std::string( "Group" ) );
        g.tolerance_mm   = std::max( 0.01, jg.value( "tolerance_mm", 0.50 ) );
        g.bridge_passive = jg.value( "bridge_passive", true );
        g.include_via_z  = jg.value( "include_via_z", true );
        g.enable_drc     = jg.value( "enable_drc", true );
        g.max_vias       = jg.value( "max_vias", 0 );
        g.ref_index      = jg.value( "ref_index", -1 );

        if( jg.contains( "members" ) && jg["members"].is_array() )
        {
            for( const auto& jm : jg["members"] )
            {
                if( !jm.is_object() )
                    continue;
                XSignalMemberSpec m;
                m.name    = jm.value( "name", std::string() );
                m.src_ref = jm.value( "src_ref", std::string() );
                m.src_pad = jm.value( "src_pad", std::string() );
                m.dst_ref = jm.value( "dst_ref", std::string() );
                m.dst_pad = jm.value( "dst_pad", std::string() );
                if( jm.contains( "passives" ) && jm["passives"].is_array() )
                {
                    for( const auto& s : jm["passives"] )
                    {
                        if( s.is_string() )
                            m.series_passives.push_back( s.get<std::string>() );
                    }
                }
                if( jm.contains( "nets" ) && jm["nets"].is_array() )
                {
                    for( const auto& s : jm["nets"] )
                    {
                        if( s.is_string() )
                            m.net_chain.push_back( s.get<std::string>() );
                    }
                }
                g.members.push_back( std::move( m ) );
            }
        }
        aOutGroups.push_back( std::move( g ) );
    }
    return !aOutGroups.empty();
}

bool LoadXSignalGroupsJson( const std::filesystem::path&   aJsonPath,
                            std::vector<XSignalGroupSpec>& aOutGroups )
{
    aOutGroups.clear();
    if( aJsonPath.empty() )
        return false;
    std::error_code ec;
    if( !std::filesystem::exists( aJsonPath, ec ) )
        return false;

    std::ifstream ifs( aJsonPath, std::ios::binary );
    if( !ifs.is_open() )
        return false;
    std::string text( ( std::istreambuf_iterator<char>( ifs ) ), std::istreambuf_iterator<char>() );
    return ParseXSignalGroupsJsonText( text, aOutGroups );
}

double ComputeXSignalMemberLengthMm( const XSignalMemberSpec&                        aMember,
                                     const std::unordered_map<std::string, double>& aNetLengthMm )
{
    double total = 0.0;
    for( const std::string& net : aMember.net_chain )
    {
        auto it = aNetLengthMm.find( net );
        if( it != aNetLengthMm.end() && std::isfinite( it->second ) )
            total += std::max( 0.0, it->second );
    }
    return total;
}

XSignalTuningTarget ResolveXSignalTargetForNet( const std::vector<XSignalGroupSpec>&           aGroups,
                                                const std::string&                             aNetName,
                                                const std::unordered_map<std::string, double>& aNetLengthMm )
{
    XSignalTuningTarget out;
    if( aNetName.empty() )
        return out;

    for( const auto& g : aGroups )
    {
        if( g.members.empty() )
            continue;

        int matchedMemberIdx = -1;
        for( size_t mi = 0; mi < g.members.size(); ++mi )
        {
            for( const std::string& n : g.members[mi].net_chain )
            {
                if( n == aNetName )
                {
                    matchedMemberIdx = static_cast<int>( mi );
                    break;
                }
            }
            if( matchedMemberIdx >= 0 )
                break;
        }

        if( matchedMemberIdx < 0 )
            continue;

        // Determine reference total length: explicit ref_index or longest member in group
        double      refTotalMm = 0.0;
        std::string refName;
        if( g.ref_index >= 0 && static_cast<size_t>( g.ref_index ) < g.members.size() )
        {
            const auto& rm = g.members[static_cast<size_t>( g.ref_index )];
            refTotalMm     = ComputeXSignalMemberLengthMm( rm, aNetLengthMm );
            refName        = !rm.name.empty() ? rm.name : ( !rm.net_chain.empty() ? rm.net_chain.front() : g.group_name );
        }
        else
        {
            for( const auto& m : g.members )
            {
                const double lm = ComputeXSignalMemberLengthMm( m, aNetLengthMm );
                if( lm > refTotalMm )
                {
                    refTotalMm = lm;
                    refName    = !m.name.empty() ? m.name : ( !m.net_chain.empty() ? m.net_chain.front() : g.group_name );
                }
            }
        }

        if( refTotalMm <= 0.01 )
            continue;

        // Subtract other net hops in this member's chain so the remaining target applies directly to `aNetName`.
        const auto& myMember  = g.members[static_cast<size_t>( matchedMemberIdx )];
        double      otherHops = 0.0;
        for( const std::string& n : myMember.net_chain )
        {
            if( n == aNetName )
                continue;
            auto it = aNetLengthMm.find( n );
            if( it != aNetLengthMm.end() && std::isfinite( it->second ) )
                otherHops += std::max( 0.0, it->second );
        }

        const double targetForThisNet = std::max( 0.5, refTotalMm - otherHops );
        const double tol              = std::max( 0.01, g.tolerance_mm );

        out.found           = true;
        out.group_name      = g.group_name;
        out.ref_member_name = refName;
        out.other_hops_mm   = otherHops;
        out.tolerance_mm    = tol;
        out.target_opt_mm   = targetForThisNet;
        out.target_min_mm   = std::max( 0.0, targetForThisNet - tol );
        out.target_max_mm   = targetForThisNet + tol;
        return out;
    }

    return out;
}

}  // namespace lixteen::pcb
