#pragma once


#include "kicad_wb/lixteen_canvas_link_bar.h"
#include "kicad_wb/lixteen_check_inspector_pane.h"
#include "kicad_wb/lixteen_command_palette.h"
#include "kicad_wb/lixteen_global_net_dialog.h"
#include "kicad_wb/lixteen_split_workspace.h"
#include "lixteen/agent/agent_core.h"
#include "lixteen/agent/pcb_sync_journal.h"
#include "lixteen/agent/pcb_synthesis.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/ai/design_evidence.h"
#include "lixteen/cloud/cloud_account.h"
#include "lixteen/cloud/cloud_sync.h"
#include "lixteen/contracts/command_registry.h"
#include "lixteen/contracts/cross_probe_contract.h"
#include "lixteen/contracts/event_bus.h"
#include "lixteen/contracts/snap_config_contract.h"
#include "lixteen/import/import_orchestrator.h"
#include "lixteen/library/parts_database.h"
#include "lixteen/library/ipc7351_wizard.h"
#include "lixteen/library/symbol_table_wizard.h"
#include "lixteen/pcb/drc_check_profile.h"
#include "lixteen/sim/sim_types.h"
#include "lixteen/workbench/hot_doc_cache_policy.h"
#include "lixteen/workbench/hotkey_keymap.h"
#include "lixteen/workbench/messages_model.h"
#include "lixteen/workbench/workbench_layout.h"
#include "lixteen/workspace/git_server_manager.h"

#include <frame_type.h>
#include <kiway.h>
#include <kiway_player.h>
#include <lixteen_library_bridge.h>
#include <lixteen_load_status_bridge.h>
#include <lixteen_theme_bridge.h>
#include <widgets/panel_notebook_base.h>
#include <wx/treebase.h>
#include <wx/weakref.h>

#include <atomic>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class wxActivateEvent;
class wxAuiNotebook;
class wxAuiNotebookEvent;
class wxMenu;
class wxTimer;
class wxUpdateUIEvent;
class wxTimerEvent;
class KICAD_MANAGER_FRAME;
class PROJECT_TREE_PANE;
class KIWAY_PLAYER;
class TOOL_ACTION;

namespace lixteen::wb
{
class LIXTEEN_PARTS_DB_DIALOG;
class LIXTEEN_PROP_LIB_DOCK_HOST;
class LIXTEEN_EDITOR_BOTTOM_STRIP;
class LixteenDockUxController;
}
class LIXTEEN_CONTEXT_TOOLBAR;
class LIXTEEN_MESSAGES_PANE;
class LIXTEEN_WELCOME_PANEL;
class LIXTEEN_AGENT_PANE;
class LIXTEEN_CANVAS_TOOL_DOCK;
class LIXTEEN_WORKBENCH_HOST;
struct LixteenAgentToolHandlers;

namespace lixteen::update
{
struct UpdateCheckResult;
}

/**
 * Container notebook tab panel that hosts a reparented KiCad editor frame
 * (SCH_EDIT_FRAME or PCB_EDIT_FRAME) inside the single main window.
 */
class LIXTEEN_EDITOR_TAB_PANEL : public PANEL_NOTEBOOK_BASE
{
public:
    LIXTEEN_EDITOR_TAB_PANEL(wxWindow* aParent,
                             FRAME_T aFrameType,
                             LIXTEEN_WORKBENCH_HOST* aHost = nullptr);
    ~LIXTEEN_EDITOR_TAB_PANEL() override;

    FRAME_T GetFrameType() const { return m_frameType; }

    void SetPlayer(KIWAY_PLAYER* aPlayer);
    KIWAY_PLAYER* GetPlayer() const { return m_player; }

    void SetReadyToShow(bool aReady) { m_readyToShow = aReady; }
    bool IsReadyToShow() const { return m_readyToShow; }

    void SetCompactMode(bool aCompact);
    void SetSplitBorrowed(bool aBorrowed);
    bool IsSplitBorrowed() const { return m_splitBorrowed; }
    void ApplyTheme(bool aDark);
    LIXTEEN_CANVAS_TOOL_DOCK* GetToolDock() const { return m_toolDock; }
    lixteen::wb::LIXTEEN_CANVAS_LINK_BAR* GetLinkBar() const { return m_linkBar; }
    lixteen::wb::LIXTEEN_EDITOR_BOTTOM_STRIP* GetBottomStrip() const { return m_bottomStrip; }

    void SyncPlayerBounds(bool aForce = false);
    void PauseCanvasDrawing();
    void DetachHost();

private:
    void onSize(wxSizeEvent& aEvent);
    void onMove(wxMoveEvent& aEvent);
    void onShow(wxShowEvent& aEvent);

    FRAME_T                                   m_frameType;
    KIWAY_PLAYER*                             m_player = nullptr;
    LIXTEEN_CANVAS_TOOL_DOCK*                 m_toolDock = nullptr;
    lixteen::wb::LIXTEEN_CANVAS_LINK_BAR*     m_linkBar = nullptr;
    lixteen::wb::LIXTEEN_EDITOR_BOTTOM_STRIP* m_bottomStrip = nullptr;
    LIXTEEN_WORKBENCH_HOST*                   m_host = nullptr;
    bool                                      m_readyToShow = false;
    bool                                      m_compactMode = true;
    bool                                      m_splitBorrowed = false;
    bool                                      m_playerAuiSyncedWhileShown = false;
    int                                       m_lastSyncedDockW = -1;
    int                                       m_lastSyncedLinkH = -1;
    int                                       m_lastSyncedBottomH = -1;
    wxSize                                    m_lastSyncedSize{-1, -1};
#ifdef __WXOSX__
    wxPoint                                   m_lastSyncedScreenPos{-100000, -100000};
#endif
};


struct ManagedImportResult
{
    bool                                          ok = false;
    lixteen::import::DesignFormat                 detected_format = lixteen::import::DesignFormat::Unknown;
    bool                                          schematic_imported = false;
    bool                                          pcb_imported = false;
    bool                                          source_files_untouched = true;
    std::filesystem::path                         target_project_dir;
    std::filesystem::path                         target_project_file;
    std::filesystem::path                         target_sch_file;
    std::vector<std::filesystem::path>            target_sch_files;
    int                                           imported_sch_page_count = 0;
    std::filesystem::path                         target_pcb_file;
    std::filesystem::path                         cache_sym_lib_file;
    std::filesystem::path                         cache_fp_pretty_dir;
    int                                           extracted_fp_file_count = 0;
    std::vector<lixteen::workbench::DiagnosticEntry> diagnostics;
};


struct LixteenQuickPartCategory
{
    std::string id;
    std::string label;
    std::string tooltip;
};

struct LixteenQuickPartPreset
{
    std::string id;
    std::string category;
    std::string label;
    std::string menu_label;
    std::string lib_id;
    std::string value;
    std::string footprint;
    std::string tooltip;
    bool        is_power = false;
};

struct LixteenAiQuickCommand
{
    std::string id;
    std::string title;
    std::string prompt;
    std::string action_kind = "prompt";  // "prompt" | "send_now" | "builtin_fab" | "builtin_inspector"
};

struct LixteenUiPreferences
{
    std::string canvas_font           = "Times New Roman";
    std::string cjk_fallback_font     = "Sarasa UI SC";
    std::string color_theme           = "_lixteen_ad_light";
    std::string theme_mode            = "light";
    bool        dark_ui               = false;
    double      ui_font_pt            = 11.5;
    bool        ui_font_custom        = false;
    std::string ui_font_scale         = "medium";
    bool        show_footprint_badge  = false;
    bool        compact_toolbars      = true;
    bool        ad_right_drag_pan     = true;
    std::string hotkey_profile        = "ad";
    bool        cross_probing_enabled        = true;
    bool        pcb_click_auto_highlight_net = false;
    bool        show_quick_parts_bar         = true;
    bool        sch_page_protect      = true;
    bool        pcb_layers_at_bottom  = true;
    bool        ergonomic_zoom_v1     = false;
    bool        net_search_dock_left  = false;
    std::string graphics_perf_mode    = "auto";
    int         custom_canvas_type    = 1;     // 1=OpenGL, 2=Cairo (used when graphics_perf_mode=="custom")
    int         custom_aa_mode        = 2;     // 0=None, 1=Fast, 2=HighQuality
    std::string skipped_update_version;
    std::string pane_layouts_json     = "{}";
    std::vector<LixteenAiQuickCommand> ai_quick_commands;

    // Auto-save & custom snapshot location (default: in-place project save)
    bool        auto_save_enabled         = true;
    int         auto_save_interval_min    = 5;
    bool        auto_save_on_deactivate   = true;
    bool        auto_save_use_custom_dir  = false;
    std::string auto_save_custom_dir;
    int         auto_save_keep_count      = 10;

    // UI language & font preferences
    std::string ui_language               = "zh_CN";
    std::string ui_font_family            = "Resource Han Rounded CN";

    // Default PCB Dynamic Copper / Routing / Teardrops / 3D preferences
    int         pcb_copper_pad_conn       = 1;     // 0=None, 1=Thermal, 2=Solid
    bool        pcb_copper_via_solid      = true;  // true=Solid vias + thermal pads
    bool        pcb_copper_dynamic_live   = true;  // true=Dynamic smooth, false=Static manual B
    double      pcb_copper_spoke_width_mm = 0.25;
    double      pcb_copper_gap_mm         = 0.25;
    double      pcb_copper_min_width_mm   = 0.20;
    double      pcb_copper_clearance_mm   = 0.25;
    int         pcb_copper_island_mode    = 0;     // 0=ALWAYS, 1=AREA, 2=NEVER
    double      pcb_copper_min_island_mm2 = 10.0;
    int         pcb_copper_corner_style   = 2;     // 0=None, 1=Chamfer, 2=Fillet
    double      pcb_copper_corner_rad_mm  = 0.50;
    int         pcb_pns_obstacle_mode     = 2;     // 0=Highlight, 1=Walkaround, 2=Shove
    int         pcb_pns_corner_mode       = 0;     // 0=45deg, 1=Arc, 2=90deg
    bool        pcb_teardrops_default     = true;
    bool        pcb_pns_remove_loops      = true;
    bool        pcb_3d_suspend_on_2d      = true;
    bool        pcb_3d_left_orbit         = true;
    int         hot_doc_retention_mode    = 0;     // 0=ElasticByMemory, 1=KeepAllOpen, 2=LowMemory
    int         hot_doc_free_ram_percent  = lixteen::workbench::kDefaultHotDocFreeRamPercent; // [2..50], default 8%
    std::string snap_config_json;
};

enum class LixteenPaneDockTarget
{
    Left = 0,
    Right,
    Bottom,
    Floating
};

struct LixteenWorkspaceProjectEntry
{
    std::filesystem::path              project_file;
    std::filesystem::path              project_dir;
    std::string                        raw_name;
    std::string                        display_name;
    int                                color_slot = 0;
    std::vector<std::filesystem::path> schematic_files;
    std::vector<std::filesystem::path> pcb_files;
    std::vector<std::filesystem::path> open_schematic_files;
    bool                               pcb_open      = false;
    bool                               tree_expanded = true;
    lixteen::workbench::DocumentKind   last_doc_kind = lixteen::workbench::DocumentKind::Welcome;
    std::filesystem::path              last_active_sch_file;
};

struct LixteenStagedModifiedDoc
{
    FRAME_T               frame_type         = FRAME_SCH;
    std::string           category;
    std::string           name;
    std::filesystem::path real_path;
    std::filesystem::path staged_path;
    std::filesystem::path project_file;
    std::string           project_name;
    int                   project_color_slot = 0;
};


/**
 * Single-window AD-style workbench orchestrator implementing KIWAY_EMBEDDED_HOST.
 * Manages in-window editor tabs, context-aware toolbar updates, unified ERC/DRC/AI
 * diagnostics, canvas cross-probing jumps, and opt-in M1 automated desktop verification.
 */
class LIXTEEN_WORKBENCH_HOST : public KIWAY_EMBEDDED_HOST
{
public:
    explicit LIXTEEN_WORKBENCH_HOST(KICAD_MANAGER_FRAME* aManagerFrame, wxAuiNotebook* aNotebook);
    ~LIXTEEN_WORKBENCH_HOST() override;

    void AttachNotebookAndUi(wxAuiNotebook* aNotebook,
                             LIXTEEN_CONTEXT_TOOLBAR* aToolbar,
                             LIXTEEN_MESSAGES_PANE* aMessagesPane,
                             LIXTEEN_AGENT_PANE* aAgentPane = nullptr,
                             lixteen::wb::LIXTEEN_GLOBAL_NET_SEARCH_PANE* aGlobalNetPane = nullptr,
                             lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE* aCheckInspectorPane = nullptr);
    void SetWorkspaceStage(lixteen::wb::LIXTEEN_WORKSPACE_STAGE* aStage);
    lixteen::wb::WorkbenchSplitMode GetSplitMode() const { return m_splitMode; }
    bool SetSplitMode(lixteen::wb::WorkbenchSplitMode aMode,
                      const std::filesystem::path& aCompareSheetOverride = {});
    void ToggleQuickSplitView();
    lixteen::wb::LIXTEEN_CANVAS_LINK_BAR* GetActiveCanvasLinkBar(FRAME_T aFrameType) const;
    LIXTEEN_WELCOME_PANEL* CreateWelcomePanel(wxWindow* aParent);
    void RefreshWelcomePanel();
    void SyncActiveTabLayout(bool aForce = true);
    void FlushUiBeforeBlockingLoad();
    void ToggleAgentPane();
    void SetAgentPaneShown(bool aShow);
    bool IsAgentPaneShown() const;
    bool IsLocalHistoryPaneShown() const;
    void SetLocalHistoryPaneShown(bool aShow);
    bool IsProjectTreeShown() const;
    void ToggleProjectTreePane();
    bool IsActivePropertiesPaneShown() const;
    void ToggleActivePropertiesPane();
    bool IsActiveLayersPaneShown() const;
    void ToggleActiveLayersPane();
    bool IsPcbLayersAtBottom() const { return m_uiPrefs.pcb_layers_at_bottom; }
    void SetPcbLayersAtBottom(bool aAtBottom);
    void TogglePcbLayersAtBottom();
    void RefreshEditorBottomStrips(bool aRefreshPcbLayers = true);
    bool QueryPcbLayerStripJson(nlohmann::json& aOutState) const;
    bool SetPcbActiveLayerById(int aLayerId, nlohmann::json* aOutState = nullptr);
    bool TogglePcbLayerVisibleById(int aLayerId, nlohmann::json* aOutState = nullptr);
    bool ApplyPcbLayerStripPreset(const std::string& aPreset, nlohmann::json* aOutState = nullptr);
    bool IsActiveSelectionFilterShown() const;
    void ToggleActiveSelectionFilter();
    void ShowCommandPaletteDialog();
    void ShowQuickFindDialog(
        lixteen::wb::QuickFindCategory aCategory = lixteen::wb::QuickFindCategory::All,
        const std::string& aInitialQuery = {});
    std::vector<lixteen::wb::SpotlightCommandItem> CollectLiveDesignSearchItems();
    bool LocateInSchematic(const std::string& aKind,
                           const std::string& aRef,
                           const std::string& aPin,
                           const std::string& aNetName,
                           const std::string& aSheetPath = {},
                           const std::string& aUuid = {},
                           bool aCrossProbe = true);
    bool LocateInPcb(const std::string& aKind,
                     const std::string& aRef,
                     const std::string& aPad,
                     const std::string& aNetName,
                     const std::string& aUuid = {},
                     bool aCrossProbe = true);
    void RecordQuickFindResults(const std::string& aQuery,
                                const std::vector<lixteen::wb::SpotlightCommandItem>& aHits,
                                int aSelectedIndex);
    bool StepQuickFindHit(int aDelta);
    bool CycleActiveNetSheet(int aDelta);
    bool JumpToNetSheet(const std::string& aNetName, const std::string& aSheetPath);
    void ShowActiveNetSheetMenu(wxWindow* aAnchor, const wxPoint& aPos);
    std::vector<lixteen::wb::ProjectNetOccurrence> CollectProjectNetOccurrences();
    void ShowGlobalNetSearchDialog(const std::string& aInitialNet = {});
    void ToggleGlobalNetPane();
    void SetGlobalNetPaneShown(bool aShow);
    bool IsGlobalNetPaneShown() const;
    void SetGlobalNetPaneDockLeft(bool aDockLeft);
    bool IsGlobalNetPaneDockedLeft() const;
    bool JumpToNetOccurrence(const lixteen::wb::ProjectNetOccurrence& aOcc);
    void ClearActiveHighlight();
    bool ShuttleCrossProbeToCounterpart();
    bool WasEditorBeaconTriggered(FRAME_T aFrameType) const;
    void ResetEditorBeaconTriggered(FRAME_T aFrameType);
    void SyncToolbarChromeState();
    std::vector<std::filesystem::path> ListActiveProjectSchematics() const;
    std::vector<std::filesystem::path> ListActiveProjectOpenSchematics() const;
    std::string ActiveDocumentBreadcrumbText() const;
    bool NavigateToSchematicSheet(const std::filesystem::path& aSheetPath);
    void RecordOpenSchematicSheet(const std::filesystem::path& aSheetPath);
    void RecordOpenPcb();
    bool IsWorkspaceSheetOpen(const std::filesystem::path& aProjectFile,
                              const std::filesystem::path& aSheetPath) const;
    bool HasAnyOpenWorkspaceSchematic(const std::filesystem::path& aProjectFile) const;
    bool IsWorkspacePcbOpen(const std::filesystem::path& aProjectFile) const;
    bool IsWorkspaceProjectTreeExpanded(const std::filesystem::path& aProjectFile) const;
    bool SetWorkspaceProjectTreeExpanded(const std::filesystem::path& aProjectFile,
                                         bool aExpanded);
    bool CloseWorkspaceSchematicSheet(const std::filesystem::path& aProjectFile,
                                      const std::filesystem::path& aSheetPath);
    bool CloseOtherActiveSchematicSheets(const std::filesystem::path& aKeepSheetPath);
    bool CloseAllActiveSchematicSheets();
    bool CloseWorkspacePcb(const std::filesystem::path& aProjectFile);
    bool CloseActiveDocument();

    // Multi-project workspace orchestration & elastic in-memory hot document cache
    KIWAY_PLAYER* LoadedPlayer(FRAME_T aFrameType) const;
    void          ParkActiveProjectDocumentsForSwitch();
    bool          TryRestoreHotProjectDocument(FRAME_T                      aFrameType,
                                               const std::filesystem::path& aProjectFile,
                                               const std::filesystem::path& aTargetViewFile = {},
                                               bool                         aActivate       = true);
    void          EvictParkedHotDocumentsForProject(const std::filesystem::path& aProjectFile);
    void          ClearAllParkedHotDocuments();
    void          EnforceHotDocMemoryPolicy();
    void          RefreshParkedHotDocAfterDiskCommit(const std::filesystem::path& aProjectFile,
                                                     FRAME_T                      aFrameType);

    const std::vector<LixteenWorkspaceProjectEntry>& WorkspaceProjects() const { return m_workspaceProjects; }
    int ActiveWorkspaceProjectIndex() const { return m_activeWorkspaceIdx; }
    const LixteenWorkspaceProjectEntry* ActiveWorkspaceProject() const;
    std::string ActiveProjectDisplayName() const;
    int ActiveProjectColorSlot() const;
    void SnapshotActiveWorkspaceProject();
    bool IsImportInProgress() const;
    void SetProjectSwitchInProgress(bool aInProgress);
    bool IsProjectSwitchInProgress() const { return m_projectSwitchDepth > 0; }
    void RegisterOrActivateWorkspaceProject(const std::filesystem::path& aProjectFile);
    void OnActiveProjectClosed(const std::filesystem::path& aProjectFile, bool aAutoActivateNext);
    bool SwitchToWorkspaceProject(const std::filesystem::path& aProjectFile,
                                  bool aRestoreLastDoc = true);
    bool OpenWorkspaceSchematicSheet(const std::filesystem::path& aProjectFile,
                                     const std::filesystem::path& aSheetPath);
    bool OpenWorkspacePcb(const std::filesystem::path& aProjectFile,
                          const std::filesystem::path& aPcbPath = {});
    bool CycleWorkspaceProject(int aDelta);
    bool CloseWorkspaceProject(const std::filesystem::path& aProjectFile, bool aSave = true);
    bool CloseAllWorkspaceProjects(bool aSave = true);
    void ShowWorkspaceProjectsMenu(wxWindow* aAnchor, const wxPoint& aPos);
    void ShowProjectGroupedDocumentMenu(wxWindow* aAnchor, const wxPoint& aPos);
    std::vector<lixteen::wb::LixteenMenuEntry> BuildProjectTreeContextMenuEntries(
        PROJECT_TREE_PANE* aPane,
        wxTreeItemId       aItemId);
    void ShowProjectTreeContextMenu(PROJECT_TREE_PANE* aPane,
                                    wxTreeItemId       aItemId,
                                    const wxPoint&     aTreeLocalPos = wxDefaultPosition);
    bool VerifyProjectGroupedMenuSeparation(std::string* aOutDiag = nullptr);
    static std::string KeyEventToCanonicalShortcut(const wxKeyEvent& aEvent);
    void ShowShortcutsDialog(const std::string& aInitialCategory = {});
    const lixteen::workbench::HotkeyCustomConfig& GetCustomHotkeys() const { return m_customHotkeys; }
    std::string GetEffectiveShortcut(std::string_view aWorkbenchHotkeyId) const;
    std::string GetEffectiveKicadActionShortcut(const std::string& aActionName,
                                                const std::string& aFallback = {}) const;
    void CollectAllEditableKicadActions(std::vector<TOOL_ACTION*>& aOutActions,
                                        bool aLoadKifaces = true) const;
    bool SetWorkbenchCustomHotkey(const std::string& aId,
                                  const std::string& aCanonicalKey,
                                  bool aSyncNow = true);
    bool SetKicadActionCustomHotkey(const std::string& aActionName,
                                    const std::string& aCanonicalKey,
                                    bool aSyncNow = true);
    bool ExportCustomHotkeysToFile(const std::filesystem::path& aPath) const;
    bool ImportCustomHotkeysFromFile(const std::filesystem::path& aPath);
    void ResetAllCustomHotkeys(bool aSyncNow = true);
    void SyncCustomHotkeysEverywhere(bool aRebuildMenubar = true);
    struct ActiveSelectionFootprintInfo
    {
        bool        has_selection = false;
        std::string ref;
        std::string value;
        std::string footprint;
        std::string part_id;
        std::string lib_id;
        int         unit       = 1;
        int         unit_count = 1;
    };

    lixteen::library::PartsDatabase& GetPartsDatabase();
    std::filesystem::path GetUserLibraryRoot() const;
    bool SetUserLibraryRoot(const std::filesystem::path& aNewRoot,
                            bool                         aMigrateExisting,
                            std::string*                 aOutErr = nullptr);
    std::string ResolveGlobalSymbolLibPath(const std::string& aSymbolIdOrLibNick) const;
    void RegisterUserLibraryTableEntry(const std::string&           aLibNick,
                                       const std::filesystem::path& aTargetPath,
                                       bool                         aIsSymbolLib);
    void SyncAndBroadcastLibraryMutation(const std::string& aLibNick,
                                         bool               aIsSymbolLib,
                                         bool               aRefreshUi = true);
    struct MountedLibraryTableEntry
    {
        std::string nickname;
        std::string uri;
        std::string descr;
        bool        is_project_scope = false;
        bool        is_disabled      = false;
    };
    std::vector<MountedLibraryTableEntry> ListMountedLibraryTableEntries(bool aIsSymbolLib) const;
    bool RemoveLibraryTableEntry(const std::string& aNickname,
                                 bool               aIsSymbolLib,
                                 bool               aIsProjectScope,
                                 std::string*       aOutErr = nullptr);
    void RefreshPartsDatabaseWorkspaceScan();
    bool SaveAndSyncGlobalFootprintToDisk(const lixteen::library::FootprintRecord& aRec,
                                          std::string*                             aOutErr = nullptr);
    bool SaveAndSyncGlobalSymbolToDisk(const lixteen::library::SymbolRecord& aRec,
                                       std::string*                          aOutErr = nullptr);
    void OpenNativeSymbolEditor();
    void OpenNativeFootprintEditor();
    bool OpenSymbolInNativeEditor(const std::string& aSymbolId);
    bool OpenFootprintInNativeEditor(const std::string& aFootprintIdOrFpid);
    bool PlaceGlobalSymbolInSchematic(const std::string& aSymbolId,
                                      const std::string& aDefaultFp = {},
                                      const std::string& aValue     = {});
    bool PlaceGlobalFootprintInPcb(const std::string& aFootprintIdOrFpid,
                                   const std::string& aValue        = {},
                                   const std::string& aPartId       = {},
                                   const std::string& aLcsc         = {},
                                   const std::string& aMpn          = {},
                                   const std::string& aManufacturer = {});
    ActiveSelectionFootprintInfo QueryActiveSelectionFootprint(KIWAY_PLAYER* aPlayer);
    bool QueryActiveInspectorStateJson(KIWAY_PLAYER* aPlayer, nlohmann::json& aOutState);
    bool QuerySchematicSymbolPreviewByRefJson(const std::string& aRef, nlohmann::json& aOutPreview);
    void OpenPcbDrcConfigDialog();
    void RunPcbDrcWithProfile(const lixteen::pcb::DrcRunProfile& aProfile, bool aShowInspectorPane = true);
    void SyncExistingPcbDrcToSidebar(bool aShowInspectorPane = false);
    const lixteen::pcb::DrcRunProfile& GetPcbDrcProfile() const { return m_pcbDrcProfile; }
    bool QueryEditorToolbarStateJson(FRAME_T aFrameType, nlohmann::json& aOutState);
    bool ApplyActiveInspectorPropJson(KIWAY_PLAYER* aPlayer, const nlohmann::json& aPatch, std::string* aOutErr = nullptr);
    bool QuerySchematicPageSummary(std::string& aOutType,
                                   bool&        aOutPortrait,
                                   bool&        aOutCustom,
                                   double&      aOutWMm,
                                   double&      aOutHMm,
                                   bool&        aOutProtect,
                                   int&         aOutOutsideCount);
    bool ApplySchematicQuickPageSize(const std::string& aSizeCode,
                                     bool               aPortrait,
                                     double             aCustomWMm,
                                     double             aCustomHMm,
                                     const std::string& aAutoFitMode);
    void ShowCustomSchematicPageSizeDialog();
    void SetSchematicPageProtection(bool aEnable);
    bool QueryPcbPageSummary(std::string& aOutType,
                             bool&        aOutPortrait,
                             bool&        aOutCustom,
                             double&      aOutWMm,
                             double&      aOutHMm,
                             bool&        aOutShowFrame,
                             bool&        aOutPageWarn);
    bool ApplyPcbQuickPagePatch(const nlohmann::json& aPatch);
    void OpenPartsDatabaseDialog(const std::string& aInitialTab = "footprints");
    void DockPartsLibraryToSidebar(const std::string& aCategory = {},
                                   const std::string& aQuery    = {});
    void DetachPartsLibraryWindow(const std::string& aInitialTab = "parts",
                                  const std::string& aCategory   = {},
                                  const std::string& aQuery      = {});
    void NotifyPartsLibraryWindowHidden();
    lixteen::wb::LIXTEEN_PROP_LIB_DOCK_HOST* EnsurePropLibDockHost(KIWAY_PLAYER* aPlayer);
    void RefreshAllPartsLibraryViews();
    void OpenLcscImportDialog(const std::string& aInitialQuery = {});
    void OpenProjectLibraryIngestDialog(const std::filesystem::path& aProjectDir = {});
    void OpenDatasheetAiDialog(const std::string& aInitialSource = {});
    int  ForceRematchActiveSchematicByValueAndFootprint(bool         aSelectedOnly = false,
                                                        std::string* aOutSummary   = nullptr);
    int  ToggleSelectedSchematicFootprintDensity(std::string* aOutSummary = nullptr);
    bool OpenIpcFootprintWizardDialog(wxWindow*    aParent      = nullptr,
                                      std::string* aOutFpid     = nullptr,
                                      std::string* aOutModPath  = nullptr);
    bool OpenSymbolTableWizardDialog(wxWindow*    aParent       = nullptr,
                                     std::string* aOutSymId     = nullptr,
                                     std::string* aOutSymLibPath = nullptr);
    bool GenerateAndRegisterIpc7351Footprint(const lixteen::library::IpcFootprintParams& aParams,
                                             bool                                        aWriteToProjectLib,
                                             std::string&                                aOutFpid,
                                             std::string&                                aOutFpName,
                                             std::filesystem::path&                      aOutModPath,
                                             std::filesystem::path&                      aOutStepPath,
                                             std::string*                                aOutErr = nullptr);
    bool GenerateAndRegisterTabularSymbol(const lixteen::library::SymbolTableSpec& aSpec,
                                          bool                                     aWriteToProjectLib,
                                          std::string&                             aOutSymLibId,
                                          std::string&                             aOutPartId,
                                          std::filesystem::path&                   aOutSymLibPath,
                                          std::string*                             aOutErr = nullptr);
    bool WritebackSchematicPartToLocalDb(const lixteen::library::SchematicComponentSyncInput& aInput,
                                         std::string*                                         aOutStatus = nullptr);
    void PromptPlaceSchematicDiffPair();
    bool ShowFootprintPickerModal(wxWindow*          aParent,
                                  const std::string& aCurrentFpid,
                                  const std::string& aSymbolNetlist,
                                  std::string&       aOutChosenFpid,
                                  bool*              aOutFallbackNative = nullptr);
    bool ShowQuickPartSwapModal(wxWindow*                    aParent,
                                LixteenQuickPartSwapPayload& aInOutPayload);
    bool RevealAndFocusInspectorForFrame(wxWindow* aFrame, bool aFocusValueInput);
    void OpenProjectPartAuditDialog(bool aOnlyInconsistentDefault = true);
    bool LocateSchematicComponentByUuidOrRef(const std::string& aUuidOrRef);
    bool ShowPinStubWizardModal(wxWindow*                 aParent,
                                LixteenPinStubWizardSpec& aInOutSpec);
    bool ShowDxfOutlineDialogModal(wxWindow*                    aParent,
                                   LixteenDxfOutlineDialogSpec& aInOutSpec);
    bool OpenInteractiveEcoSyncDialog(bool aEnsurePcbVisible = true);
    bool RunSilentOneClickEcoSync(bool aFallbackModalOnError = true);
    std::string ProvisionDatabaseFootprintForActiveProject(const std::string& aFootprintIdOrFpid);
    bool PlaceDatabasePartInSchematic(const std::string& aPartId,
                                      bool               aBatchNonInteractive = false,
                                      int                aUnit                = 1,
                                      bool               aPlaceAllUnits       = false,
                                      bool               aBatchPlaceAllUnits  = false);
    bool ListActiveSchematicComponentsJson(nlohmann::json& aOutArray);
    bool BatchUpdateActiveSchematicComponentsJson(const nlohmann::json& aUpdatesArray,
                                                  const std::string&    aCommitMsg,
                                                  int*                  aOutUpdatedCount = nullptr);
    bool AutoEnrichActiveSchematicFromDatabase(int* aOutMatchedCount = nullptr);
    void ShowHelpCenterDialog(const std::string& aInitialSection = "quickstart");
    void ShowQuickGuideDialog();
    void ShowAboutLixteenDialog();
    void ShowUpdateDialog(bool aManualTrigger = true);
    void StartStartupUpdateCheck();
    void SyncUpdateNotificationBadge();
    bool HasPendingUpdateBadge() const
    {
        return m_pendingUpdateBadgeActive;
    }
    bool IsPendingUpdateRestart() const
    {
        return m_pendingUpdateRestart;
    }
    void SaveResumeSessionSnapshot(bool aAutoSaveDirtyEditors, bool aMarkPendingUpdate);
    void MaybeRestoreResumeSessionOnStartup();
    void SetExternalMcpEnabled(bool aEnabled);
    bool IsExternalMcpEnabled() const { return m_externalMcpEnabled; }
    void CopyMcpClientConfigToClipboard();
    bool BindAntigravityGlobalMcpConfig();
    bool BindAntigravityWorkspaceMcpConfig();
    bool SyncAntigravityPluginAndMcpSilent(std::string* aOutDiag = nullptr);
    bool EnsureAntigravityCliReady(bool aInteractivePrompts, std::string* aOutErr = nullptr);
    bool BindCodexGlobalMcpConfig();
    bool SyncCodexMcpConfigSilent(std::string* aOutDiag = nullptr);
    bool EnsureCodexCliReady(bool aInteractivePrompts, std::string* aOutErr = nullptr);
    bool LaunchAndLinkAntigravityDesktop(const std::string& aOptionalPromptToCopy = {},
                                         bool               aOpenSettingsOnMissing = true);
    void SendAgentChatPrompt(const std::string& aPrompt, std::string_view aApiKeyOverride = {});
    void SteerAgentChatPrompt(const std::string&              aNewPrompt,
                              const std::vector<std::string>& aExtraQueuedPrompts = {});
    void CancelAgentChatTurn();
    void ClearAgentConversation();
    bool UndoLastAgentBatch();
    int GetUndoableAgentBatchCount() const { return static_cast<int>(m_completedAgentBatches.size()); }

    // KIWAY_EMBEDDED_HOST overrides
    bool ShouldEmbedFrame(FRAME_T aFrameType) const override;
    void EmbedPlayer(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType) override;
    void ActivatePlayer(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType) override;
    void DetachPlayer(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType) override;
    void UpdatePlayerTitle(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType,
                           const wxString& aTitle) override;
    bool InterceptCrossProbeMail(FRAME_T aDestination, MAIL_T aCommand,
                                 const std::string& aPayload, wxWindow* aSource) override;
    void NotifyEditorLinkContext(FRAME_T aSourceFrame, const std::string& aContextJson) override;
    void NotifyTargetBeaconState(FRAME_T aSourceFrame, bool aActive) override;

    void OnNotebookPageChanged();
    bool HandleNotebookPageCloseRequest(wxWindow* aPage, wxAuiNotebookEvent& aEvent);
    void RequestCloseTab(FRAME_T aFrameType);

    lixteen::workbench::DocumentKind ActiveDocumentKind() const;
    KIWAY_PLAYER* ActivePlayer() const;
    LIXTEEN_EDITOR_TAB_PANEL* FindTabByFrameType(FRAME_T aFrameType) const;

    bool SwitchToDocumentKind(lixteen::workbench::DocumentKind aKind);
    bool SwitchToOrOpenPlayer(FRAME_T aFrameType);
    bool RunActiveEditorAction(const std::string& aActionName);
    bool RunEditorAction(FRAME_T aTargetFrame, const std::string& aActionName, bool aFocusEditor = true);
    bool RunSuiteManagerAction(const std::string& aActionName);
    bool OpenSchematicSetupDialog(const std::string& aPageKey = {});
    bool OpenBoardSetupDialog(const std::string& aPageKey = {});
    void OpenSchematicPreferencesDialog(const std::string& aPage = {});
    void OpenPcbPreferencesDialog(const std::string& aPage = {});
    void OpenWorkbenchCommonPreferencesDialog(const std::string& aPage = {});
    void OpenCloudAccountDialog();
    void SaveAllOpenDocuments();

    // Lixteen Unified Cloud Account (shared with Lixteen Browser) & EDA Cloud Sync
    void                                                InitializeCloudAccountAndSync();
    bool                                                IsCloudAccountSignedIn() const;
    std::optional<lixteen::cloud::CloudAccountSession>  GetCloudAccountSession() const;
    lixteen::cloud::CloudSyncSettings                   GetCloudSyncSettings() const;
    std::string                                         ResolveActiveCloudSyncUrl() const;
    void                                                SetCloudAccountSession(
                                                            const std::optional<lixteen::cloud::CloudAccountSession>& aSession,
                                                            bool aPersist = true);
    void                                                SetCloudSyncSettings(
                                                            const lixteen::cloud::CloudSyncSettings& aSettings,
                                                            bool aPersist = true);
    void                                                ScheduleDebouncedCloudPush(const char* aReason = nullptr);
    void                                                ConfigureCloudPeriodicPushTimer();
    lixteen::cloud::EdaSyncPayload                      CollectLocalCloudSyncPayload() const;
    bool                                                ApplyCloudSyncPayload(
                                                            const lixteen::cloud::EdaSyncPayload& aPayload,
                                                            std::string* aOutSummary = nullptr);
    void                                                TriggerCloudPushAsync(
                                                            bool aForceOverwrite = false,
                                                            bool aInteractive    = false,
                                                            std::function<void(const lixteen::cloud::CloudSyncOpResult&)> aOnDone = nullptr);
    void                                                TriggerCloudPullAsync(
                                                            bool aInteractive = false,
                                                            std::function<void(const lixteen::cloud::CloudSyncOpResult&)> aOnDone = nullptr);
    /// Refreshes user avatar, custom nickname, and verification badges from the shared Lixteen Browser/Web account server.
    void                                                RefreshCloudAccountProfileAsync(
                                                            std::function<void(bool aOk, const std::string& aMsg)> aOnDone = nullptr);
    bool                                                ExportOfflineCloudSyncFile(wxWindow* aParent);
    bool                                                ImportOfflineCloudSyncFile(wxWindow* aParent);
    bool                                                IsCloudSyncBusy() const { return m_cloudSyncBusy.load(); }
    bool                                                HasCloudSyncConflict() const { return m_cloudSyncConflict; }
    std::string                                         GetCloudSyncStatusSummary() const;
    void                                                SignOutCloudAccountAsync(std::function<void()> aOnDone = nullptr);
    void ConfigureAutoSaveTimer();
    void RunAutoSaveTick(bool aFromDeactivate = false);
    /// Silently stages unsaved edits in currently open editors into a process-private
    /// session staging directory (without touching real disk files) so switching projects
    /// never prompts and never loses modifications.
    void StageActiveProjectModifiedDocuments();
    void CleanupSessionStagingDir();
    size_t CountWorkspaceProjectDirtyDocs(const std::filesystem::path& aProjectFile) const;
    /// Shows the unified project-grouped selective-save modal for ALL modified documents
    /// across ALL active and background-staged projects when closing the application.
    /// Returns true to proceed closing (after saving checked docs / discarding unchecked ones),
    /// or false if the user cancelled.
    bool ConfirmSaveModifiedDocumentsBeforeClose();
    bool IsMessagesPaneShown() const;
    void SetMessagesPaneShown(bool aShow);
    void ToggleMessagesPane();
    bool HandleWorkbenchKeyEvent(wxKeyEvent& aEvent);

    std::string LastDrcRunRecord();
    void RunLiveChecks(bool aRunErc, bool aRunDrc, bool aShowInspectorPane = true);
    void OpenInteractiveDrcDialog();
    void OpenInteractiveErcDialog();
    std::filesystem::path GetModularLibraryDir() const;
    void OpenModularLayoutDialog(int aInitialTab = 0);
    void PromptSaveSelectedAsModularTemplate();
    void ModularGroupSelectedPcbItems();
    void ModularAutoClusterPcbBoard();
    void ModularTransformSelectedPcbGroup(const std::string& aAction);
    void OpenAiSettingsDialog(int aInitialPage = 0);
    void TriggerAiDesignReview(
        std::optional<lixteen::ai::AiReviewScope> aScopeOverride = std::nullopt);
    void CancelAiDesignReview();
    bool IsAiReviewRunning() const { return m_aiReviewRunning; }
    lixteen::ai::AiEndpointConfig LoadAiEndpointConfig() const;
    bool SaveAiEndpointConfig(const lixteen::ai::AiEndpointConfig& aConfig) const;
    lixteen::ai::DesignEvidenceSnapshot CollectInMemoryDesignEvidence(
        bool aRunErc = true,
        bool aRunDrc = true);
    bool ExportDiagnosticsReportToFile(const std::filesystem::path& aOutputPath);
    void PromptExportDiagnosticsReport();
    void ClearProjectDiagnostics();
    void ClearInspectionDiagnostics();
    void ClearPcbOnlineDrc();
    bool BuildLiveSimBoardSnapshot(lixteen::sim::SimBoardSnapshot& aOut, std::string& aErr);
    bool PushMultiphysicsOverlayToPcb(const lixteen::sim::SimOverlayPayload& aOverlay);
    void OpenMultiphysicsSimDialog(int aInitialTab = 0);
    void OpenEngineeringCalculatorDialog(const std::string& aInitialToolId = "rc_delay");
    void ToggleActiveEditorUnits();
    void ShowUnitConverterDialog();
    bool IsActivePcbMetricUnits() const;
    void AppendSystemConsoleMessage(lixteen::workbench::DiagnosticSeverity aSeverity,
                                    const std::string& aCode,
                                    const std::string& aTitle,
                                    const std::string& aDetail,
                                    const lixteen::workbench::FocusTarget& aTarget = {});
    const std::vector<lixteen::workbench::DiagnosticEntry>& SystemConsoleEntries() const
    {
        return m_systemConsoleLog;
    }
    void ClearSystemConsoleMessages();
    void RefreshDiagnosticViews();
    void ShowCheckInspectorPane(int aSourceFilter = -1);
    void ToggleCheckInspectorPane();
    void SetCheckInspectorPaneShown(bool aShow);
    bool IsCheckInspectorPaneShown() const;

    bool IsWorkbenchPaneShown(const std::string& aPaneKey) const;
    bool SetWorkbenchPaneShown(const std::string& aPaneKey, bool aShow);
    bool SetWorkbenchPaneDock(const std::string& aPaneKey, LixteenPaneDockTarget aTarget);
    std::optional<LixteenPaneDockTarget> GetWorkbenchPaneDock(const std::string& aPaneKey) const;
    bool ShowPaneDockPopupMenu(const std::string& aPaneKey,
                               wxWindow* aAnchor = nullptr,
                               const wxPoint& aPos = wxDefaultPosition);

    // Unified Dock UX Controller callbacks (sash auto-fit, live drag, single Left tabs, Right stack reorder)
    std::string ResolveStorageKeyForPane(wxAuiManager* aAui, const wxString& aPaneName) const;
    wxString    GetFriendlyTitleForKey(const std::string& aKey) const;
    wxString    GetShortTabLabelForKey(const std::string& aKey) const;
    bool        IsPaneMovableKey(const std::string& aKey) const;
    int         GetDefaultWidthDipForPane(const std::string& aKey) const;
    int         GetMinWidthDipForPane(const std::string& aKey) const;
    bool        HasOtherRightDockedPanes(const std::string& aExcludeKey) const;
    void        SetLiveSashResizing(bool aActive);
    void        CommitLiveSashResize(wxAuiManager& aAui);
    void        AutoFitWorkbenchPaneColumn(const std::string& aKey);
    void        ResetWorkbenchPaneWidth(const std::string& aKey);
    void        MoveStackedPaneVertical(const std::string& aKey, int aDelta);
    void        TogglePaneFloatOrRestore(const std::string& aKey);
    bool        MovePaneToLeftSingleTab(const std::string& aKey, bool aActivate = true);
    bool        CloseActiveLeftDockTab();
    bool        MovePaneToRightStacked(const std::string& aKey, bool aInsertTop);
    bool        FloatPaneAtScreenPos(const std::string& aKey, const wxPoint& aScreenPos);

    // Unified Editor Bottom Strip coordinate / zoom / grid helpers
    struct EditorStatusReadout
    {
        wxString zoom;
        wxString coords;
        wxString delta;
        wxString grid;
        wxString units;
    };
    bool QueryEditorStatusReadout(FRAME_T aFrameType, EditorStatusReadout& aOut) const;
    void ShowEditorGridPickerMenu(FRAME_T aFrameType, wxWindow* aAnchor, const wxPoint& aPos);
    void ShowEditorSnapPopover(FRAME_T aFrameType, wxWindow* aAnchor, const wxPoint& aPos);
    void OpenQuickGridPropertiesDialog(FRAME_T aFrameType);
    void ApplyAndPersistSnapConfig(const lixteen::contracts::SnapConfigState& aCfg, bool aBroadcast = true);
    void ApplyLeftDragDirectMove(bool aDirectMove);
    bool IsLeftDragDirectMove() const;

    void NotifyAuiLayoutChanged();
    void FlushAuiLayoutPersistence();
    void CaptureCurrentPaneLayoutsToPrefs();
    void ApplySavedPaneLayoutsFromPrefs();
    void ResetWorkbenchLayoutToDefault();
    void NavigateToDiagnostic(const lixteen::workbench::DiagnosticEntry& aEntry);

    lixteen::workbench::MessagesBoard& MessagesBoard() { return m_messagesBoard; }
    const lixteen::workbench::MessagesBoard& MessagesBoard() const { return m_messagesBoard; }

    KICAD_MANAGER_FRAME* ManagerFrame() const { return m_managerFrame; }

    static const std::vector<std::string>& SupportedCanvasFonts();
    static const std::vector<LixteenQuickPartCategory>& BuiltinQuickPartCategories();
    static const std::vector<LixteenQuickPartPreset>& BuiltinQuickPartPresets();
    const LixteenUiPreferences& GetUiPreferences() const { return m_uiPrefs; }
    LixteenUiPreferences&       MutableUiPreferences() { return m_uiPrefs; }
    void LoadUiPreferences();
    bool SaveUiPreferences(bool aImmediate = false) const;
    void ApplyUiPreferences(bool aPersist = true);
    void SetCanvasFont(const std::string& aFontName);
    void SetWorkbenchThemeMode(LIXTEEN_THEME_MODE aMode);
    void CycleWorkbenchThemeMode();
    LIXTEEN_THEME_MODE GetWorkbenchThemeMode() const;
    void SetWorkbenchTheme(bool aDarkAdTheme);
    void SetUiFontPt(double aPt, bool aPersist = true, bool aMarkCustom = true);
    double GetUiFontPt() const;
    double GetRecommendedDefaultUiFontPt() const;
    std::string GetDisplayResolutionTierLabel() const;
    void ResetUiFontPt();
    void SetUiFontScale(LIXTEEN_UI_FONT_SCALE aScale);
    LIXTEEN_UI_FONT_SCALE GetUiFontScale() const;
    void SetGraphicsPerfMode(LIXTEEN_GRAPHICS_PERF_MODE aMode);
    LIXTEEN_GRAPHICS_PERF_MODE GetGraphicsPerfMode() const;
    void OpenAppearanceMenu();
    void SetShowFootprintBadge(bool aShow);
    void SetCompactToolbars(bool aCompact);
    void SetAdRightDragPan(bool aEnable);
    void SetHotkeyProfile(const std::string& aProfile);
    void SetCrossProbingEnabled(bool aEnable);
    void SetPcbClickAutoHighlightNet(bool aEnable);
    void SetShowQuickPartsBar(bool aShow);
    bool TriggerQuickPlaceSchematicPart(const std::string& aPresetId, bool aBatchNonInteractive = false);
    bool ExportManufacturingPackage(const std::string& aProfile,
                                    const std::string& aOutputDirOverride,
                                    bool aRefillZones,
                                    bool aSmdOnlyCpl,
                                    bool aExcludeDnp,
                                    std::string& aOutResultJson,
                                    std::string& aOutError);
    void PromptManufacturingExportDialog();
    bool ExportSchematicPdf(const std::filesystem::path& aOutPdf,
                            bool aBlackAndWhite,
                            std::string& aOutError,
                            int* aOutPages = nullptr);
    bool ExportPcbAssemblyRefDesPdf(const std::filesystem::path& aOutPdf,
                                    bool aIncludeValues,
                                    std::string& aOutError);
    bool ExportPcbLayeredPdf(const std::filesystem::path& aOutPdf,
                             std::string& aOutError);
    bool ExportPcbMechanicalDxf(const std::filesystem::path& aOutDxf,
                                bool aIncludeFabOutlines,
                                std::string& aOutError);
    bool ExportPcb3dModel(const std::filesystem::path& aOutFile,
                          const std::string& aFormat,
                          bool aIncludeComponents,
                          std::string& aOutError);
    bool ExportStandaloneBomCsv(const std::filesystem::path& aOutCsv,
                                const std::string& aProfile,
                                std::string& aOutError,
                                int* aOutGroups = nullptr,
                                int* aOutTotalParts = nullptr);
    bool ExportStandaloneCplCsv(const std::filesystem::path& aOutCsv,
                                const std::string& aProfile,
                                std::string& aOutError,
                                int* aOutCount = nullptr);
    void OpenProjectPdfExportDialog(bool aDefaultIncludeSch = true,
                                    bool aDefaultIncludePcb = false,
                                    int  aInitialTab        = 0);
    void PromptQuickExportAllSchematicPdf();
    void PromptExportSchematicPdf();
    void PromptExportPcbAssemblyRefDesPdf();
    void PromptExportPcbLayeredPdf();
    void PromptExportPcbMechanicalDxf();
    void PromptExportPcb3dModel(const std::string& aDefaultFormat = "step");
    void PromptExportStandaloneBomCsv();
    void PromptExportStandaloneCplCsv();
    void PromptExportAltiumProject();
    bool PromptNewProject();
    void PromptCreateNewSchematicSheet(const std::filesystem::path& aTargetProjectFile = {});
    bool IsDarkWorkbenchTheme() const { return m_uiPrefs.dark_ui; }

    static std::vector<LixteenAiQuickCommand> DefaultAiQuickCommands();
    const std::vector<LixteenAiQuickCommand>& GetAiQuickCommands() const;
    void SetAiQuickCommands(std::vector<LixteenAiQuickCommand> aCmds, bool aPersist = true);
    void ResetAiQuickCommandsToDefault(bool aPersist = true);
    void OpenAiQuickCommandsManagerDialog(wxWindow*          aParent           = nullptr,
                                          int                aSelectIndex      = -1,
                                          const std::string& aPrefillNewPrompt = {});

    void SyncWorkbenchTitle();
    void SyncAllPlayerTitles();
    lixteen::contracts::CommandRegistry& CommandRegistry();
    lixteen::contracts::EventBus&        EventBus() { return m_eventBus; }
    size_t                               AppendDynamicCommandsToMenu(wxMenu*          aMenu,
                                                                     std::string_view aMenuGroup,
                                                                     int              aDocKindIndex);
    bool                                 DispatchDynamicCommand(int aWxCommandId);
    void                                 UpdateDynamicCommandUi(wxUpdateUIEvent& aEvent);
    void OnManagerFrameResized();
    void HandleDpiChanged(int aOldDpi, int aNewDpi);
    void HandleDisplayChanged();
    void RegisterFloatingFrameDpiHook(wxWindow* aFrame);
    void OnManagerIdle();
    void SetAppClosing(bool aClosing) { m_appClosing = aClosing; }
    bool IsAppClosing() const { return m_appClosing; }
    void DetachEmbeddedChildWindowsForExit();
    void PrepareForWindowDestroy();


    struct ExternalImportRequest
    {
        std::vector<std::filesystem::path> source_paths;
        std::filesystem::path              target_dir_override;
        std::string                        project_name_override;
        bool                               merge_into_active_project = false;
        bool                               backup_existing_on_merge  = true;
        bool                               open_editors              = false;
        bool                               exclude_schematic         = false;
        bool                               exclude_pcb               = false;
    };

    ManagedImportResult ImportExternalDesign(
        const std::filesystem::path& aSourcePath,
        const std::filesystem::path& aTargetDirOverride = {},
        bool aOpenEditors = true);

    ManagedImportResult ImportExternalDesignBatch(const ExternalImportRequest& aRequest);

    void PromptSmartImportFile();
    void PromptSmartImportDirectory();
    void PromptSmartImportFormat(const wxString& aWildcard);
    void PromptCombinedImportDialog(const wxString& aPresetTag = wxEmptyString,
                                    bool aDefaultMergeActive = false);
    void PromptMergeIntoActiveProject(const wxString& aPresetTag = wxEmptyString);

    const lixteen::workspace::TrustedSourcesConfig& GetTrustedSourcesConfig() const
    {
        return m_trustedSources;
    }
    void ReloadTrustedSourcesConfig();
    bool SaveAndApplyTrustedSourcesConfig(
        const lixteen::workspace::TrustedSourcesConfig& aCfg,
        std::string*                                    aOutErr = nullptr);
    void OpenServerAndGitDialog(int aInitialTab = 0, wxWindow* aParent = nullptr);
    bool OpenProjectFromManagedRepo(
        const std::string& aRepoIdOrRemote,
        std::string*       aOutErr       = nullptr,
        wxWindow*          aDialogParent = nullptr);
    bool SyncAndMountTeamLibraries(
        const std::string& aOptionalRepoId = {},
        std::string*       aOutSummary     = nullptr);
    bool UnmountTeamLibraryRepo(
        const std::string& aRepoId,
        std::string*       aOutErr = nullptr);
    std::optional<lixteen::workspace::ManagedGitRepoEntry> FindManagedRepoForActiveProject() const;
    bool PullActiveProjectFromGit(
        std::string* aOutSummary   = nullptr,
        wxWindow*    aDialogParent = nullptr);
    bool CommitAndPushActiveProjectToGit(
        const std::string& aCommitMessage,
        std::string*       aOutSummary   = nullptr,
        wxWindow*          aDialogParent = nullptr);
    void PromptQuickActiveProjectGitPull();
    void PromptQuickActiveProjectGitPush();

private:
    friend struct LixteenAgentToolHandlers;
    bool switchWorkspaceProjectImpl(const std::filesystem::path& aProjectFile, bool aRestoreLastDoc);
    wxString computeTabLabel(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType) const;
    int findTabIndex(wxWindow* aPage) const;
    bool openOrEnsurePlayer(FRAME_T aFrameType, bool aFocusTab, bool aPromptIfMissing = false);
    void syncEmbeddedPlayerChrome(KIWAY_PLAYER* aPlayer);
    void syncEmbeddedPlayerTheme(KIWAY_PLAYER* aPlayer, bool aDark);
    void flushPlayerThemeIfNeeded(KIWAY_PLAYER* aPlayer);
    void syncPlayerChromeIfNeeded(KIWAY_PLAYER* aPlayer);
    void applyPlayerInteractionSettings(KIWAY_PLAYER* aPlayer);
    void activateNotebookPage(int aTargetIdx, KIWAY_PLAYER* aPlayer, FRAME_T aFrameType,
                              lixteen::workbench::DocumentKind aTargetKind);
    void flushWelcomeThemeAndStateIfNeeded();
    void flushDeferredCrossProbeMail(FRAME_T aFrameType, KIWAY_PLAYER* aPlayer);
    void populateProjectLinkMeta(FRAME_T aFt, lixteen::wb::CanvasLinkContext& aCtx) const;
    void refreshLinkBarChrome();
    void syncComparePaneSheetsAndHighlight();
    std::vector<lixteen::wb::LixteenMenuEntry> buildProjectGroupedDocumentEntries();
    void scheduleCommonSettingsSave();
    bool syncOuterStatusBarVisibility(
        bool aDeferLayout = false,
        std::optional<lixteen::workbench::DocumentKind> aKindOverride = std::nullopt);
    void syncNotebookPageVisibility();
    bool ShowManufacturingExportModal(bool aAutoCancelForTest = false,
                                      bool* aOutZeroLegacyControls = nullptr);
    bool ShowAltiumExportModal(bool aAutoCancelForTest = false,
                               bool* aOutZeroLegacyControls = nullptr);
    bool ShowNewProjectModal(bool aAutoCancelForTest = false,
                             bool* aOutZeroLegacyControls = nullptr);
    bool captureFullWorkbenchToPng(const std::filesystem::path& aOutPath);
    bool isM2AutoTestScheduled() const { return false; }

    std::string activeAgentLibNick() const;
    bool isAutoTestModeActive() const;
    bool ensureAgentProjectLibsReady(
        const std::vector<lixteen::agent::SynthSymbolSpec>& aSymbols,
        const std::vector<lixteen::agent::SynthFootprintSpec>& aFootprints,
        std::string& aOutNick,
        std::filesystem::path& aOutSymFile,
        std::filesystem::path& aOutPrettyDir,
        std::string& aOutErr);
    bool autoProvisionSymbolsAndFootprints(
        const std::vector<std::string>& aLibIds,
        const std::vector<std::string>& aExplicitFootprints,
        std::vector<std::string>& aOutResolvedIds,
        std::vector<std::string>& aOutResolvedFps,
        std::string& aOutErr);

    void registerAgentToolsAndStartMcp();
    void startMcpPipeServer();
    void stopMcpPipeServer();
    lixteen::agent::AgentToolResult dispatchAgentToolThreadSafe(
        std::string_view aToolName, std::string_view aArgsJson);
    lixteen::agent::AgentToolResult executeAgentToolOnMainThread(
        std::string_view aToolName, std::string_view aArgsJson);
    bool undoSchStep(int aSteps, lixteen::agent::EditorMutationReply* aOutReply = nullptr);
    bool undoPcbStep(int aSteps, lixteen::agent::EditorMutationReply* aOutReply = nullptr);
    std::string buildActiveAgentContextJson() const;

    struct AgentBatchLedger
    {
        std::string              label;
        int                      sch_commits            = 0;
        int                      pcb_commits            = 0;
        int                      mutated_items_estimate = 0;
        std::vector<std::string> tool_names;
    };

    bool confirmAgentBatchIfConfirmMode(const AgentBatchLedger& aBatch);
    void rollbackRejectedAgentBatch(const AgentBatchLedger& aBatch);

    struct SplitPaneSnapshot
    {
        bool valid                  = false;
        bool schPropShown           = true;
        bool schPropWasLeftHosted   = false;
        bool schFilterShown         = false;
        bool pcbPropShown           = true;
        bool pcbPropWasLeftHosted   = false;
        bool pcbFilterShown         = false;
        bool pcbLayersShown         = false;
        bool pcbLayersWasLeftHosted = false;
    };

    KICAD_MANAGER_FRAME*                   m_managerFrame = nullptr;
    lixteen::wb::LIXTEEN_WORKSPACE_STAGE*  m_workspaceStage = nullptr;
    lixteen::wb::WorkbenchSplitMode        m_splitMode = lixteen::wb::WorkbenchSplitMode::Single;
    SplitPaneSnapshot                      m_splitPaneSnap;
    wxAuiNotebook*                         m_notebook = nullptr;
    LIXTEEN_CONTEXT_TOOLBAR*               m_toolbar = nullptr;
    LIXTEEN_MESSAGES_PANE*                 m_messagesPane = nullptr;
    LIXTEEN_WELCOME_PANEL*                 m_welcomePanel = nullptr;
    LIXTEEN_AGENT_PANE*                    m_agentPane = nullptr;
    int                                    m_suppressAutoActivateDepth = 0;
    lixteen::workbench::MessagesBoard      m_messagesBoard;
    std::unordered_set<KIWAY_PLAYER*>      m_detachingPlayers;
    std::unordered_set<wxWindow*>          m_dpiBoundFloatingFrames;
    std::shared_ptr<std::atomic<bool>>     m_aliveFlag = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool>                      m_aiCancelFlag{false};
    bool                                   m_aiReviewRunning = false;
    bool                                   m_hasLastAiResult = false;
    std::thread                            m_aiThread;
    lixteen::ai::AiReviewSessionResult     m_lastAiResult;

    lixteen::agent::AgentToolRegistry              m_agentRegistry;
    lixteen::agent::LocalNamedPipeServer           m_mcpIpcServer;
    std::filesystem::path                          m_mcpSessionFilePath;
    std::string                                    m_mcpSessionToken;
    bool                                           m_externalMcpEnabled = false;
    std::shared_ptr<lixteen::agent::PcbSyncJournal> m_pcbSyncJournal =
        std::make_shared<lixteen::agent::PcbSyncJournal>();
    std::atomic<bool>                              m_agentBatchConfirmModalOpen{false};
    std::optional<AgentBatchLedger>                m_activeAgentBatch;
    std::vector<AgentBatchLedger>                  m_completedAgentBatches;
    std::vector<lixteen::agent::PcbBox2DMm>        m_lastCrystalKeepouts;
    std::vector<lixteen::agent::AgentChatMessage>  m_agentChatHistory;
    std::string                                    m_antigravityCliSessionId;
    std::string                                    m_codexCliSessionId;
    std::string                                    m_verifiedAgyCliPath;
    std::string                                    m_verifiedCodexCliPath;
    std::deque<std::string>                        m_liveMcpToolSteps;
    std::mutex                                     m_liveMcpStepsMutex;
    std::atomic<bool>                              m_agentChatCancelFlag{false};
    std::atomic<bool>                              m_agentChatRunning{false};
    std::string                                    m_activeAgentPrompt;
    std::string                                    m_pendingSteerPrompt;
    bool                                           m_userCancelledExplicitly = false;
    std::thread                                    m_agentChatThread;
    lixteen::agent::AgentChatTurnResult            m_lastAgentChatResult;


    LixteenUiPreferences                           m_uiPrefs;
    lixteen::workbench::HotkeyCustomConfig         m_customHotkeys;
    void loadCustomHotkeysFile();
    bool saveCustomHotkeysFile() const;
    void applyCustomHotkeysToActionList(bool aLoadKifaces, bool aPersistUserHotkeys);
    bool dispatchWorkbenchHotkeyById(const std::string& aHotkeyId);
    bool handleWorkbenchGlobalShortcuts(wxKeyEvent& aEvent, bool aIncludeEditorScopes);
    void registerBuiltinWorkbenchCommands();
    class WorkbenchGlobalKeyFilter;
    std::unique_ptr<WorkbenchGlobalKeyFilter>      m_globalKeyFilter;
    bool                                           m_inKeyFilter = false;
    bool                                           m_selectionFilterUserShown = false;
    bool                                           m_hierarchyUserShown = false;
    lixteen::wb::LIXTEEN_GLOBAL_NET_SEARCH_PANE*   m_globalNetPane = nullptr;
    lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE*     m_checkInspectorPane = nullptr;
    std::vector<lixteen::workbench::DiagnosticEntry> m_systemConsoleLog;
    bool                                           m_uiLayoutInitialized = false;
    bool                                           m_suppressLayoutSave = false;
    bool                                           m_layoutSaveDirty = false;
    wxTimer*                                       m_layoutSaveTimer = nullptr;
    mutable wxTimer*                               m_prefsSaveTimer  = nullptr;
    mutable bool                                   m_prefsSaveDirty  = false;
    bool                                           writeUiPreferencesNow() const;
    std::unordered_set<KIWAY_PLAYER*>              m_playerCustomLayoutChecked;
    std::optional<bool>                            m_welcomeExplorerDarkSynced;
    bool                                           m_uiPrefsChangedSinceLast = false;
    struct TabSwitchProfile
    {
        double hide_ms          = 0.0;
        double chrome_ms        = 0.0;
        double nb_sel_ms        = 0.0;
        double show_ms          = 0.0;
        double title_ms         = 0.0;
        double lock_release_ms  = 0.0;
        double focus_refresh_ms = 0.0;
    };

    bool                                           m_inTabSwitch = false;
    bool                                           m_collectingPlayerTitles = false;
    bool                                           m_openingWorkspacePcb = false;
    wxSize                                         m_lastAuiClientSize{-1, -1};
    TabSwitchProfile*                              m_tabSwitchProfile = nullptr;
    std::string                                    m_lastWorkbenchTitle;
    bool                                           m_welcomeStateDirty = true;
    std::optional<LIXTEEN_THEME_MODE>              m_welcomeSyncedTheme;
    wxTimer*                                       m_commonSaveTimer = nullptr;
    bool                                           m_autoSaveRunning = false;
    wxTimer*                                       m_autoSaveTimer = nullptr;
    wxTimer*                                       m_menubarIconRefreshTimer = nullptr;
    bool                                           m_pendingCommonSave = false;
    bool                                           m_hasAppliedUiTheme = false;
    LIXTEEN_THEME_MODE                             m_lastAppliedThemeMode = LIXTEEN_THEME_MODE::LIGHT;
    bool                                           m_lastAppliedCompactToolbars = true;
    std::string                                    m_lastAppliedCanvasFont;
    std::string                                    m_lastAppliedCjkFallbackFont;
    bool                                           m_lastAppliedBadge = true;
    LIXTEEN_GRAPHICS_PERF_MODE                     m_lastAppliedGfxPerfMode = LIXTEEN_GRAPHICS_PERF_MODE::AUTO;
    int                                            m_lastAppliedCanvasType  = -1;
    int                                            m_lastAppliedAaMode      = -1;
    std::unordered_map<KIWAY_PLAYER*, LIXTEEN_THEME_MODE> m_playerSyncedTheme;
    std::unordered_map<KIWAY_PLAYER*, bool>        m_playerChromeCompactSynced;
    struct PendingCrossProbeMail
    {
        MAIL_T      command = MAIL_CROSS_PROBE;
        std::string payload;
    };
    std::unordered_map<int, std::vector<PendingCrossProbeMail>> m_pendingCrossProbe;
    bool                                                        m_bypassCrossProbeIntercept = false;
    lixteen::wb::CanvasLinkContext                              m_schLinkCtx;
    lixteen::wb::CanvasLinkContext                              m_pcbLinkCtx;
    bool                                                        m_schLinkCtxPopulated = false;
    bool                                                        m_pcbLinkCtxPopulated = false;
    std::unordered_map<int, bool>                               m_beaconActive;
    std::unordered_map<int, bool>                               m_beaconTriggered;
    bool                                                        m_startupUpdateChecked = false;
    bool                                                        m_pendingUpdateRestart = false;
    bool                                                        m_cliEnsureBusy        = false;
    bool                                                        m_appClosing           = false;
    bool                                                        m_activateAppBound     = false;
    void                                                        onAppActivateEvent(wxActivateEvent& aEvt);
    struct StartupUpdateGuard
    {
        std::mutex        mutex;
        std::atomic<bool> cancelled{false};
        std::atomic<bool> done{false};
    };
    std::shared_ptr<StartupUpdateGuard>                         m_startupUpdateGuard;
    std::thread                                                 m_startupUpdateThread;
    std::unique_ptr<lixteen::update::UpdateCheckResult>         m_deferredStartupUpdate;
    bool                                                        m_pendingUpdateBadgeActive = false;
    bool                                                        m_pendingUpdateIsHotfix    = false;
    int                                                         m_pendingUpdateHotfixRev   = 0;
    std::string                                                 m_pendingUpdateVersion;
    std::unique_ptr<wxTimer>                                    m_periodicUpdateTimer;
    void startBackgroundUpdateCheck(bool aShowModalIfFound);
    void applyUpdateCheckBadgeState(const lixteen::update::UpdateCheckResult& aResult);
    void showUpdateDialogWithCheck(const lixteen::update::UpdateCheckResult* aPreloaded = nullptr);
    std::string                                                 m_quickFindQuery;
    std::vector<lixteen::wb::SpotlightCommandItem>              m_quickFindHits;
    int                                                         m_quickFindIndex = -1;
    std::vector<LixteenWorkspaceProjectEntry>                   m_workspaceProjects;
    std::vector<LixteenStagedModifiedDoc>                       m_stagedModifiedDocs;
    std::filesystem::path                                       m_sessionStagingDir;
    struct ParkedHotDocEntry
    {
        std::string                                      cache_key;
        std::string                                      project_key;
        std::filesystem::path                            project_file;
        FRAME_T                                          frame_type      = FRAME_SCH;
        std::uint64_t                                    last_access_seq = 0;
        std::vector<lixteen::workbench::HotDocFileStamp> file_stamps;
        std::unique_ptr<LIXTEEN_PARKED_DOC_BUNDLE>       bundle;
    };
    std::unordered_map<std::string, ParkedHotDocEntry>          m_parkedHotDocs;
    std::uint64_t                                               m_hotDocAccessCounter = 0;
    void syncSplitCounterpartAfterProjectSwitch();
    int                                                         m_activeWorkspaceIdx          = -1;
    int                                                         m_projectSwitchDepth          = 0;
    int                                                         m_seamlessCurtainDepth        = 0;
    wxWeakRef<wxWindow>                                         m_switchCurtainPanel;
    wxWeakRef<wxWindow>                                         m_floatingLoadPill;
    std::unique_ptr<wxTimer>                                    m_loadStatusClearTimer;
    bool hasParkedDocForCurtain(const std::filesystem::path& aProjectFile,
                                       std::optional<FRAME_T>       aFrameHint = std::nullopt) const;
    void handleBottomLoadStatusSnapshot(const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap);
    void syncFloatingBottomLoadPill(const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap,
                                    bool                                aForceOverlay);
    void beginSeamlessSwitchCurtain(const std::string& aTargetLabelUtf8);
    void endSeamlessSwitchCurtain();
    bool                                                        m_suppressAutoActivateOnClose  = false;
    bool                                                        m_closingSheetGuard            = false;
    int                                                         m_suppressRecordOpenSheetDepth = 0;

    struct ScopedSuppressRecordOpenSheet
    {
        int& depth;
        bool active;
        explicit ScopedSuppressRecordOpenSheet(int& aDepth, bool aActive = true)
            : depth(aDepth), active(aActive)
        {
            if (active)
            {
                ++depth;
            }
        }
        ~ScopedSuppressRecordOpenSheet()
        {
            if (active && depth > 0)
            {
                --depth;
            }
        }
    };

    void recordActiveSchematicSheetIfOpen();

    std::filesystem::path ensureSessionStagingDir();
    void                  pruneStaleStagedDocs();
    void                  removeStagedDocForRealPath(const std::filesystem::path& aRealPath,
                                                     bool aDeleteStagedFile = true);
    bool                  commitStagedDocToRealPath(const LixteenStagedModifiedDoc& aDoc);

    int  findWorkspaceProjectIndex(const std::filesystem::path& aProjectFile) const;
    void recomputeWorkspaceProjectNames();
    void scanWorkspaceProjectFiles(LixteenWorkspaceProjectEntry& aEntry) const;
    void resetPerProjectSessionState();
    lixteen::library::PartsDatabase                m_partsDb;
    lixteen::pcb::DrcRunProfile                    m_pcbDrcProfile = lixteen::pcb::MakeStandardDrcProfile();
    lixteen::wb::LIXTEEN_PARTS_DB_DIALOG*          m_partsStudioDlg = nullptr;
    bool                                           m_lastLibraryDockWasLeft = false;
    std::unordered_map<KIWAY_PLAYER*, lixteen::wb::LIXTEEN_PROP_LIB_DOCK_HOST*> m_propLibDockHosts;
    struct LeftHostedExtraPane
    {
        std::string         storageKey;
        wxWeakRef<wxWindow> originalParent;
        wxAuiManager*       originalAui = nullptr;
        wxString            originalPaneName;
        wxWeakRef<wxWindow> window;
        wxWeakRef<wxWindow> placeholder;
    };
    std::unordered_map<std::string, LeftHostedExtraPane>     m_leftHostedExtras;
    std::unordered_map<std::string, LixteenPaneDockTarget>   m_lastNonFloatDock;
    std::unordered_set<std::string>                          m_userCustomWidthKeys;
    std::unique_ptr<lixteen::wb::LixteenDockUxController>    m_dockUxController;
    bool                                                     m_liveSashResizing = false;
    bool restoreLeftHostedExtraPane(const std::string& aKey);
    void restoreAllLeftHostedExtraPanes();
    void restoreLeftHostedExtraPanesForParent(wxWindow* aParent);
    void syncLeftDockDocumentScopes(lixteen::workbench::DocumentKind aTargetKind);
    mutable std::mutex                             m_aiCfgMutex;
    mutable std::optional<lixteen::ai::AiEndpointConfig> m_cachedAiEndpointCfg;
    lixteen::workspace::TrustedSourcesConfig       m_trustedSources;
    lixteen::contracts::EventBus                   m_eventBus;
    lixteen::contracts::ScopedSubscription         m_crashDiagCmdSub;
    std::vector<lixteen::contracts::ScopedCommandRegistration> m_builtinCommandRegs;
    bool                                           m_partsDbLoaded = false;

    // Cloud Account & EDA Cloud Sync state (token/passphrase live in Win32 Credential Manager only)
    mutable std::mutex                                 m_cloudMutex;
    std::optional<lixteen::cloud::CloudAccountSession> m_cloudSession;
    lixteen::cloud::CloudSyncSettings                  m_cloudSyncSettings;
    wxTimer*                                           m_cloudAutoPushTimer  = nullptr;
    std::atomic<bool>                                  m_cloudLocalSettingsDirty{false};
    std::atomic<bool>                                  m_cloudSyncBusy{false};
    std::atomic<bool>                                  m_cloudHostClosing{false};
    std::thread                                        m_cloudBgThread;
    std::thread                                        m_cloudProfileThread;
    std::atomic<bool>                                  m_cloudProfileBusy{false};
    bool                                               m_suppressAutoCloudPush = false;
    bool                                               m_cloudSyncConflict     = false;
    std::string                                        m_cloudLastStatusText;
    void                                               joinCloudBgThread();
    void                                               notifyCloudUiStateChanged();
    void                                               showCloudSyncConflictDialog(const lixteen::cloud::CloudSyncOpResult& aConflict);
    void runChecksWithProfile(bool aRunErc, bool aRunDrc, bool aShowInspectorPane,
                              const lixteen::pcb::DrcRunProfile* aOnce);
    std::string m_lastDrcRecord;

};
