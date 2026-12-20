#pragma once

#include "lixteen/agent/sch_synthesis.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{

/// Single row in the tabular symbol editor / CSV-clipboard importer.
struct TabularPinRow
{
    std::string number;
    std::string name;
    std::string electrical_type = "passive";  ///< KiCad electrical type
    std::string side            = "auto";     ///< auto | left | right | top | bottom
    std::string group;                        ///< Auto-assigned or user functional group (Power/GND/Clock/USB/I2C/SPI/UART/GPIO/Diff/NC)
    std::string description;
    bool        is_diff_pair    = false;
    std::string diff_base_name;               ///< Canonical pair root if part of a differential pair
    char        diff_polarity   = 0;          ///< '+' or '-' or 0
    int         unit            = 1;          ///< Multi-unit partition index (1=Unit A, 2=Unit B, ...)
};

struct PinTableParseResult
{
    bool                       ok = false;
    std::vector<TabularPinRow> pins;
    int                        skipped_rows = 0;
    int                        detected_diff_pairs = 0;
    std::string                detected_delimiter;  ///< "CSV" | "TSV" | "PIPE" | "SPACE"
    std::vector<std::string>   warnings;
};

/// Grouping layout policy when automatically placing pins onto symbol sides.
enum class PinArrangementStyle : int
{
    PowerTopGndBottom = 0,  ///< Power on Top, GND on Bottom, Control/Input Left, Output/GPIO Right (classic IC)
    LeftRightOnly     = 1   ///< Power Top-Left, GND Bottom-Left, Interfaces/GPIO balanced Left/Right (wide datasheet IC)
};

struct SymbolTableSpec
{
    std::string                symbol_name;
    std::string                reference_prefix = "U";
    std::string                default_value;
    std::string                footprint_fpid;
    std::string                mpn;
    std::string                lcsc_part;
    std::string                manufacturer;
    std::string                datasheet_url;
    std::string                description;
    std::string                specs;
    std::string                category = "power_ic";
    PinArrangementStyle        arrangement              = PinArrangementStyle::LeftRightOnly;
    bool                       auto_partition_units     = true;  ///< Automatically split large (>64-pin) chips into logical multi-units
    std::vector<std::string>   unit_names;
    std::vector<TabularPinRow> pins;
    std::size_t                auto_partition_threshold = 65;    ///< Configurable pin-count threshold (>64 pins by default; <=64 stays compact single-unit)
    std::string                pin_die_map_json;                 ///< Optional serialized LX_PinDieMap JSON (chip internal package length/delay)
};

struct SymbolPreviewPin
{
    std::string number;
    std::string name;
    std::string electrical_type;
    std::string side;
    std::string group;
    bool        is_diff_pair = false;
    double      x_mm = 0.0;        ///< Pin tip X (mm, schematic Y-down)
    double      y_mm = 0.0;        ///< Pin tip Y (mm, schematic Y-down)
    double      body_x_mm = 0.0;   ///< Pin body attachment X
    double      body_y_mm = 0.0;   ///< Pin body attachment Y
};

struct SymbolPreviewGeometry
{
    double                        body_w_mm = 20.32;
    double                        body_h_mm = 25.40;
    int                           left_count   = 0;
    int                           right_count  = 0;
    int                           top_count    = 0;
    int                           bottom_count = 0;
    int                           diff_pair_count = 0;
    std::vector<SymbolPreviewPin> pins;
};

/// Parses CSV, TSV (Excel/WPS copy-paste), Markdown pipe tables, or datasheet whitespace tables.
PinTableParseResult ParsePinTableText(std::string_view raw_text);

/// Serializes pin rows back to clean CSV (for editing/copying).
std::string FormatPinTableCsv(const std::vector<TabularPinRow>& pins);

/// Classifies pins into functional groups (Power, GND, Clock/Reset, DiffPairs, USB/I2C/SPI/UART/SWD, GPIO, NC)
/// and deterministically arranges them onto left/right/top/bottom sides keeping diff pairs adjacent.
std::vector<TabularPinRow> AutoGroupAndArrangePins(
    const std::vector<TabularPinRow>& input_pins,
    PinArrangementStyle               style = PinArrangementStyle::PowerTopGndBottom,
    bool                              respect_explicit_sides = false);

/// Returns ready-to-use datasheet pin table presets (e.g., "mcu_32", "buck_24", "usbc_16", "opamp_8").
SymbolTableSpec MakePresetSymbolTableSpec(std::string_view preset_id);

/// Converts a SymbolTableSpec into a KiCad 10 `.kicad_sym` SynthSymbolSpec + live 2D preview geometry.
agent::SynthSymbolSpec BuildSynthSymbolSpecFromTable(
    const SymbolTableSpec& spec,
    SymbolPreviewGeometry* out_preview = nullptr);

/// Writes/upserts the generated symbol into `sym_lib_path` (creating the `.kicad_sym` file if needed)
/// with complete BOM/Footprint/LCSC/MPN/Manufacturer/Datasheet properties embedded inside the symbol.
bool WriteTabularSymbolToKiCadLib(
    const std::filesystem::path& sym_lib_path,
    const SymbolTableSpec&       spec,
    std::string*                 out_symbol_name = nullptr,
    std::string*                 out_error       = nullptr);

}  // namespace lixteen::library
