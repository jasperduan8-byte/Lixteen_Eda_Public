#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_XSIGNALS_API
#elif defined(LIXTEEN_BUILD_KICAD_HOST)
#include <kicommon.h>
#define LIXTEEN_XSIGNALS_API KICOMMON_API
#else
#include <kicommon.h>
#define LIXTEEN_XSIGNALS_API KICOMMON_API
#endif

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace lixteen::pcb
{

struct XSignalMemberSpec
{
    std::string              name;
    std::string              src_ref;
    std::string              src_pad;
    std::string              dst_ref;
    std::string              dst_pad;
    std::vector<std::string> series_passives;
    std::vector<std::string> net_chain;
};

struct XSignalGroupSpec
{
    std::string                    group_name;
    double                         tolerance_mm   = 0.50;
    bool                           bridge_passive = true;
    bool                           include_via_z  = true;
    bool                           enable_drc     = true;
    int                            max_vias       = 0;
    int                            ref_index      = -1;
    std::vector<XSignalMemberSpec> members;
};

struct XSignalTuningTarget
{
    bool        found           = false;
    std::string group_name;
    std::string ref_member_name;
    double      target_opt_mm   = 0.0;
    double      target_min_mm   = 0.0;
    double      target_max_mm   = 0.0;
    double      tolerance_mm    = 0.50;
    double      other_hops_mm   = 0.0;
};

LIXTEEN_XSIGNALS_API std::filesystem::path XSignalsPathForBoardOrProject( const std::filesystem::path& aBoardOrProjPath );

LIXTEEN_XSIGNALS_API bool LoadXSignalGroupsJson( const std::filesystem::path&   aJsonPath,
                                                 std::vector<XSignalGroupSpec>& aOutGroups );

LIXTEEN_XSIGNALS_API bool ParseXSignalGroupsJsonText( const std::string&             aJsonText,
                                                      std::vector<XSignalGroupSpec>& aOutGroups );

// Compute total physical length of a single member across its net chain using board-measured net lengths.
LIXTEEN_XSIGNALS_API double ComputeXSignalMemberLengthMm( const XSignalMemberSpec&                        aMember,
                                                          const std::unordered_map<std::string, double>& aNetLengthMm );

// Resolve live interactive tuning target length for `aNetName` (including cross-passive net subtraction).
LIXTEEN_XSIGNALS_API XSignalTuningTarget ResolveXSignalTargetForNet( const std::vector<XSignalGroupSpec>&           aGroups,
                                                                     const std::string&                             aNetName,
                                                                     const std::unordered_map<std::string, double>& aNetLengthMm );

}  // namespace lixteen::pcb
