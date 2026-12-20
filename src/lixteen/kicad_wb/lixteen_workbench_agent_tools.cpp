#include "kicad_wb/agent_tools/agent_tools_handlers.h"

lixteen::agent::AgentToolResult LIXTEEN_WORKBENCH_HOST::executeAgentToolOnMainThread(
    std::string_view aToolName,
    std::string_view aArgsJson)
{
    static const std::unordered_map<std::string_view, LixteenAgentToolHandlers::HandlerFn> kHandlers = {
        {"compute_hardware_formula", &LixteenAgentToolHandlers::HandleComputeHardwareFormula},
        {"get_design_overview", &LixteenAgentToolHandlers::HandleDesignQuery},
        {"query_similar_nets_and_parity", &LixteenAgentToolHandlers::HandleDesignQuery},
        {"query_net_topology", &LixteenAgentToolHandlers::HandleDesignQuery},
        {"query_component_details", &LixteenAgentToolHandlers::HandleDesignQuery},
        {"query_pcb_layout_and_dfm", &LixteenAgentToolHandlers::HandleDesignQuery},
        {"project_get_state", &LixteenAgentToolHandlers::HandleProjectGetState},
        {"project_create_or_open", &LixteenAgentToolHandlers::HandleProjectCreateOrOpen},
        {"project_save_all", &LixteenAgentToolHandlers::HandleProjectSaveAll},
        {"agent_begin_batch", &LixteenAgentToolHandlers::HandleAgentBeginBatch},
        {"agent_commit_batch", &LixteenAgentToolHandlers::HandleAgentCommitBatch},
        {"agent_undo_last_commit", &LixteenAgentToolHandlers::HandleAgentUndoLastCommit},
        {"sch_add_wires_and_labels", &LixteenAgentToolHandlers::HandleSchAddWiresAndLabels},
        {"pcb_add_tracks_and_graphics", &LixteenAgentToolHandlers::HandlePcbAddTracksAndGraphics},
        {"verify_run_erc_drc_summary", &LixteenAgentToolHandlers::HandleVerifyRunErcDrcSummary},
        {"lib_search_symbols", &LixteenAgentToolHandlers::HandleLibSearchSymbols},
        {"lib_search_footprints", &LixteenAgentToolHandlers::HandleLibSearchFootprints},
        {"lib_inspect_part_detail", &LixteenAgentToolHandlers::HandleLibInspectPartDetail},
        {"lib_generate_symbol_and_footprint", &LixteenAgentToolHandlers::HandleLibGenerateSymbolAndFootprint},
        {"sch_place_components", &LixteenAgentToolHandlers::HandleSchPlaceComponents},
        {"sch_connect_pins", &LixteenAgentToolHandlers::HandleSchConnectPins},
        {"sch_attach_power_and_flags", &LixteenAgentToolHandlers::HandleSchAttachPowerAndFlags},
        {"sch_modify_or_delete_items", &LixteenAgentToolHandlers::HandleSchModifyOrDeleteItems},
        {"pcb_sync_from_schematic", &LixteenAgentToolHandlers::HandlePcbSyncFromSchematic},
        {"pcb_set_board_outline", &LixteenAgentToolHandlers::HandlePcbSetBoardOutline},
        {"pcb_configure_design_rules", &LixteenAgentToolHandlers::HandlePcbConfigureDesignRules},
        {"pcb_place_footprints", &LixteenAgentToolHandlers::HandlePcbPlaceFootprints},
        {"pcb_evaluate_placement", &LixteenAgentToolHandlers::HandlePcbEvaluatePlacement},
        {"pcb_autoroute_nets", &LixteenAgentToolHandlers::HandlePcbAutorouteNets},
        {"pcb_ripup_tracks", &LixteenAgentToolHandlers::HandlePcbRipupTracks},
        {"pcb_manage_copper_zones", &LixteenAgentToolHandlers::HandlePcbManageCopperZones},
        {"canvas_export_preview_png", &LixteenAgentToolHandlers::HandleCanvasExportPreviewPng},
        {"pcb_export_manufacturing_package", &LixteenAgentToolHandlers::HandlePcbExportManufacturingPackage},
        {"sch_synthesize_module", &LixteenAgentToolHandlers::HandleSchSynthesizeModule},
        {"design_review_and_autofix", &LixteenAgentToolHandlers::HandleDesignReviewAndAutofix},
        {"sim_run_si_analysis", &LixteenAgentToolHandlers::HandleSimRunSiAnalysis},
        {"sim_run_pi_analysis", &LixteenAgentToolHandlers::HandleSimRunPiAnalysis},
        {"sim_run_thermal_analysis", &LixteenAgentToolHandlers::HandleSimRunThermalAnalysis},
        {"sim_run_rf_antenna_analysis", &LixteenAgentToolHandlers::HandleSimRunRfAntennaAnalysis},
    };

    const auto it = kHandlers.find(aToolName);
    if (it == kHandlers.end())
    {
        return {false, R"({"ok":false,"error":"未知工具"})", "未知工具"};
    }

    const nlohmann::json args = nlohmann::json::parse(
        aArgsJson.begin(), aArgsJson.end(), nullptr, false);
    const nlohmann::json argsObj = args.is_object() ? args : nlohmann::json::object();
    const auto res = it->second(*this, aToolName, aArgsJson, argsObj);

    const bool isPureReadTool =
        aToolName == "compute_hardware_formula" ||
        aToolName == "get_design_overview" ||
        aToolName == "query_similar_nets_and_parity" ||
        aToolName == "query_net_topology" ||
        aToolName == "query_component_details" ||
        aToolName == "query_pcb_layout_and_dfm" ||
        aToolName == "project_get_state" ||
        aToolName == "lib_search_symbols" ||
        aToolName == "lib_search_footprints" ||
        aToolName == "lib_inspect_part_detail" ||
        aToolName == "pcb_evaluate_placement" ||
        aToolName == "canvas_export_preview_png" ||
        aToolName == "agent_begin_batch";
    if (!isPureReadTool)
    {
        lixteen::wb::host_detail::InvalidateDesignEvidenceCache();
    }
    return res;
}

void lixteen::wb::host_detail::InvalidateDesignEvidenceCache()
{
    LixteenAgentToolHandlers::DesignEvidenceCacheEpoch().fetch_add(1, std::memory_order_relaxed);
}
