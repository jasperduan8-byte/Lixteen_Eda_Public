#pragma once
#include <string>
#include <string_view>

namespace lixteen::import
{
inline std::string ImportFolderName(std::string_view stem, unsigned index = 0)
{
    std::string name(stem.empty() ? "imported_project" : stem);
    name += "_ViaLeap";
    if (index)
        name += "_" + std::to_string(index);
    return name;
}

// Each scanner already case-folds the directory basename. Keep legacy output
// trees out of recursive source discovery, including numbered duplicates.
inline bool IsImportFolderName(std::string_view lower)
{
    if (lower.find("_lixteen_kicad") != std::string_view::npos)
        return true;
    const auto pos = lower.find_last_of('_');
    if (pos != lower.npos && pos + 1 < lower.size()
        && lower.find_first_not_of("0123456789", pos + 1) == lower.npos)
        lower = lower.substr(0, pos);
    return lower.ends_with("_vialeap");
}
} // namespace lixteen::import
