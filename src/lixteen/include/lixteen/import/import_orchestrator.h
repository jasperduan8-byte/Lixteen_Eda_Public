#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::import
{

enum class DesignFormat
{
    Unknown = 0,
    KiCad,
    Altium,
    EasyEdaStandard,
    EasyEdaPro,
    OrCadSchematic,
    CadenceAllegro,
    PadsAscii,
    PadsBinary,
    EagleXml,
    CadstarArchive,
};

enum class ArtifactRole
{
    Unknown = 0,
    ProjectBundle,
    Schematic,
    Pcb,
    Library,
    NetlistOrBom,
    ManufacturingOrArchive,
};

struct FormatDetectionResult
{
    DesignFormat format = DesignFormat::Unknown;
    bool magic_confirmed = false;
    std::string reason;
    ArtifactRole role = ArtifactRole::Unknown;
};

struct ImportBundlePlan
{
    DesignFormat detected_format = DesignFormat::Unknown;
    std::filesystem::path source_path;
    std::filesystem::path target_project_dir;
    std::filesystem::path target_project_file;
    std::filesystem::path local_sym_lib_path;
    std::filesystem::path local_fp_pretty_dir;
    bool requires_external_conversion = true;
};

struct DiscoveredImportProject
{
    DesignFormat primary_format = DesignFormat::Unknown;
    std::string display_name;
    std::string suggested_project_name;
    std::filesystem::path root_source;
    std::filesystem::path altium_project_file;
    std::filesystem::path schematic_entry;
    std::vector<std::filesystem::path> schematic_files;
    std::filesystem::path pcb_entry;
    std::vector<std::filesystem::path> library_files;
    std::vector<std::filesystem::path> auxiliary_files;
    std::vector<std::string> ignored_noise_notes;
    std::vector<std::string> warnings;
    std::filesystem::path project_manifest_file;

    [[nodiscard]] bool valid() const noexcept
    {
        return primary_format != DesignFormat::Unknown &&
               (!root_source.empty() || !schematic_entry.empty() || !schematic_files.empty() || !pcb_entry.empty());
    }
};

/// Inspects file bytes (magic numbers and container structure) before considering file extension hints.
FormatDetectionResult DetectFormatFromBuffer(
    std::span<const std::uint8_t> header,
    std::string_view file_name_hint = {});

/// Reads a file from disk (bounded read for containers/headers) and detects format & artifact role.
FormatDetectionResult DetectFormatFromFile(const std::filesystem::path& file_path);

/// Scans a single source file or directory tree, pairs schematics/PCB/libraries cleanly,
/// rejects non-EDA noise (Gerber, OOXML BOMs, History ZIPs, Specctra, LTSpice), and surfaces warnings.
DiscoveredImportProject DiscoverImportSource(const std::filesystem::path& source_path);

/// Content-confirmed standalone Altium documents never imply consent to import adjacent files.
bool IsAltiumDocument(const FormatDetectionResult& detection);

/// Pairs one or more explicitly chosen EDA files (e.g. an OrCAD .dsn + an Allegro .brd from
/// different folders, or Ctrl-multi-selected files) into a single unified import plan.
/// Explicit Altium documents stay scoped to the selection. Select a manifest or folder
/// to expand a project. Cancellation discards the partial plan.
DiscoveredImportProject DiscoverImportSources(const std::vector<std::filesystem::path>& source_paths,
                                             std::stop_token stop);
DiscoveredImportProject DiscoverImportSources(const std::vector<std::filesystem::path>& source_paths);

struct CompanionCandidate
{
    std::filesystem::path path;
    DesignFormat          format                = DesignFormat::Unknown;
    ArtifactRole          role                  = ArtifactRole::Unknown;
    bool                  same_stem             = false;
    bool                  is_backup_or_autosave = false;
    std::int64_t          mtime_order           = 0;
};

/// Discovers same-family companion files (e.g. Allegro .brd for an OrCAD .dsn, or vice versa)
/// in the same folder and safe sibling EDA folders, ranked best-first (non-backup, stem match, newest).
std::vector<CompanionCandidate> FindCompanionCandidates(
    const std::filesystem::path& anchor_path,
    ArtifactRole                 desired_role);

/// Plans a self-contained converted KiCad project layout that leaves source files untouched.
ImportBundlePlan BuildImportBundlePlan(
    DesignFormat format,
    const std::filesystem::path& source_path,
    std::string_view project_name,
    const std::filesystem::path& target_project_dir);

/// Returns a display name for DesignFormat.
std::string_view FormatDisplayName(DesignFormat format) noexcept;

/// Returns a concise display name for ArtifactRole.
std::string_view ArtifactRoleDisplayName(ArtifactRole role) noexcept;

/// Rounds a 1D integer coordinate to the nearest grid step relative to origin.
std::int64_t SnapCoordinateToGrid(
    std::int64_t value,
    std::int64_t grid_step,
    std::int64_t origin = 0) noexcept;

/// Computes the rigid signed translation (dx, dy) with |dx| <= grid_x/2 and |dy| <= grid_y/2
/// that aligns the modal (most frequent) coordinate phase of `points` onto exact multiples of (grid_x, grid_y).
/// Groups tiny sub-grid parser jitter within `jitter_bucket` (e.g., 10..100 IU) into the same phase vote
/// and returns the exact shift needed by the winning bucket's representative point.
std::pair<std::int64_t, std::int64_t> ComputeModalGridPhaseShift(
    std::span<const std::pair<std::int64_t, std::int64_t>> points,
    std::int64_t grid_x,
    std::int64_t grid_y,
    std::int64_t jitter_bucket = 100);

/// Combines coarse grid-multiple centering (bringing `bbox_center` near `desired_page_center`)
/// with `ComputeModalGridPhaseShift(sample_points, grid_x, grid_y)` so that modal-phase items
/// land strictly on (0, 0)-origin multiples of (grid_x, grid_y) while centering the design.
std::pair<std::int64_t, std::int64_t> ComputeBoardGridAlignedShift(
    std::span<const std::pair<std::int64_t, std::int64_t>> sample_points,
    std::pair<std::int64_t, std::int64_t> bbox_center,
    std::pair<std::int64_t, std::int64_t> desired_page_center,
    std::int64_t grid_x,
    std::int64_t grid_y,
    std::int64_t jitter_bucket = 100);

struct ImportedDrcRuleState
{
    double min_clearance_mm             = 0.20;
    double default_clearance_mm         = 0.20;
    double min_netclass_clearance_mm    = 0.0;
    double min_track_width_mm           = 0.20;
    double default_track_width_mm       = 0.25;
    double min_netclass_track_width_mm  = 0.0;
    double min_via_diameter_mm          = 0.40;
    double default_via_diameter_mm      = 0.60;
    double min_via_drill_mm             = 0.30;
    double default_via_drill_mm         = 0.30;
    double min_via_annular_mm           = 0.13;
    double hole_clearance_mm            = 0.25;
    double hole_to_hole_mm              = 0.25;
    double copper_edge_clearance_mm     = 0.50;
    double observed_min_track_width_mm  = 0.0;
    double observed_min_via_diameter_mm = 0.0;
    double observed_min_via_drill_mm    = 0.0;
    double observed_min_via_annular_mm  = 0.0;
};

struct HarmonizeImportedDrcResult
{
    ImportedDrcRuleState     synced;
    std::vector<std::string> adjustments;
};

/// Reconciles imported source-project DRC rules (Altium / Allegro / PADS / EasyEDA) with
/// KiCad global design-setting minimums, Default NetClass, and actual observed routed geometry,
/// recording honest diagnostic notes for every synchronized or calibrated limit.
HarmonizeImportedDrcResult HarmonizeImportedDrcConstraints(const ImportedDrcRuleState& input);

}  // namespace lixteen::import
