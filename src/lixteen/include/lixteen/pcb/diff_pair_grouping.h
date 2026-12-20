#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lixteen::pcb
{

bool IsDiffPairDirectiveClassName(std::string_view aClassName);

// Match a differential pair net name suffix and compute its exact complement net name.
// Returns +1 for positive polarity, -1 for negative polarity, or 0 if not a diff-pair suffix.
int MatchDiffPairNetSuffix(std::string_view aNetName, std::string& aOutComplement);

struct DiffPairDirectiveInput
{
    std::string              net_name;
    std::vector<std::string> directive_classes;
};

struct ResolvedDiffPairGroup
{
    std::string pos_net;
    std::string neg_net;
    std::string group_class_name;
    double      target_ohms = 100.0;
    bool        from_explicit_nonstandard_pair = false;
};

std::vector<ResolvedDiffPairGroup> BuildDiffPairGroupsFromDirectives(
    const std::vector<std::string>&            aAllBoardNets,
    const std::vector<DiffPairDirectiveInput>& aDirectiveNets);

}  // namespace lixteen::pcb
