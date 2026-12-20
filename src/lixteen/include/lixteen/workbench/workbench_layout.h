#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{

/// Dockable regions in the AD-inspired single-window workbench.
enum class DockRegion
{
    LeftProjects,
    CenterDocumentTabs,
    RightProperties,
    BottomMessagesAndAiCheck,
};

/// Active document category driving the streamlined context toolbar.
enum class DocumentKind
{
    Welcome,
    Schematic,
    Pcb,
};

/// Descriptor for a fixed dock panel inside LIXTEEN_WORKBENCH_FRAME.
struct DockPanelSpec
{
    std::string_view id;
    std::string_view title;
    DockRegion region;
    int default_size_px;
    bool visible_by_default;
};

/// Descriptor for a streamlined toolbar action shown in the top bar.
struct ToolbarActionSpec
{
    std::string_view id;
    std::string_view label;
    std::string_view shortcut;
    std::string_view kicad_action;
    DocumentKind context;
};

/// Complete layout contract for the AD-style single-window desktop shell.
struct WorkbenchLayoutSpec
{
    std::string_view window_title;
    std::vector<DockPanelSpec> docks;
    std::vector<ToolbarActionSpec> common_file_actions;
    std::vector<ToolbarActionSpec> schematic_authoring_actions;
    std::vector<ToolbarActionSpec> pcb_layout_actions;
    std::vector<ToolbarActionSpec> verification_and_eco_actions;
};

/// Returns the default M0/M1 AD-style single-window layout specification.
WorkbenchLayoutSpec DefaultWorkbenchSpec();

/// Returns a concise human-readable name for a dock region.
std::string_view DockRegionName(DockRegion region) noexcept;

/// Formats the single-window workbench title bar consistently.
std::string FormatWorkbenchTitle(std::string_view project_name, std::string_view active_doc_label);

/// Formats an in-window center notebook tab label with dirty `*` suffix when modified.
std::string FormatDocumentTabTitle(DocumentKind kind, std::string_view filename, bool modified);

/// Computes unique, concise display names for multiple open projects.
/// When two or more projects share the same filename stem (e.g. `Board.kicad_pro`),
/// appends the shortest distinguishing parent folder suffix such as `Board [RevA]`.
std::vector<std::string> ComputeDisambiguatedProjectNames(
    const std::vector<std::string>& project_paths_utf8);

/// Formats a compact project-scoped document label for breadcrumbs and bars,
/// preserving CJK UTF-8 boundaries and multi-sheet `(p/K)` indicators.
std::string FormatProjectScopedDocumentLabel(std::string_view project_display_name,
                                             DocumentKind kind,
                                             std::string_view doc_stem,
                                             int page_num,
                                             int total_pages,
                                             std::size_t max_chars = 30);

}  // namespace lixteen::workbench
