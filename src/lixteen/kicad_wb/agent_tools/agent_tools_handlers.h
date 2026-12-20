#pragma once

#include "kicad_wb/lixteen_workbench_host_internal.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Cohesive domain handlers for AI / MCP tools.
// Declared as a single friend struct of LIXTEEN_WORKBENCH_HOST, with each tool domain
// implemented in its own focused translation unit under src/lixteen/kicad_wb/agent_tools/.
struct LixteenAgentToolHandlers
{
    using AgentBatchLedger = LIXTEEN_WORKBENCH_HOST::AgentBatchLedger;
    using HandlerFn        = lixteen::agent::AgentToolResult (*)(
        LIXTEEN_WORKBENCH_HOST&, std::string_view, std::string_view, const nlohmann::json&);

    // --- Shared PCB geometry & design-evidence cache helpers ---
    static void RecordPcbSteps(LIXTEEN_WORKBENCH_HOST& self, const std::string& label, int steps);
    static bool QueryLivePcbGeometry(LIXTEEN_WORKBENCH_HOST&              self,
                                     lixteen::agent::EditorMutationReply& outReply,
                                     std::string&                         outErr);
    static lixteen::agent::PcbOutlineSpec ToPcbOutlineSpec(
        const lixteen::agent::PcbBoardOutlineInfo& info);
    static std::vector<lixteen::agent::PcbFootprintLayoutInput> ToLayoutInputs(
        const std::vector<lixteen::agent::PcbLiveFootprintInfo>& liveFps);
    static std::vector<lixteen::agent::PcbPlacementConstraintReq> ParsePlacementConstraintsJson(
        const nlohmann::json& argsObj);
    static std::vector<lixteen::agent::PcbHeightKeepoutSpec> ParseHeightKeepoutsJson(
        const nlohmann::json& argsObj);
    static std::atomic<std::uint64_t>& DesignEvidenceCacheEpoch();
    static lixteen::ai::DesignEvidenceSnapshot CollectDesignEvidenceFastCached(
        LIXTEEN_WORKBENCH_HOST& self,
        bool                    aOpenClosedPcb);

    // --- 1. Project lifecycle, undo batches & read-only queries (agent_tools_project_query.cpp) ---
    static lixteen::agent::AgentToolResult HandleComputeHardwareFormula(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleDesignQuery(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleProjectGetState(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleProjectCreateOrOpen(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleProjectSaveAll(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleAgentBeginBatch(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleAgentCommitBatch(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleAgentUndoLastCommit(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);

    // --- 2. Symbol & footprint libraries (agent_tools_library.cpp) ---
    static lixteen::agent::AgentToolResult HandleLibSearchSymbols(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleLibSearchFootprints(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleLibInspectPartDetail(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleLibGenerateSymbolAndFootprint(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);

    // --- 3. Schematic editing & synthesis (agent_tools_schematic.cpp) ---
    static lixteen::agent::AgentToolResult HandleSchAddWiresAndLabels(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSchPlaceComponents(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSchConnectPins(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSchAttachPowerAndFlags(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSchModifyOrDeleteItems(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSchSynthesizeModule(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);

    // --- 4. PCB layout, routing, zones & fab export (agent_tools_pcb.cpp) ---
    static lixteen::agent::AgentToolResult HandlePcbAddTracksAndGraphics(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbSyncFromSchematic(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbSetBoardOutline(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbConfigureDesignRules(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbPlaceFootprints(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbEvaluatePlacement(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbAutorouteNets(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbRipupTracks(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbManageCopperZones(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandlePcbExportManufacturingPackage(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);

    // --- 5. ERC/DRC verification, autofix, preview & physics simulation (agent_tools_verify_sim.cpp) ---
    static lixteen::agent::AgentToolResult HandleVerifyRunErcDrcSummary(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleCanvasExportPreviewPng(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleDesignReviewAndAutofix(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSimRunSiAnalysis(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSimRunPiAnalysis(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSimRunThermalAnalysis(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
    static lixteen::agent::AgentToolResult HandleSimRunRfAntennaAnalysis(
        LIXTEEN_WORKBENCH_HOST& self, std::string_view aToolName, std::string_view aArgsJson,
        const nlohmann::json& argsObj);
};
