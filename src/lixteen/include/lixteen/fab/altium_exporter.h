#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace lixteen::fab
{

struct AltiumExportOptions
{
    std::filesystem::path project_file;        ///< .kicad_pro, directory, or standalone .kicad_sch/.kicad_pcb
    std::filesystem::path output_dir;          ///< Target output folder (auto-derived if empty)
    std::string           project_name;        ///< Override output stem (auto-derived if empty)
    bool                  export_schematics   = true;
    bool                  export_pcb          = true;
    bool                  export_project_file = true;
    bool                  export_zip_bundle   = true;
    bool                  export_report       = true;
};

struct AltiumExportDiagnostic
{
    std::string severity;  ///< "info" or "warning"
    std::string scope;     ///< "project" | "schematic" | "pcb"
    std::string code;
    std::string message;
};

struct AltiumExportStats
{
    int schematic_sheets      = 0;
    int schematic_symbols     = 0;
    int schematic_pins        = 0;
    int schematic_wires       = 0;
    int schematic_buses       = 0;
    int schematic_labels      = 0;
    int schematic_power_ports = 0;
    int schematic_junctions   = 0;
    int schematic_no_ercs     = 0;
    int schematic_diff_pairs  = 0;
    int schematic_subsheets   = 0;
    int net_identifier_scope  = 1;  ///< Altium .PrjPcb NetIdentifierScope: 0=Auto, 1=Flat, 2=Hierarchical, 3=Global

    int pcb_copper_layers = 0;
    int pcb_nets          = 0;
    int pcb_net_classes   = 0;
    int pcb_diff_pairs    = 0;
    int pcb_components    = 0;
    int pcb_pads          = 0;
    int pcb_tracks        = 0;
    int pcb_arcs          = 0;
    int pcb_vias          = 0;
    int pcb_zones         = 0;
    int pcb_texts         = 0;
    int pcb_rules         = 0;
};

struct AltiumExportResult
{
    bool                                ok = false;
    std::string                         error_message;
    std::filesystem::path               output_dir;
    std::filesystem::path               prjpcb_path;
    std::vector<std::filesystem::path>  schdoc_paths;
    std::filesystem::path               pcbdoc_path;
    std::filesystem::path               report_path;
    std::filesystem::path               zip_path;
    AltiumExportStats                   stats;
    std::vector<AltiumExportDiagnostic> diagnostics;
};

struct AltiumSheetExportContext
{
    bool                     is_root                   = true;
    int                      net_identifier_scope      = 1;  ///< 0=Auto, 1=Flat, 2=Hierarchical, 3=Global
    std::size_t              instance_ordinal_for_file = 0;  ///< 0-based instance ordinal for multi-channel .kicad_sch
    std::string              project_name;
    std::string              kiid_path;                      ///< KiCad UUID hierarchy path, e.g. "/root-uuid/sheet-uuid"
    std::string              sheet_symbol_uuid;              ///< UUID of parent (sheet ...) instance
    std::string              human_path;                     ///< Human sheet path, e.g. "/" or "/Buck1/"
    std::vector<std::string> child_sheet_ad_names;           ///< Pre-allocated .SchDoc names for child (sheet ...) blocks
};

/**
 * One-click exporter converting a Lixteen/KiCad project (.kicad_pro + recursive .kicad_sch + .kicad_pcb)
 * into native Altium Designer ASCII files (.PrjPcb + Protel Schematic ASCII 5.0 .SchDoc +
 * Altium PCB 5.0/6.0 ASCII .PcbDoc), an honest diagnostic mapping report, and an optional ZIP bundle.
 */
AltiumExportResult ExportAltiumDesignerProject(const AltiumExportOptions& aOptions);

}  // namespace lixteen::fab
