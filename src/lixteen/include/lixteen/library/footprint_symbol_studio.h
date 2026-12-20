#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{

// ============================================================================
// 1. One-Pad Multi-Side Smart Pad Array Engine (Single / Dual / Quad / BGA / Circular)
// ============================================================================

enum class PadArrayMode : int
{
    SingleRow = 0,  ///< Single linear row/column step-and-repeat
    DualRow   = 1,  ///< SOP / SOIC / TSSOP / Dual-row header (both sides in 1 step)
    QuadSide  = 2,  ///< QFN / LQFP / PLCC (all 4 sides + auto 90deg + optional EP in 1 step)
    BgaGrid   = 3,  ///< JEDEC BGA ball grid (auto-skips I/O/Q/S/X/Z + depopulation)
    Circular  = 4   ///< Polar / circular ring array
};

enum class DualRowNumbering : int
{
    CounterClockwiseIC = 0,  ///< IC standard: left 1..N top-down, right N+1..2N bottom-up
    OddEvenConnector   = 1   ///< Pin header / connector: left 1,3,5..., right 2,4,6...
};

struct PadArraySpec
{
    PadArrayMode     mode              = PadArrayMode::DualRow;
    DualRowNumbering dual_numbering    = DualRowNumbering::CounterClockwiseIC;
    int              count_primary     = 4;     ///< Left/right pins per side, or BGA rows, or total count for Single/Circular
    int              count_secondary   = 4;     ///< Top/bottom pins per side (Quad), or BGA columns
    double           pitch_x_mm        = 1.27;  ///< Pitch along X (mm)
    double           pitch_y_mm        = 1.27;  ///< Pitch along Y (mm)
    double           span_x_mm         = 5.40;  ///< Center-to-center left/right span (mm)
    double           span_y_mm         = 5.40;  ///< Center-to-center top/bottom span (mm)
    double           master_w_mm       = 1.50;  ///< Master pad width (mm)
    double           master_h_mm       = 0.62;  ///< Master pad height (mm)
    double           master_drill_mm   = 0.0;   ///< Drill diameter (>0 for THT)
    double           roundrect_ratio   = 0.25;  ///< Corner radius ratio for SMD roundrect
    double           circular_radius_mm = 3.0;  ///< Radius for Circular mode
    double           start_angle_deg   = 0.0;   ///< Start angle for Circular mode
    int              start_number      = 1;     ///< Starting numeric pad index
    int              number_step       = 1;     ///< Step for SingleRow / Circular
    bool             single_horizontal = false; ///< True=horizontal row, False=vertical column
    bool             auto_rotate_quad  = true;  ///< Rotate top/bottom pads 90deg in QuadSide mode
    bool             auto_center_origin = true; ///< Center generated array around (0, 0)
    bool             add_center_ep     = false; ///< Add center thermal exposed pad (QuadSide)
    double           ep_width_mm       = 0.0;   ///< 0 = auto compute from span
    double           ep_height_mm      = 0.0;   ///< 0 = auto compute from span
    bool             ep_segmented_paste = true; ///< Generate segmented paste ratio metadata for EP
    double           ep_paste_coverage = 0.62;  ///< Target paste area coverage (0.50..0.70)
    std::string      ep_pin_number     = "EP";  ///< Number assigned to thermal pad (or numeric N+1)
    std::set<std::string> depopulated_balls;    ///< BGA ball labels to skip (e.g., "C3", "D4")
};

struct GeneratedArrayPad
{
    std::string number;
    double      x_mm        = 0.0;
    double      y_mm        = 0.0;
    double      w_mm        = 0.6;
    double      h_mm        = 0.6;
    double      drill_mm    = 0.0;
    double      angle_deg   = 0.0;
    bool        is_round    = false;  ///< Circle (e.g., BGA ball)
    bool        is_ep       = false;  ///< Thermal exposed pad
    bool        is_master   = false;
};

struct EpStencilAperture
{
    double x_mm = 0.0;
    double y_mm = 0.0;
    double w_mm = 0.0;
    double h_mm = 0.0;
};

struct EpThermalVia
{
    double x_mm     = 0.0;
    double y_mm     = 0.0;
    double drill_mm = 0.25;
    double pad_mm   = 0.50;
};

struct EpStencilPlan
{
    int                            grid_cols        = 0;
    int                            grid_rows        = 0;
    double                         actual_coverage  = 0.0;
    std::vector<EpStencilAperture> paste_apertures;
    std::vector<EpThermalVia>      thermal_vias;
};

struct PadArrayResult
{
    bool                           ok = false;
    std::string                    error;
    std::vector<GeneratedArrayPad> pads;
    EpStencilPlan                  ep_plan;
    double                         min_x_mm            = 0.0;
    double                         max_x_mm            = 0.0;
    double                         min_y_mm            = 0.0;
    double                         max_y_mm            = 0.0;
    double                         estimated_bridge_mm = 0.0;
};

/// Returns the JEDEC BGA row letter for 0-based index (skips I, O, Q, S, X, Z).
std::string JedecBgaRowLabel(int aRowIndex);

/// Generates a complete multi-side or grid pad array from a single master pad specification.
PadArrayResult GenerateMultiSidePadArray(const PadArraySpec& aSpec);

/// Generates segmented solder paste windows (50%-70%) and thermal vias for an exposed thermal pad.
EpStencilPlan GenerateEpStencilAndVias(double aEpWidthMm,
                                       double aEpHeightMm,
                                       double aTargetCoverage = 0.62,
                                       bool   aIncludeVias    = true,
                                       double aViaPitchMm     = 1.00,
                                       double aViaDrillMm     = 0.25,
                                       double aViaPadMm       = 0.50);

// ============================================================================
// 2. Reusable Named Padstack Presets & Solder Mask Bridge Calculator
// ============================================================================

struct PadstackPreset
{
    std::string id;
    std::string display_name;
    std::string category;               ///< "SMD" | "QFN" | "BGA" | "PTH" | "Slot" | "ThermalVia"
    double      width_mm         = 0.28;
    double      height_mm        = 0.85;
    double      drill_w_mm       = 0.0;
    double      drill_h_mm       = 0.0; ///< > drill_w_mm for oval slotted hole
    bool        is_circle        = false;
    bool        is_tht           = false;
    double      roundrect_ratio  = 0.25;
    double      mask_margin_mm   = 0.05; ///< NSMD positive solder mask expansion per side
    double      paste_ratio      = 1.0;  ///< 1.0 = 100%, 0.62 = 62%
    double      ref_pitch_mm     = 0.50;
};

/// Returns built-in curated reusable padstack templates.
std::vector<PadstackPreset> BuiltinPadstackPresets();

/// Computes solder mask bridge width between adjacent pads: pitch - pad_width - 2*mask_margin.
double ComputeSolderMaskBridgeMm(double aPitchMm, double aPadWidthMm, double aMaskMarginPerSideMm);

// ============================================================================
// 3. Footprint Standardization: Silkscreen Clip, Courtyard/Fab, Density, Dims & LRC
// ============================================================================

struct Rect2D
{
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
};

struct Segment2D
{
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
};

enum class FootprintDensityLevel : int
{
    HighDensity = 0,  ///< _HD (compact pads, +0.15mm courtyard)
    Nominal     = 1,  ///< _N  (standard IPC nominal, +0.25mm courtyard)
    HandSolder  = 2   ///< _M  (extended toe/heel, +0.40mm courtyard)
};

enum class OriginPolicy : int
{
    SmdCenterThtPin1 = 0,  ///< Recommended: SMD -> pad centroid, THT -> Pin 1
    AlwaysPadCenter  = 1,
    AlwaysPin1       = 2
};

struct FootprintStandardizeConfig
{
    double                silk_line_width_mm         = 0.10;
    double                silk_pad_clearance_mm      = 0.15;
    double                min_solder_mask_bridge_mm  = 0.08;
    double                courtyard_margin_n_mm      = 0.25;
    double                courtyard_margin_hd_mm     = 0.15;
    double                courtyard_margin_m_mm      = 0.40;
    double                courtyard_line_width_mm    = 0.05;
    double                fab_line_width_mm          = 0.10;
    double                ref_text_size_mm           = 0.80;
    double                ref_text_thickness_mm      = 0.12;
    FootprintDensityLevel density                    = FootprintDensityLevel::Nominal;
    OriginPolicy          origin_policy              = OriginPolicy::SmdCenterThtPin1;
};

struct PadGeometryInfo
{
    std::string number;
    double      x_mm        = 0.0;
    double      y_mm        = 0.0;
    double      w_mm        = 0.0;
    double      h_mm        = 0.0;
    double      drill_mm    = 0.0;
    double      mask_exp_mm = 0.05;
    bool        is_tht      = false;
    bool        is_ep       = false;
};

struct FootprintMetricsSummary
{
    int    pad_count          = 0;
    bool   is_tht_dominant    = false;
    double outer_span_x_mm    = 0.0;  ///< Zx (outer pad edge to outer pad edge)
    double outer_span_y_mm    = 0.0;  ///< Zy
    double inner_gap_x_mm     = 0.0;  ///< Gx (inner pad gap across X)
    double inner_gap_y_mm     = 0.0;  ///< Gy
    double min_pitch_mm       = 0.0;  ///< e
    double min_pad_gap_mm     = 0.0;  ///< copper-to-copper edge gap
    double min_mask_bridge_mm = 0.0;  ///< solder mask dam width
    double centroid_x_mm      = 0.0;
    double centroid_y_mm      = 0.0;
    double pin1_x_mm          = 0.0;
    double pin1_y_mm          = 0.0;
    Rect2D pad_bounds;
    Rect2D recommended_courtyard;
    Rect2D recommended_fab;
};

struct StudioRuleFinding
{
    enum class Severity : int
    {
        Ok      = 0,
        Warning = 1,
        Error   = 2
    };

    Severity    severity = Severity::Ok;
    std::string code;
    std::string title;
    std::string detail;
};

/// Clips silkscreen line segments against pad keepout boxes (expanded by clearance),
/// returning clean surviving sub-segments that never overlap pads.
std::vector<Segment2D> ClipSilkSegmentsAgainstPads(
    const std::vector<Segment2D>&       aSilkSegments,
    const std::vector<PadGeometryInfo>& aPads,
    double                              aClearanceMm = 0.15,
    double                              aMinRemainLenMm = 0.12);

/// Computes recommended origin shift (dx, dy) to move footprint geometry so target anchor becomes (0, 0).
void ComputeRecommendedOriginShift(const std::vector<PadGeometryInfo>& aPads,
                                   OriginPolicy                        aPolicy,
                                   double&                             aOutShiftXMm,
                                   double&                             aOutShiftYMm);

/// Computes live dimension overlay metrics (Z, G, e, solder mask bridge, courtyard, fab).
FootprintMetricsSummary ComputeFootprintMetrics(const std::vector<PadGeometryInfo>& aPads,
                                                const FootprintStandardizeConfig&   aCfg = {});

/// Computes pad scale factors (widthScale, lengthScale, courtyardMarginMm) when switching density.
void GetDensityScalingFactors(FootprintDensityLevel aFrom,
                              FootprintDensityLevel aTo,
                              double&               aOutWidthFactor,
                              double&               aOutLengthFactor,
                              double&               aOutCourtyardMarginMm);

/// Runs deterministic 10-rule Footprint Studio LRC check.
std::vector<StudioRuleFinding> RunFootprintStudioLrc(
    const std::vector<PadGeometryInfo>& aPads,
    const std::vector<Segment2D>&       aSilkSegments,
    bool                                aHasCourtyard,
    bool                                aHasFabOutline,
    bool                                aHasPin1Marker,
    bool                                aHasEpSegmentedPaste,
    double                              aMaxSilkLineWidthMm,
    const FootprintStandardizeConfig&   aCfg = {});

// ============================================================================
// 4. Symbol Batch Pin Generator, Excel (.xlsx/.csv) Diff Updater & Pin-to-Die Map
// ============================================================================

struct SymbolPinRecord
{
    std::string number;                        ///< Pin number or BGA ball (e.g. "A1", "12")
    std::string name;                          ///< Pin signal name (prefix ~ for active-low)
    std::string electrical_type = "passive";   ///< input | output | bidirectional | power_in | power_out | passive | free | no_connect
    std::string side            = "L";         ///< L | R | T | B
    std::string group;                         ///< Power | GND | Clock | Ctrl | Bus | Diff | GPIO | ...
    int         unit            = 1;           ///< 1-based Unit index
    double      x_mm            = 0.0;
    double      y_mm            = 0.0;
    double      length_mm       = 2.54;        ///< 100 mil standard
    bool        active_low      = false;
    double      die_length_mm   = 0.0;         ///< Internal chip package bond-wire/substrate length (mm)
    double      die_delay_ps    = 0.0;         ///< Internal chip package flight delay (ps)
};

struct BatchPinPlaceSpec
{
    std::string              name_prefix      = "DDR4_DQ";
    int                      range_start      = 0;
    int                      range_end        = 7;
    std::vector<std::string> explicit_numbers; ///< Optional BGA ball list ("F1","F2",...); falls back to numeric start_number
    int                      start_number     = 1;
    int                      number_step      = 1;
    std::string              electrical_type  = "bidirectional";
    std::string              side             = "R";          ///< L | R | T | B
    int                      unit             = 1;
    bool                     diff_pair_mode   = false;        ///< Generates _P and _N pairs per index
    double                   grid_step_mm     = 2.54;         ///< 100 mil standard
    double                   pin_length_mm    = 2.54;         ///< 100 mil standard
};

/// Generates a batch of 100mil-aligned symbol pins from template spec (with optional BGA balls & diff pairs).
std::vector<SymbolPinRecord> GenerateBatchSymbolPins(const BatchPinPlaceSpec& aSpec);

/// Reads a real `.xlsx` (OOXML zip) OR `.csv` / `.tsv` / `.txt` file into normalized TSV text.
bool ReadTabularFileToText(const std::filesystem::path& aPath,
                           std::string&                 aOutText,
                           std::string*                 aOutError = nullptr);

/// Exports existing symbol pins to a clean CSV template (Ball/Pin, PinName, Type, Side, Unit, DieLength_mm, DieDelay_ps).
std::string ExportSymbolPinsToCsv(const std::vector<SymbolPinRecord>& aPins);

enum class PinDiffStatus : int
{
    Unchanged = 0,
    Modified  = 1,
    Added     = 2,
    KeptOnly  = 3   ///< Present in existing symbol, absent from incoming Excel (kept safely by default)
};

struct SymbolPinDiffRow
{
    PinDiffStatus   status = PinDiffStatus::Unchanged;
    std::string     number;
    SymbolPinRecord before;
    SymbolPinRecord after;
    std::string     summary;
};

struct SymbolExcelDiffResult
{
    bool                          ok = false;
    std::string                   error;
    int                           modified_count  = 0;
    int                           added_count     = 0;
    int                           kept_count      = 0;
    int                           unchanged_count = 0;
    std::vector<SymbolPinDiffRow> rows;
};

/// Parses Excel/CSV/TSV pin definition text and computes a safe diff matched by Pin#/BGA Ball ID.
SymbolExcelDiffResult ComputeSymbolPinExcelDiff(const std::vector<SymbolPinRecord>& aExistingPins,
                                                std::string_view                    aTabularText);

/// Applies a computed Excel diff to existing symbol pins (never deletes KeptOnly pins unless aRemoveMissing=true).
std::vector<SymbolPinRecord> ApplySymbolPinExcelDiff(const std::vector<SymbolPinRecord>& aExistingPins,
                                                     const SymbolExcelDiffResult&        aDiff,
                                                     bool                                aAddNewPins    = true,
                                                     bool                                aRemoveMissing = false);

// ============================================================================
// 5. Chip Internal Pin-to-Die Package Length / Delay (Symbol -> PCB Sync)
// ============================================================================

/// Canonical symbol field name stored on LIB_SYMBOL & propagated to PCB via netlist.
inline constexpr const char* kSymbolPinDieMapFieldName = "LX_PinDieMap";

/// Default substrate propagation delay used when converting length <-> delay (6.25 ps/mm ~= 160 um/ps).
inline constexpr double kDefaultSubstratePsPerMm = 6.25;

struct PinDieLengthEntry
{
    std::string pin_number;     ///< Ball ID or Pin# (may be empty if vendor table only gave signal/net)
    std::string signal_name;    ///< Signal / Net name from vendor table
    double      length_mm = 0.0;
    double      delay_ps  = 0.0;
    std::string source_unit;    ///< "mm" | "um" | "mil" | "ps" | "ns" | "fs"
    std::string match_method;   ///< "ball_exact" | "net_normalized" | "unmatched"
};

struct PinDieImportResult
{
    bool                           ok = false;
    std::string                    error;
    std::string                    detected_unit;
    int                            matched_by_pin = 0;
    int                            matched_by_net = 0;
    int                            unmatched      = 0;
    std::vector<PinDieLengthEntry> entries;
};

/// Normalizes a signal / net name for fuzzy vendor-table matching (upper-case alphanumerics only).
std::string NormalizeSignalMatchKey(std::string_view aName);

/// Parses vendor Excel/CSV/TSV or IBIS `.pkg` pin-package length/delay tables (supports mm/um/mil/ps/ns/fs & Min/Max).
PinDieImportResult ParsePinDieLengthTable(std::string_view aRawText,
                                          double           aPsPerMm = kDefaultSubstratePsPerMm);

/// Matches parsed vendor pin-to-die entries against symbol pins (1st by Pin#/Ball, 2nd by normalized Signal/Net name).
PinDieImportResult MatchPinDieLengthsToSymbol(const std::vector<SymbolPinRecord>& aSymbolPins,
                                              std::string_view                    aRawTableText,
                                              double                              aPsPerMm = kDefaultSubstratePsPerMm);

/// Serializes matched pin-to-die entries into compact JSON suitable for symbol field `LX_PinDieMap`.
std::string SerializePinDieMapJson(const std::vector<PinDieLengthEntry>& aEntries);

/// Parses `LX_PinDieMap` JSON back into pin-to-die entries (used by Symbol Studio & PCB Netlist Updater).
std::vector<PinDieLengthEntry> ParsePinDieMapJson(std::string_view aJsonText);

/// Resolves a pad's die length/delay from parsed `LX_PinDieMap` entries (matches pad number first, then normalized net name).
bool ResolvePadDieLength(const std::vector<PinDieLengthEntry>& aEntries,
                         std::string_view                      aPadNumber,
                         std::string_view                      aNetName,
                         double&                               aOutLengthMm,
                         double&                               aOutDelayPs);

// ============================================================================
// 6. Symbol Studio Auto-Fit Box & 8-Rule Real-Time SRC
// ============================================================================

struct SymbolBoxFitResult
{
    double body_w_mm = 15.24;  ///< Snapped to 100mil (2.54mm) multiple
    double body_h_mm = 20.32;
    bool   had_overlap_risk = false;
};

/// Computes an aesthetically clean, zero-overlap, 100mil-snapped body rectangle for symbol pins.
SymbolBoxFitResult ComputeSymbolAutoFitBox(const std::vector<SymbolPinRecord>& aPins,
                                           double                              aGridMm = 2.54);

/// Runs deterministic 8-rule Symbol Studio SRC check (grid, overlap, dupes, electrical type, footprint 1:1, die map).
std::vector<StudioRuleFinding> RunSymbolStudioSrc(
    const std::vector<SymbolPinRecord>& aPins,
    double                              aBodyWidthMm,
    const std::vector<std::string>&     aFootprintPadNumbers = {},
    bool                                aHasRefAndValue      = true,
    double                              aGridMm              = 2.54);

}  // namespace lixteen::library
