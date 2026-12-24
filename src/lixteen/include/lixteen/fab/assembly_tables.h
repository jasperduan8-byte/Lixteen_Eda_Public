#pragma once

#include "lixteen/fab/fab_exporter.h"

namespace lixteen::fab
{
bool WriteBomXlsx(const std::filesystem::path& path, const std::vector<FabBomGroupRow>& rows,
                  FabVendorProfile profile, std::string* error = nullptr);

/// UTF-8 tab-separated text with the same coordinates and rotations as CSV.
std::string FormatCplTxt(const std::vector<FabComponentInput>& comps, FabVendorProfile profile,
                         bool smdOnly = false, bool excludeDnp = true);
} // namespace lixteen::fab
