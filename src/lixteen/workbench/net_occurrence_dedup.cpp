#include "lixteen/workbench/net_occurrence_dedup.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace lixteen::workbench
{

namespace
{

bool IsLabelKind(std::string_view aKind)
{
    return aKind == "net_label" || aKind == "global_label" || aKind == "hier_label";
}

bool IsLabelOrPortKind(std::string_view aKind)
{
    return IsLabelKind(aKind) || aKind == "sheet_pin";
}

std::string MakeSheetKey(const NetOccurrenceItem& aItem)
{
    const std::string& raw = !aItem.sheet_path.empty() ? aItem.sheet_path : aItem.file_path;
    return lixteen::util::ToLowerAscii(raw.empty() ? aItem.file_name : raw);
}

std::string MakeIslandKey(const NetOccurrenceItem& aItem)
{
    return MakeSheetKey(aItem) + "\x1f" +
           lixteen::util::ToLowerAscii(aItem.net_name) + "\x1f" +
           std::to_string(aItem.wire_island);
}

std::string ExtractPinNameFromDetail(std::string_view aDetail)
{
    const size_t openPos  = aDetail.rfind(" (");
    const size_t closePos = aDetail.rfind(')');
    if (openPos != std::string_view::npos && closePos != std::string_view::npos &&
        closePos > openPos + 2 && closePos + 1 == aDetail.size())
    {
        return std::string(aDetail.substr(openPos + 2, closePos - openPos - 2));
    }
    return {};
}

struct IslandSummary
{
    int         pin_count = 0;
    int         label_count = 0;
    int         power_count = 0;
    std::string folded_tokens;
};

struct PinGroupAccum
{
    size_t                   out_index = 0;
    std::vector<std::string> pin_nums;
    std::vector<std::string> pin_names;
};

std::string FormatMergedPinDetail(const std::string&              aRef,
                                  const std::vector<std::string>& aPinNums,
                                  const std::vector<std::string>& aPinNames)
{
    std::vector<std::string> sortedNums = aPinNums;
    std::sort(sortedNums.begin(), sortedNums.end(),
              [](const std::string& a, const std::string& b)
              {
                  return NaturalCompareAscii(a, b) < 0;
              });
    sortedNums.erase(std::unique(sortedNums.begin(), sortedNums.end()), sortedNums.end());

    std::string pinsText;
    if (sortedNums.size() <= 4)
    {
        for (size_t i = 0; i < sortedNums.size(); ++i)
        {
            if (i > 0)
            {
                pinsText.push_back(',');
            }
            pinsText += sortedNums[i];
        }
    }
    else
    {
        for (size_t i = 0; i < 3; ++i)
        {
            if (i > 0)
            {
                pinsText.push_back(',');
            }
            pinsText += sortedNums[i];
        }
        pinsText += " 等 " + std::to_string(sortedNums.size()) + " 脚";
    }

    std::string detail = aRef + "." + pinsText;
    if (aPinNames.size() == 1)
    {
        detail += " (" + aPinNames[0] + ")";
    }
    else if (aPinNames.size() == 2)
    {
        detail += " (" + aPinNames[0] + "/" + aPinNames[1] + ")";
    }
    else if (aPinNames.size() > 2)
    {
        detail += " (" + aPinNames[0] + "/" + aPinNames[1] + "…)";
    }
    return detail;
}

bool MatchesQuery(const NetOccurrenceItem& aItem,
                  const std::string&       aQueryLower,
                  bool                     aExactMatch)
{
    if (aQueryLower.empty())
    {
        return true;
    }
    if (aExactMatch)
    {
        return lixteen::util::ToLowerAscii(aItem.net_name) == aQueryLower;
    }
    std::string hay;
    hay.reserve(aItem.net_name.size() + aItem.detail.size() + aItem.ref.size() +
                aItem.sheet_title.size() + aItem.file_name.size() + aItem.search_extra.size() + 8);
    hay += aItem.net_name;
    hay.push_back(' ');
    hay += aItem.detail;
    hay.push_back(' ');
    hay += aItem.ref;
    hay.push_back(' ');
    hay += aItem.sheet_title;
    hay.push_back(' ');
    hay += aItem.file_name;
    if (!aItem.search_extra.empty())
    {
        hay.push_back(' ');
        hay += aItem.search_extra;
    }
    return lixteen::util::ToLowerAscii(hay).find(aQueryLower) != std::string::npos;
}

}  // namespace

int NetOccurrenceKindPriority(std::string_view aKind)
{
    if (aKind == "pin")          return 0;
    if (aKind == "sheet_pin")    return 1;
    if (aKind == "hier_label")   return 2;
    if (aKind == "global_label") return 3;
    if (aKind == "net_label")    return 4;
    if (aKind == "power_port")   return 5;
    return 6;
}

int NaturalCompareAscii(std::string_view aLhs, std::string_view aRhs)
{
    size_t i = 0;
    size_t j = 0;
    while (i < aLhs.size() && j < aRhs.size())
    {
        const unsigned char ca = static_cast<unsigned char>(aLhs[i]);
        const unsigned char cb = static_cast<unsigned char>(aRhs[j]);
        if (std::isdigit(ca) && std::isdigit(cb))
        {
            const size_t aStart = i;
            while (i < aLhs.size() && std::isdigit(static_cast<unsigned char>(aLhs[i])))
            {
                ++i;
            }
            const size_t bStart = j;
            while (j < aRhs.size() && std::isdigit(static_cast<unsigned char>(aRhs[j])))
            {
                ++j;
            }
            size_t aTrim = aStart;
            while (aTrim + 1 < i && aLhs[aTrim] == '0')
            {
                ++aTrim;
            }
            size_t bTrim = bStart;
            while (bTrim + 1 < j && aRhs[bTrim] == '0')
            {
                ++bTrim;
            }
            const size_t aLen = i - aTrim;
            const size_t bLen = j - bTrim;
            if (aLen != bLen)
            {
                return (aLen < bLen) ? -1 : 1;
            }
            const int cmp = aLhs.substr(aTrim, aLen).compare(aRhs.substr(bTrim, bLen));
            if (cmp != 0)
            {
                return (cmp < 0) ? -1 : 1;
            }
            // Tie-break on leading-zero length if numeric values are equal
            if ((i - aStart) != (j - bStart))
            {
                return ((i - aStart) < (j - bStart)) ? -1 : 1;
            }
        }
        else
        {
            const unsigned char la = static_cast<unsigned char>(std::tolower(ca));
            const unsigned char lb = static_cast<unsigned char>(std::tolower(cb));
            if (la != lb)
            {
                return (la < lb) ? -1 : 1;
            }
            ++i;
            ++j;
        }
    }
    if (i == aLhs.size() && j == aRhs.size())
    {
        return 0;
    }
    return (i == aLhs.size()) ? -1 : 1;
}

void SortNetOccurrences(std::vector<NetOccurrenceItem>& aItems)
{
    std::stable_sort(aItems.begin(), aItems.end(),
                     [](const NetOccurrenceItem& a, const NetOccurrenceItem& b)
                     {
                         const int netCmp = NaturalCompareAscii(a.net_name, b.net_name);
                         if (netCmp != 0) return netCmp < 0;
                         if (a.page_num != b.page_num) return a.page_num < b.page_num;
                         const int fileCmp = NaturalCompareAscii(a.file_name, b.file_name);
                         if (fileCmp != 0) return fileCmp < 0;
                         const int ka = NetOccurrenceKindPriority(a.kind);
                         const int kb = NetOccurrenceKindPriority(b.kind);
                         if (ka != kb) return ka < kb;
                         const int detCmp = NaturalCompareAscii(a.detail, b.detail);
                         if (detCmp != 0) return detCmp < 0;
                         if (a.x_iu != b.x_iu) return a.x_iu < b.x_iu;
                         return a.y_iu < b.y_iu;
                     });
}

NetOccurrenceFilterResult FilterAndDeduplicateNetOccurrences(
    const std::vector<NetOccurrenceItem>& aAll,
    NetOccurrenceKindFilter               aKindFilter,
    std::string_view                      aQuery,
    bool                                  aExactMatch,
    bool                                  aSmartMerge)
{
    NetOccurrenceFilterResult result;
    const std::string qLower = lixteen::util::ToLowerAscii(lixteen::util::TrimAscii(aQuery));

    if (!aSmartMerge)
    {
        for (const auto& raw : aAll)
        {
            if (aKindFilter == NetOccurrenceKindFilter::LabelsAndPorts &&
                !IsLabelOrPortKind(raw.kind))
            {
                continue;
            }
            if (aKindFilter == NetOccurrenceKindFilter::ComponentPins && raw.kind != "pin")
            {
                continue;
            }
            if (aKindFilter == NetOccurrenceKindFilter::PowerPorts && raw.kind != "power_port")
            {
                continue;
            }
            if (!MatchesQuery(raw, qLower, aExactMatch))
            {
                continue;
            }
            NetOccurrenceItem item = raw;
            item.folded_labels     = 0;
            item.folded_powers     = 0;
            item.merged_pin_count  = 1;
            item.search_extra.clear();
            result.items.push_back(std::move(item));
        }
        return result;
    }

    // 1. Summarize every physical wire island on each sheet for the active dataset.
    std::unordered_map<std::string, IslandSummary> islands;
    if (aKindFilter == NetOccurrenceKindFilter::All)
    {
        for (const auto& occ : aAll)
        {
            if (occ.wire_island < 0)
            {
                continue;
            }
            IslandSummary& sum = islands[MakeIslandKey(occ)];
            if (occ.kind == "pin")
            {
                ++sum.pin_count;
            }
            else if (IsLabelKind(occ.kind))
            {
                ++sum.label_count;
                if (!occ.detail.empty())
                {
                    sum.folded_tokens += " " + occ.detail;
                }
            }
            else if (occ.kind == "power_port")
            {
                ++sum.power_count;
                if (!occ.detail.empty())
                {
                    sum.folded_tokens += " " + occ.detail;
                }
            }
        }
    }

    // 2. Build deduplicated candidates (before query filtering) so parallel-pin merging
    //    and wire-island label folding are 100% consistent regardless of query order.
    std::vector<NetOccurrenceItem>         candidates;
    candidates.reserve(aAll.size());
    std::unordered_map<std::string, PinGroupAccum> pinGroups;
    std::unordered_map<std::string, int>           islandExtraLabelDupes;
    std::unordered_map<std::string, int>           islandExtraPowerDupes;
    std::unordered_set<std::string>                seenNonPinIslandKind;

    for (const auto& raw : aAll)
    {
        if (aKindFilter == NetOccurrenceKindFilter::LabelsAndPorts &&
            !IsLabelOrPortKind(raw.kind))
        {
            continue;
        }
        if (aKindFilter == NetOccurrenceKindFilter::ComponentPins && raw.kind != "pin")
        {
            continue;
        }
        if (aKindFilter == NetOccurrenceKindFilter::PowerPorts && raw.kind != "power_port")
        {
            continue;
        }

        const bool        hasIsland = (raw.wire_island >= 0);
        const std::string islandKey = hasIsland ? MakeIslandKey(raw) : std::string();

        // In "All" mode, fold local/global/hier labels & power ports that share a physical
        // wire island with one or more real component pins.
        if (aKindFilter == NetOccurrenceKindFilter::All && hasIsland)
        {
            const auto it = islands.find(islandKey);
            if (it != islands.end() && it->second.pin_count > 0)
            {
                if (IsLabelKind(raw.kind) || raw.kind == "power_port")
                {
                    continue;
                }
            }
        }

        // Merge parallel pins of the same component unit on the same physical wire island & net.
        if (raw.kind == "pin" && hasIsland && !raw.ref.empty())
        {
            const std::string unitKey = !raw.aux_uuid.empty() ? raw.aux_uuid : raw.ref;
            const std::string pKey    = islandKey + "\x1f" + unitKey;
            auto              it      = pinGroups.find(pKey);
            if (it == pinGroups.end())
            {
                NetOccurrenceItem item = raw;
                item.folded_labels     = 0;
                item.folded_powers     = 0;
                item.merged_pin_count  = 1;
                item.search_extra.clear();

                if (aKindFilter == NetOccurrenceKindFilter::All)
                {
                    const auto islIt = islands.find(islandKey);
                    if (islIt != islands.end())
                    {
                        item.folded_labels = islIt->second.label_count;
                        item.folded_powers = islIt->second.power_count;
                        item.search_extra  = islIt->second.folded_tokens;
                    }
                }

                PinGroupAccum acc;
                acc.out_index = candidates.size();
                if (!raw.pin_num.empty())
                {
                    acc.pin_nums.push_back(raw.pin_num);
                }
                const std::string pName = ExtractPinNameFromDetail(raw.detail);
                if (!pName.empty())
                {
                    acc.pin_names.push_back(pName);
                }
                candidates.push_back(std::move(item));
                pinGroups.emplace(pKey, std::move(acc));
            }
            else
            {
                PinGroupAccum&     acc  = it->second;
                NetOccurrenceItem& head = candidates[acc.out_index];
                ++head.merged_pin_count;
                if (!raw.pin_num.empty())
                {
                    acc.pin_nums.push_back(raw.pin_num);
                }
                const std::string pName = ExtractPinNameFromDetail(raw.detail);
                if (!pName.empty())
                {
                    if (std::find(acc.pin_names.begin(), acc.pin_names.end(), pName) ==
                        acc.pin_names.end())
                    {
                        acc.pin_names.push_back(pName);
                    }
                }
            }
            continue;
        }

        // Collapse duplicate same-kind labels/power symbols sitting on the exact same wire island.
        if (hasIsland && (IsLabelKind(raw.kind) || raw.kind == "power_port"))
        {
            const std::string dedupKey = islandKey + "\x1f" + raw.kind;
            if (!seenNonPinIslandKind.insert(dedupKey).second)
            {
                if (raw.kind == "power_port")
                {
                    ++islandExtraPowerDupes[islandKey];
                }
                else
                {
                    ++islandExtraLabelDupes[islandKey];
                }
                continue;
            }
        }

        NetOccurrenceItem item = raw;
        item.folded_labels     = 0;
        item.folded_powers     = 0;
        item.merged_pin_count  = 1;
        item.search_extra.clear();
        candidates.push_back(std::move(item));
    }

    // Finalize merged parallel-pin display details and searchable pin tokens
    for (const auto& [pKey, acc] : pinGroups)
    {
        (void)pKey;
        NetOccurrenceItem& head = candidates[acc.out_index];
        if (head.merged_pin_count > 1 && !acc.pin_nums.empty())
        {
            head.detail = FormatMergedPinDetail(head.ref, acc.pin_nums, acc.pin_names);
            for (const auto& pNum : acc.pin_nums)
            {
                head.search_extra += " " + head.ref + "." + pNum + " " + pNum;
            }
            for (const auto& pName : acc.pin_names)
            {
                head.search_extra += " " + pName;
            }
        }
    }

    // 3. Apply text query filter and compute accurate per-result folded statistics.
    std::unordered_set<std::string> countedPinIslands;
    std::unordered_set<std::string> countedNonPinIslands;
    for (auto& cand : candidates)
    {
        if (!MatchesQuery(cand, qLower, aExactMatch))
        {
            continue;
        }

        if (cand.merged_pin_count > 1)
        {
            result.merged_pin_extras += static_cast<size_t>(cand.merged_pin_count - 1);
        }

        if (cand.wire_island >= 0)
        {
            const std::string islandKey = MakeIslandKey(cand);
            if (aKindFilter == NetOccurrenceKindFilter::All && cand.kind == "pin")
            {
                if (countedPinIslands.insert(islandKey).second)
                {
                    result.folded_label_count += static_cast<size_t>(std::max(0, cand.folded_labels));
                    result.folded_power_count += static_cast<size_t>(std::max(0, cand.folded_powers));
                }
            }
            else if (IsLabelKind(cand.kind) || cand.kind == "power_port")
            {
                const std::string dk = islandKey + "\x1f" + cand.kind;
                if (countedNonPinIslands.insert(dk).second)
                {
                    if (cand.kind == "power_port")
                    {
                        auto it = islandExtraPowerDupes.find(islandKey);
                        if (it != islandExtraPowerDupes.end())
                        {
                            result.folded_power_count += static_cast<size_t>(it->second);
                        }
                    }
                    else
                    {
                        auto it = islandExtraLabelDupes.find(islandKey);
                        if (it != islandExtraLabelDupes.end())
                        {
                            result.folded_label_count += static_cast<size_t>(it->second);
                        }
                    }
                }
            }
        }

        result.items.push_back(std::move(cand));
    }

    result.folded_count =
        result.folded_label_count + result.folded_power_count + result.merged_pin_extras;
    return result;
}

}  // namespace lixteen::workbench
