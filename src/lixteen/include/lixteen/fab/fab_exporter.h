#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::library
{
class PartsDatabase;
}

namespace lixteen::fab
{

enum class FabVendorProfile
{
    Jlcpcb,
    Generic,
};

/// Component input collected from KiCad BOARD (coordinates in KiCad Y-down mm relative to export origin).
struct FabComponentInput
{
    std::string ref;
    std::string value;
    std::string footprint;
    std::string lcsc_part;
    std::string mpn;
    std::string layer          = "F.Cu";  ///< "F.Cu" | "B.Cu"
    double      x_mm           = 0.0;     ///< KiCad board X (right-positive, mm)
    double      y_mm           = 0.0;     ///< KiCad board Y (down-positive, mm; FormatCplCsvUtf8Bom negates Y)
    double      rotation_deg   = 0.0;
    bool        is_smd         = false;
    bool        is_tht         = false;
    bool        dnp            = false;
    bool        exclude_from_bom = false;
    bool        exclude_from_pos = false;
    std::string manufacturer;
    std::string specs;
    double      unit_price_cny = 0.0;
    int         lcsc_stock     = -1;   ///< <0 = unknown
    std::string datasheet_url;
    std::string purchase_url;
};

struct FabBomGroupRow
{
    std::vector<std::string> designators;
    std::string              value;
    std::string              footprint_display;
    std::string              lcsc_part;
    std::string              mpn;
    std::string              manufacturer;
    std::string              specs;
    int                      quantity       = 0;
    double                   unit_price_cny = 0.0;
    int                      lcsc_stock     = -1;
    std::string              datasheet_url;
    std::string              purchase_url;
    bool                     merged_density_variants = false; ///< true when HD and non-HD footprints merged into one row
};

FabVendorProfile ParseVendorProfile(std::string_view profile_str) noexcept;
std::string_view VendorProfileSlug(FabVendorProfile profile) noexcept;

/// Natural alphanumeric comparator for reference designators (e.g. R1 < R2 < R10).
int CompareNaturalDesignator(std::string_view a, std::string_view b) noexcept;

/// Groups BOM lines sorted naturally, excluding DNP / virtual (#) / non-BOM parts.
std::vector<FabBomGroupRow> BuildNormalizedBomRows(
    const std::vector<FabComponentInput>& comps,
    FabVendorProfile profile,
    bool exclude_dnp = true);

/// Enriches missing LCSC/MPN/Manufacturer/Specs and canonical footprint from unified PartsDatabase.
int EnrichBomInputsFromDatabase(
    std::vector<FabComponentInput>& comps,
    const lixteen::library::PartsDatabase& db,
    bool normalize_footprint_code = true);

/// Formats normalized BOM CSV with UTF-8 BOM for JLCPCB SMT or generic PCB/PCBA houses.
std::string FormatBomCsvUtf8Bom(
    const std::vector<FabBomGroupRow>& rows,
    FabVendorProfile profile);

/// Formats Pick-and-Place CPL CSV with UTF-8 BOM (converts KiCad Y-down y_mm to CAD Y-up Mid Y = -y_mm).
std::string FormatCplCsvUtf8Bom(
    const std::vector<FabComponentInput>& comps,
    FabVendorProfile profile,
    bool smd_only = false,
    bool exclude_dnp = true);

/// Standard IEEE 802.3 CRC-32 ("123456789" -> 0xCBF43926).
std::uint32_t ComputeCrc32(std::string_view data) noexcept;

/// Writes a valid PKZIP 2.0 archive (STORE + real CRC-32 + UTF-8 filename flag) from (archive_rel_path, bytes).
bool WriteZipArchive(
    const std::filesystem::path& zip_path,
    const std::vector<std::pair<std::string, std::string>>& files,
    std::string* out_err = nullptr);

}  // namespace lixteen::fab
