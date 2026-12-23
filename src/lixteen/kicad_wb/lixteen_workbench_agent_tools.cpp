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

    auto isCanvasMutatingTool = [](std::string_view aName) noexcept -> bool
    {
        return aName == "sch_add_wires_and_labels" ||
               aName == "sch_place_components" ||
               aName == "sch_connect_pins" ||
               aName == "sch_attach_power_and_flags" ||
               aName == "sch_modify_or_delete_items" ||
               aName == "sch_synthesize_module" ||
               aName == "pcb_add_tracks_and_graphics" ||
               aName == "pcb_sync_from_schematic" ||
               aName == "pcb_set_board_outline" ||
               aName == "pcb_configure_design_rules" ||
               aName == "pcb_place_footprints" ||
               aName == "pcb_autoroute_nets" ||
               aName == "pcb_ripup_tracks" ||
               aName == "pcb_manage_copper_zones" ||
               aName == "design_review_and_autofix" ||
               aName == "lib_generate_symbol_and_footprint";
    };

    auto estimateBatchItemsDelta = [](const std::string& aContentJson, int aFallbackSteps) -> int
    {
        const nlohmann::json jr = nlohmann::json::parse(
            aContentJson.begin(), aContentJson.end(), nullptr, false);
        if (!jr.is_object())
        {
            return std::max(1, aFallbackSteps);
        }
        int total = 0;
        for (const char* k : {"created_count", "placed_count", "connected_count", "attached_count",
                              "modified_count", "deleted_count", "routed_count", "routed_nets",
                              "ripup_count", "applied_fixes", "added_footprints", "updated_footprints"})
        {
            if (const auto kit = jr.find(k); kit != jr.end() && kit->is_number_integer())
            {
                const int v = kit->get<int>();
                if (v > 0)
                {
                    total += v;
                }
            }
        }
        return total > 0 ? total : std::max(1, aFallbackSteps);
    };

    // [B2-D2] Batch-level confirmation gate ONLY when user toggled [确认] mode (autonomous_mode == false).
    // When [连续] mode is active (autonomous_mode == true, default), confirmAgentBatchIfConfirmMode
    // returns true immediately with ZERO popups!
    if ((aToolName == "agent_begin_batch" || aToolName == "agent_commit_batch") &&
        m_activeAgentBatch.has_value() &&
        (m_activeAgentBatch->sch_commits > 0 || m_activeAgentBatch->pcb_commits > 0))
    {
        if (!confirmAgentBatchIfConfirmMode(*m_activeAgentBatch))
        {
            const AgentBatchLedger rejected = std::move(*m_activeAgentBatch);
            m_activeAgentBatch.reset();
            rollbackRejectedAgentBatch(rejected);
            lixteen::wb::host_detail::InvalidateDesignEvidenceCache();
            return {
                false,
                nlohmann::json({{"ok", false},
                                {"committed", false},
                                {"cancelled_by_user", true},
                                {"rolled_back", true},
                                {"label", rejected.label},
                                {"error", "用户已在确认模式下拒绝并回滚本批修改"}})
                    .dump(),
                "用户已拒绝并回滚事务: " + rejected.label,
            };
        }
    }

    const bool mutatingTool    = isCanvasMutatingTool(aToolName);
    const bool autoSingleBatch = mutatingTool && !m_activeAgentBatch.has_value();
    if (autoSingleBatch)
    {
        m_activeAgentBatch = AgentBatchLedger{std::string(aToolName), 0, 0};
    }

    const int prevSchCommits = m_activeAgentBatch.has_value() ? m_activeAgentBatch->sch_commits : 0;
    const int prevPcbCommits = m_activeAgentBatch.has_value() ? m_activeAgentBatch->pcb_commits : 0;

    auto res = it->second(*this, aToolName, aArgsJson, argsObj);

    if (mutatingTool && res.ok && m_activeAgentBatch.has_value())
    {
        const int deltaSteps = (m_activeAgentBatch->sch_commits - prevSchCommits) +
                               (m_activeAgentBatch->pcb_commits - prevPcbCommits);
        if (deltaSteps > 0 || aToolName == "lib_generate_symbol_and_footprint")
        {
            const std::string toolStr(aToolName);
            if (std::find(m_activeAgentBatch->tool_names.begin(),
                          m_activeAgentBatch->tool_names.end(),
                          toolStr) == m_activeAgentBatch->tool_names.end())
            {
                m_activeAgentBatch->tool_names.push_back(toolStr);
            }
            m_activeAgentBatch->mutated_items_estimate +=
                estimateBatchItemsDelta(res.content_json, std::max(1, deltaSteps));
        }
    }

    if (autoSingleBatch && m_activeAgentBatch.has_value())
    {
        AgentBatchLedger singleBatch = std::move(*m_activeAgentBatch);
        m_activeAgentBatch.reset();
        if (singleBatch.sch_commits > 0 || singleBatch.pcb_commits > 0)
        {
            if (confirmAgentBatchIfConfirmMode(singleBatch))
            {
                m_completedAgentBatches.push_back(std::move(singleBatch));
            }
            else
            {
                rollbackRejectedAgentBatch(singleBatch);
                res = {
                    false,
                    nlohmann::json({{"ok", false},
                                    {"cancelled_by_user", true},
                                    {"rolled_back", true},
                                    {"tool", std::string(aToolName)},
                                    {"error", "用户已在确认模式下拒绝并回滚本次修改"}})
                        .dump(),
                    "用户已拒绝并回滚: " + std::string(aToolName),
                };
            }
        }
    }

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
