#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{

struct NetOccurrenceItem
{
    std::string net_name;
    std::string kind;        // "net_label", "global_label", "hier_label", "power_port", "pin", "sheet_pin"
    std::string detail;      // e.g. "全局网络标签" or "U1.23 (PMID)"
    std::string ref;         // Component reference for "pin"
    std::string pin_num;     // Pin number for "pin"
    std::string sheet_path;
    std::string sheet_title;
    std::string file_path;
    std::string file_name;
    int         page_num = 1;
    std::string uuid;
    std::string aux_uuid;
    int         x_iu = 0;
    int         y_iu = 0;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
    int         wire_island = -1;     // Exact per-sheet physical wire island (-1 = unknown)

    // Derived presentation/search metadata populated during deduplication
    int         folded_labels = 0;    // Redundant labels folded on same physical wire island
    int         folded_powers = 0;    // Redundant power symbols folded on same physical wire island
    int         merged_pin_count = 1; // Parallel pins merged on same symbol unit + physical wire island
    std::string search_extra;         // Extra tokens (merged pins / folded label kinds) for search matching
};

enum class NetOccurrenceKindFilter
{
    All = 0,
    LabelsAndPorts,
    ComponentPins,
    PowerPorts
};

struct NetOccurrenceFilterResult
{
    std::vector<NetOccurrenceItem> items;
    size_t                         folded_count = 0;
    size_t                         folded_label_count = 0;
    size_t                         folded_power_count = 0;
    size_t                         merged_pin_extras = 0;
};

int  NetOccurrenceKindPriority(std::string_view aKind);
int  NaturalCompareAscii(std::string_view aLhs, std::string_view aRhs);
void SortNetOccurrences(std::vector<NetOccurrenceItem>& aItems);

NetOccurrenceFilterResult FilterAndDeduplicateNetOccurrences(
    const std::vector<NetOccurrenceItem>& aAll,
    NetOccurrenceKindFilter               aKindFilter,
    std::string_view                      aQuery,
    bool                                  aExactMatch,
    bool                                  aSmartMerge);

}  // namespace lixteen::workbench
