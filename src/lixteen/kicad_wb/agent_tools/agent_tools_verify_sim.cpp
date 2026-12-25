#include "kicad_wb/agent_tools/agent_tools_handlers.h"

using namespace lixteen::wb::host_detail;

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleVerifyRunErcDrcSummary(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (!self.m_managerFrame || !self.m_managerFrame->IsProjectActive())
    {
        return {false, R"({"ok":false,"error":"当前未打开工程"})", "未打开工程"};
    }
    std::string scope = argsObj.value("scope", "");
    for (char& ch : scope)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    bool runErc = argsObj.value("run_erc", true);
    bool runDrc = argsObj.value("run_drc", true);
    if (scope == "schematic" || scope == "sch" || scope == "erc_only")
    {
        runErc = true;
        runDrc = false;
    }
    else if (scope == "pcb" || scope == "drc_only")
    {
        runErc = false;
        runDrc = true;
    }
    const int offset = std::max(0, argsObj.value("offset", 0));
    const int limit  = std::clamp(argsObj.value("limit", 30), 1, 200);

    self.RunLiveChecks(runErc, runDrc, !self.IsAgentPaneShown());

    const auto ercC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Erc);
    const auto drcC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Drc);
    const auto& all = self.m_messagesBoard.Entries();

    nlohmann::json items = nlohmann::json::array();
    std::size_t    total = 0;
    for (const auto& e : all)
    {
        if (e.source != lixteen::workbench::DiagnosticSource::Erc &&
            e.source != lixteen::workbench::DiagnosticSource::Drc)
        {
            continue;
        }
        if (!runErc && e.source == lixteen::workbench::DiagnosticSource::Erc)
        {
            continue;
        }
        if (!runDrc && e.source == lixteen::workbench::DiagnosticSource::Drc)
        {
            continue;
        }
        if (static_cast<int>(total) >= offset && static_cast<int>(items.size()) < limit)
        {
            items.push_back({
                {"source", e.source == lixteen::workbench::DiagnosticSource::Erc ? "erc" : "drc"},
                {"severity", e.severity == lixteen::workbench::DiagnosticSeverity::Unconnected ? "unconnected" : "violation"},
                {"code", e.code},
                {"title", e.title},
                {"detail", e.detail},
                {"location", e.location},
            });
        }
        ++total;
    }

    const auto record = runDrc ? nlohmann::json::parse(self.LastDrcRunRecord()) : nlohmann::json(nullptr);
    const bool ok = !runDrc || (record.value("engine_finished", false) && !record.value("stale", false));
    const nlohmann::json out = {
        {"ok", ok},
        {"drc_run", record},
        {"erc_count", ercC.total},
        {"drc_count", drcC.total},
        {"drc_unconnected", drcC.unconnected},
        {"pagination", {
            {"offset", offset},
            {"limit", limit},
            {"total_matched", static_cast<int>(total)},
            {"returned", static_cast<int>(items.size())},
            {"has_more", (offset + static_cast<int>(items.size())) < static_cast<int>(total)},
        }},
        {"items", items},
    };
    return {
        ok,
        out.dump(),
        "ERC=" + std::to_string(ercC.total) + ", DRC=" + std::to_string(drcC.total),
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleCanvasExportPreviewPng(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (!self.m_managerFrame || !self.m_managerFrame->IsProjectActive())
        return {false, R"({"ok":false,"error":"当前未打开工程"})", "未打开工程"};

    const std::string editor = argsObj.value("editor", "pcb");
    const int         wPx    = std::clamp(argsObj.value("width_px", 1600), 160, 3200);
    const int         hPx    = std::clamp(argsObj.value("height_px", 1000), 120, 2400);
    std::string       outP   = argsObj.value("output_path", "");
    const bool        isSch  = (editor == "schematic" || editor == "sch");
    const std::filesystem::path projDir(self.m_managerFrame->Prj().GetProjectPath().wc_str());
    if (outP.empty())
    {
        outP = PathToUtf8(projDir / (isSch ? "sch_preview.png" : "pcb_preview.png"));
    }
    else
    {
        const std::filesystem::path rawOut = PathFromUtf8(outP);
        const std::filesystem::path absOut =
            rawOut.is_absolute() ? rawOut.lexically_normal() : (projDir / rawOut).lexically_normal();
        std::string extLow = PathToUtf8(absOut.extension());
        for (char& ch : extLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (IsUncOrDevicePath(absOut) || extLow != ".png")
        {
            return {false, R"({"ok":false,"error":"output_path 必须是本地 .png 文件路径"})", "路径无效"};
        }
        const bool allowedByAutoTest =
            self.isAutoTestModeActive() && !projDir.empty() && IsPathWithinDir(absOut, projDir.parent_path());
        if (!allowedByAutoTest && !IsPathWithinDir(absOut, projDir))
        {
            return {false, R"({"ok":false,"error":"出于安全策略限制，preview PNG 必须导出到当前工程目录内"})", "路径越界"};
        }
        outP = PathToUtf8(absOut);
    }

    lixteen::agent::EditorMutationReply reply;
    if (isSch)
    {
        if (!self.openOrEnsurePlayer(FRAME_SCH, false))
            return {false, R"({"ok":false,"error":"无法打开原理图编辑器"})", "原理图未就绪"};
        lixteen::agent::SchMutationCommand cmd;
        cmd.action          = "export_preview_png";
        cmd.output_path     = outP;
        cmd.image_width_px  = wPx;
        cmd.image_height_px = hPx;
        std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(cmd);
        self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);
        (void)lixteen::agent::ParseEditorMutationReplyJson(payload, reply);
    }
    else
    {
        if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
            return {false, R"({"ok":false,"error":"无法打开 PCB 编辑器"})", "PCB 未就绪"};
        lixteen::agent::PcbMutationCommand cmd;
        cmd.action          = "export_preview_png";
        cmd.output_path     = outP;
        cmd.image_width_px  = wPx;
        cmd.image_height_px = hPx;
        std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
        self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);
        (void)lixteen::agent::ParseEditorMutationReplyJson(payload, reply);
    }

    if (!reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "导出 PNG 失败" : reply.error}}).dump(),
            "导出截图失败",
        };
    }

    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"editor", editor},
            {"output_path", reply.output_path},
            {"width_px", reply.image_width_px},
            {"height_px", reply.image_height_px},
            {"file_size_bytes", reply.file_size_bytes},
        }).dump(),
        "已导出 " + editor + " PNG 预览（" + std::to_string(reply.image_width_px) + "x" +
            std::to_string(reply.image_height_px) + "）",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleDesignReviewAndAutofix(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (!self.m_managerFrame || !self.m_managerFrame->IsProjectActive())
        return {false, R"({"ok":false,"error":"当前未打开工程"})", "未打开工程"};

    std::string mode  = argsObj.value("mode", "diagnose");
    std::string scope = argsObj.value("scope", "auto");
    for (char& ch : mode) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (char& ch : scope) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const int maxRounds = std::clamp(argsObj.value("max_fix_rounds", 2), 1, 3);

    // Respect design stage strictly: never run PCB DRC when scope is schematic or PCB has no footprints yet
    bool doSch = true;
    bool doPcb = false;
    lixteen::agent::EditorMutationReply probeGeo;
    std::string probeErr;
    if (scope == "schematic" || scope == "sch")
    {
        doSch = true;
        doPcb = false;
    }
    else if (scope == "pcb")
    {
        doSch = false;
        doPcb = true;
        (void)QueryLivePcbGeometry(self, probeGeo, probeErr);
    }
    else if (scope == "all")
    {
        doSch = true;
        doPcb = true;
        (void)QueryLivePcbGeometry(self, probeGeo, probeErr);
    }
    else
    {
        doSch = true;
        if (self.LoadedPlayer(FRAME_PCB_EDITOR) != nullptr &&
            QueryLivePcbGeometry(self, probeGeo, probeErr) &&
            !probeGeo.pcb_footprints.empty())
        {
            doPcb = true;
        }
    }

    auto stripSlash = [](const std::string& s) -> std::string
    {
        return (!s.empty() && s.front() == '/') ? s.substr(1) : s;
    };
    auto toLow = [](std::string s) -> std::string
    {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };

    struct ReviewSnapshot
    {
        int                              erc_errors       = 0;
        int                              erc_warnings     = 0;
        int                              drc_errors       = 0;
        int                              drc_unconnected  = 0;
        int                              total_errors     = 0;
        bool                             has_missing_pwr_flag = false;
        bool                             has_silk_overlap     = false;
        bool                             has_unfilled_zone    = false;
        bool                             has_any_zone         = false;
        std::set<std::string>            affected_route_nets;
        std::vector<std::string>         all_non_gnd_nets;
        nlohmann::json                   findings         = nlohmann::json::array();
        nlohmann::json                   proposed_fixes   = nlohmann::json::array();
    };

    auto collectReview = [&]() -> ReviewSnapshot
    {
        ReviewSnapshot snap;
        self.RunLiveChecks(doSch, doPcb, !self.IsAgentPaneShown());

        const auto ercC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Erc);
        const auto drcC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Drc);
        snap.erc_errors      = doSch ? static_cast<int>(ercC.errors) : 0;
        snap.erc_warnings    = doSch ? static_cast<int>(ercC.warnings) : 0;
        snap.drc_errors      = doPcb ? static_cast<int>(drcC.errors) : 0;
        snap.drc_unconnected = doPcb ? static_cast<int>(drcC.unconnected) : 0;
        snap.total_errors    = snap.erc_errors + snap.drc_errors + snap.drc_unconnected;

        std::vector<std::string> boardNets;
        if (doPcb)
        {
            lixteen::agent::EditorMutationReply curGeo;
            std::string gErr;
            if (QueryLivePcbGeometry(self, curGeo, gErr))
            {
                std::set<std::string> netSet;
                for (const auto& fp : curGeo.pcb_footprints)
                {
                    for (const auto& pd : fp.pads)
                    {
                        if (!pd.net_name.empty())
                            netSet.insert(pd.net_name);
                    }
                }
                boardNets.assign(netSet.begin(), netSet.end());
                std::sort(boardNets.begin(), boardNets.end(),
                          [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
                for (const auto& bn : boardNets)
                {
                    const std::string lb = toLow(stripSlash(bn));
                    if (lb != "gnd" && lb != "agnd" && lb != "dgnd" && lb != "pgnd")
                        snap.all_non_gnd_nets.push_back(bn);
                }
                snap.has_any_zone = !curGeo.pcb_zones.empty();
                for (const auto& zn : curGeo.pcb_zones)
                {
                    if (!zn.is_filled)
                        snap.has_unfilled_zone = true;
                }
            }
        }

        auto extractBoardNetsFromText = [&](const std::string& hay) -> std::vector<std::string>
        {
            std::vector<std::string> hits;
            for (const auto& bn : boardNets)
            {
                const std::string stripped = stripSlash(bn);
                auto matchToken = [&](const std::string& needle) -> bool
                {
                    if (needle.size() < 2) return false;
                    std::size_t pos = 0;
                    while ((pos = hay.find(needle, pos)) != std::string::npos)
                    {
                        const bool leftOk = (pos == 0) ||
                            (!std::isalnum(static_cast<unsigned char>(hay[pos - 1])) && hay[pos - 1] != '_' && hay[pos - 1] != '/');
                        const std::size_t end = pos + needle.size();
                        const bool rightOk = (end >= hay.size()) ||
                            (!std::isalnum(static_cast<unsigned char>(hay[end])) && hay[end] != '_');
                        if (leftOk && rightOk) return true;
                        pos += needle.size();
                    }
                    return false;
                };
                if (matchToken(bn) || (!stripped.empty() && matchToken(stripped)))
                    hits.push_back(bn);
            }
            return hits;
        };

        bool needRouteFix = false;
        for (const auto& e : self.m_messagesBoard.Entries())
        {
            if (e.source == lixteen::workbench::DiagnosticSource::Erc && doSch)
            {
                const std::string lowCode  = toLow(e.code);
                const std::string lowTitle = toLow(e.title + " " + e.detail);
                std::string category = "erc_other";
                if (lowCode.find("power_pin_not_driven") != std::string::npos ||
                    lowTitle.find("power_pin_not_driven") != std::string::npos ||
                    lowTitle.find("未驱动") != std::string::npos ||
                    lowTitle.find("pwr_flag") != std::string::npos)
                {
                    category = "erc_missing_pwr_flag";
                    snap.has_missing_pwr_flag = true;
                }
                snap.findings.push_back({
                    {"source", "erc"}, {"category", category},
                    {"code", e.code}, {"title", e.title}, {"detail", e.detail}, {"location", e.location},
                });
            }
            else if (e.source == lixteen::workbench::DiagnosticSource::Drc && doPcb)
            {
                const std::string lowCode = toLow(e.code);
                const std::string hay     = e.title + " " + e.detail;
                const std::string lowHay  = toLow(hay);
                std::string category = "drc_other";

                if (e.severity == lixteen::workbench::DiagnosticSeverity::Unconnected ||
                    lowCode.find("unconnected") != std::string::npos)
                {
                    category = "drc_unrouted_net";
                    needRouteFix = true;
                    for (const auto& nm : extractBoardNetsFromText(hay))
                        snap.affected_route_nets.insert(nm);
                }
                else if (lowCode.find("silk") != std::string::npos)
                {
                    category = "drc_silkscreen_overlap";
                    snap.has_silk_overlap = true;
                }
                else if (lowCode.find("impedance") != std::string::npos ||
                         lowCode.find("track_width") != std::string::npos ||
                         lowCode.find("diff_pair") != std::string::npos)
                {
                    category = "drc_narrow_power_or_impedance";
                    needRouteFix = true;
                    for (const auto& nm : extractBoardNetsFromText(hay))
                        snap.affected_route_nets.insert(nm);
                }
                else if (lowCode.find("clearance") != std::string::npos ||
                         lowCode.find("shorting") != std::string::npos ||
                         lowCode.find("crossing") != std::string::npos ||
                         lowCode.find("dangling") != std::string::npos)
                {
                    category = "drc_clearance_short";
                    needRouteFix = true;
                    for (const auto& nm : extractBoardNetsFromText(hay))
                        snap.affected_route_nets.insert(nm);
                }
                else if (lowHay.find("zone") != std::string::npos || lowHay.find("铺铜") != std::string::npos)
                {
                    category = "drc_unfilled_zone";
                    snap.has_unfilled_zone = true;
                }
                snap.findings.push_back({
                    {"source", "drc"}, {"category", category},
                    {"code", e.code}, {"title", e.title}, {"detail", e.detail}, {"location", e.location},
                });
            }
        }

        if (snap.has_missing_pwr_flag)
        {
            snap.proposed_fixes.push_back({
                {"category", "erc_missing_pwr_flag"},
                {"tool", "sch_attach_power_and_flags"},
                {"description", "为未驱动电源网络补充 PWR_FLAG 电源驱动标志"},
            });
        }
        if (snap.has_silk_overlap)
        {
            snap.proposed_fixes.push_back({
                {"category", "drc_silkscreen_overlap"},
                {"tool", "pcb_place_footprints"},
                {"description", "自动重排丝印位号避让焊盘与板边"},
            });
        }
        if (needRouteFix)
        {
            std::vector<std::string> netsVec(snap.affected_route_nets.begin(), snap.affected_route_nets.end());
            snap.proposed_fixes.push_back({
                {"category", "drc_routing_or_impedance"},
                {"tool", "pcb_autoroute_nets"},
                {"affected_nets", netsVec},
                {"description", "拆线并基于层叠阻抗与参考平面重布受影响网络"},
            });
        }
        if (snap.has_unfilled_zone || (needRouteFix && snap.has_any_zone))
        {
            snap.proposed_fixes.push_back({
                {"category", "drc_unfilled_zone"},
                {"tool", "pcb_manage_copper_zones"},
                {"description", "全板重新灌铜并更新热焊盘与参考平面"},
            });
        }
        return snap;
    };

    const ReviewSnapshot baseline = collectReview();
    const std::string    stageStr = doPcb ? "schematic_and_pcb" : "schematic_only";

    if (mode != "apply_verified" || baseline.proposed_fixes.empty())
    {
        return {
            true,
            nlohmann::json({
                {"ok", true},
                {"mode", mode},
                {"scope", scope},
                {"design_stage", stageStr},
                {"baseline", {
                    {"erc_errors", baseline.erc_errors},
                    {"erc_warnings", baseline.erc_warnings},
                    {"drc_errors", baseline.drc_errors},
                    {"drc_unconnected", baseline.drc_unconnected},
                    {"total_errors", baseline.total_errors},
                }},
                {"findings", baseline.findings},
                {"proposed_fixes", baseline.proposed_fixes},
                {"applied", false},
                {"rolled_back", false},
            }).dump(),
            "诊断完成：ERC错误=" + std::to_string(baseline.erc_errors) +
                "，DRC错误=" + std::to_string(baseline.drc_errors) +
                "，未连接=" + std::to_string(baseline.drc_unconnected) +
                "，可执行修复项=" + std::to_string(baseline.proposed_fixes.size()),
        };
    }

    // Execute verified atomic fix rounds with strict step tracking & automatic rollback on regression
    const auto savedOuterBatch = self.m_activeAgentBatch;
    self.m_activeAgentBatch         = AgentBatchLedger{"AI 自动审查修复", 0, 0};

    nlohmann::json executedActions = nlohmann::json::array();
    ReviewSnapshot current         = baseline;
    int            roundsRun       = 0;

    for (int round = 0; round < maxRounds && current.total_errors > 0 && !current.proposed_fixes.empty(); ++round)
    {
        ++roundsRun;
        bool didAnyInRound = false;

        // 1. Fix missing PWR_FLAG in schematic
        if (doSch && current.has_missing_pwr_flag)
        {
            lixteen::agent::SchMutationCommand qCmd;
            qCmd.action = "query_sheet_geometry";
            std::string qPay = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(qCmd);
            self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, qPay, self.m_managerFrame);
            lixteen::agent::EditorMutationReply sg;
            if (lixteen::agent::ParseEditorMutationReplyJson(qPay, sg) && sg.ok)
            {
                std::set<std::string> alreadyFlagged;
                for (const auto& s : sg.sheet_symbols)
                {
                    if (s.lib_id.find("PWR_FLAG") != std::string::npos && !s.pins.empty())
                        alreadyFlagged.insert(s.pins.front().net_name);
                }
                nlohmann::json paArr = nlohmann::json::array();
                std::set<std::string> queuedNets;
                for (const auto& s : sg.sheet_symbols)
                {
                    if (s.is_power) continue;
                    for (const auto& p : s.pins)
                    {
                        if (p.elec_type == "power_in" && !p.net_name.empty() &&
                            alreadyFlagged.count(p.net_name) == 0 && queuedNets.insert(p.net_name).second)
                        {
                            paArr.push_back({{"pin", s.ref + "." + p.number}, {"power_net", p.net_name}, {"add_pwr_flag", true}});
                        }
                    }
                }
                if (!paArr.empty())
                {
                    const auto r = self.executeAgentToolOnMainThread(
                        "sch_attach_power_and_flags",
                        nlohmann::json({{"commit_label", "AI 自动补充 PWR_FLAG"}, {"power_attachments", paArr}}).dump());
                    executedActions.push_back({{"round", round + 1}, {"tool", "sch_attach_power_and_flags"}, {"ok", r.ok}, {"summary", r.summary_text}});
                    if (r.ok) didAnyInRound = true;
                }
            }
        }

        // 2. Fix silkscreen overlap
        if (doPcb && current.has_silk_overlap)
        {
            const auto r = self.executeAgentToolOnMainThread(
                "pcb_place_footprints",
                nlohmann::json({
                    {"auto_layout", false},
                    {"adjust_silkscreen", true},
                    {"commit_label", "AI 自动修复丝印重叠"},
                }).dump());
            executedActions.push_back({{"round", round + 1}, {"tool", "pcb_place_footprints"}, {"ok", r.ok}, {"summary", r.summary_text}});
            if (r.ok) didAnyInRound = true;
        }

        // 3. Fix unrouted / clearance / impedance nets
        bool reroutedAny = false;
        if (doPcb && (current.drc_unconnected > 0 || !current.affected_route_nets.empty()))
        {
            nlohmann::json routeArgs = {
                {"ripup_existing", true},
                {"auto_impedance", true},
                {"auto_detect_diff_pairs", true},
                {"grid_step_mm", 0.25},
                {"allow_vias", true},
                {"commit_label", "AI 自动审查重布修复"},
            };
            if (round == 0 && !current.affected_route_nets.empty())
            {
                routeArgs["nets"] = std::vector<std::string>(
                    current.affected_route_nets.begin(), current.affected_route_nets.end());
            }
            else if (round == 0 && !current.all_non_gnd_nets.empty())
            {
                routeArgs["nets"] = current.all_non_gnd_nets;
            }
            const auto r = self.executeAgentToolOnMainThread("pcb_autoroute_nets", routeArgs.dump());
            executedActions.push_back({{"round", round + 1}, {"tool", "pcb_autoroute_nets"}, {"ok", r.ok}, {"summary", r.summary_text}});
            if (r.ok)
            {
                didAnyInRound = true;
                reroutedAny   = true;
            }
        }

        // 4. Refill copper zones if stale/unfilled or after track re-route
        if (doPcb && (current.has_unfilled_zone || (reroutedAny && current.has_any_zone)))
        {
            const auto r = self.executeAgentToolOnMainThread(
                "pcb_manage_copper_zones",
                nlohmann::json({{"action", "refill_all"}, {"commit_label", "AI 自动重灌铺铜"}}).dump());
            executedActions.push_back({{"round", round + 1}, {"tool", "pcb_manage_copper_zones"}, {"ok", r.ok}, {"summary", r.summary_text}});
            if (r.ok) didAnyInRound = true;
        }

        if (!didAnyInRound)
            break;

        current = collectReview();
    }

    const int schDelta = self.m_activeAgentBatch.has_value() ? self.m_activeAgentBatch->sch_commits : 0;
    const int pcbDelta = self.m_activeAgentBatch.has_value() ? self.m_activeAgentBatch->pcb_commits : 0;
    self.m_activeAgentBatch = savedOuterBatch;

    const bool mutated     = (schDelta > 0 || pcbDelta > 0);
    const bool regressed   = mutated && (current.total_errors > baseline.total_errors ||
                                         (baseline.total_errors > 0 && current.total_errors >= baseline.total_errors));
    bool       rolledBack  = false;
    if (regressed)
    {
        if (schDelta > 0) (void)self.undoSchStep(schDelta);
        if (pcbDelta > 0) (void)self.undoPcbStep(pcbDelta);
        current    = collectReview();
        rolledBack = true;
    }
    else if (mutated)
    {
        if (self.m_activeAgentBatch.has_value())
        {
            self.m_activeAgentBatch->sch_commits += schDelta;
            self.m_activeAgentBatch->pcb_commits += pcbDelta;
        }
        else
        {
            self.m_completedAgentBatches.push_back({"AI 自动审查修复", schDelta, pcbDelta});
        }
    }
    self.SyncAllPlayerTitles();
    if (self.m_agentPane) self.m_agentPane->RefreshPaneState();

    const bool okResult = !rolledBack && (current.total_errors <= baseline.total_errors);
    return {
        okResult,
        nlohmann::json({
            {"ok", okResult},
            {"mode", mode},
            {"scope", scope},
            {"design_stage", stageStr},
            {"rounds_run", roundsRun},
            {"baseline", {
                {"erc_errors", baseline.erc_errors},
                {"drc_errors", baseline.drc_errors},
                {"drc_unconnected", baseline.drc_unconnected},
                {"total_errors", baseline.total_errors},
            }},
            {"after", {
                {"erc_errors", current.erc_errors},
                {"drc_errors", current.drc_errors},
                {"drc_unconnected", current.drc_unconnected},
                {"total_errors", current.total_errors},
            }},
            {"applied", mutated && !rolledBack},
            {"rolled_back", rolledBack},
            {"undo_ready", mutated && !rolledBack},
            {"committed_sch_steps", rolledBack ? 0 : schDelta},
            {"committed_pcb_steps", rolledBack ? 0 : pcbDelta},
            {"executed_actions", executedActions},
            {"remaining_findings", current.findings},
            {"undoable_batches", self.GetUndoableAgentBatchCount()},
        }).dump(),
        rolledBack
            ? "自动修复未使违规严格减少，已自动回滚至修复前状态"
            : ("已验证修复：总错误 " + std::to_string(baseline.total_errors) + " -> " +
               std::to_string(current.total_errors) + "（支持 Ctrl+Z 撤销）"),
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSimRunSiAnalysis(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    lixteen::sim::SimBoardSnapshot snap;
    std::string snapErr;
    if (!self.BuildLiveSimBoardSnapshot(snap, snapErr))
        return {false, nlohmann::json({{"ok", false}, {"error", snapErr}}).dump(), snapErr};

    lixteen::sim::SiAnalysisRequest req;
    req.target_net           = argsObj.value("target_net", std::string());
    req.partner_net          = argsObj.value("partner_net", std::string());
    if (argsObj.contains("bit_rate_gbps") && !argsObj["bit_rate_gbps"].is_number())
        return {false, R"({"ok":false,"error":"速率必须为数字"})", "速率输入无效"};
    req.bit_rate_gbps        = argsObj.value("bit_rate_gbps", 1.0);
    req.rise_time_ps         = std::clamp(argsObj.value("rise_time_ps", 150.0), 10.0, 2000.0);
    req.termination_z_ohm    = std::clamp(argsObj.value("termination_z_ohm", 50.0), 10.0, 1000.0);
    req.ibis_file_path       = argsObj.value("ibis_file_path", std::string());
    req.touchstone_file_path = argsObj.value("touchstone_file_path", std::string());

    const auto res = lixteen::sim::RunSiAnalysis(snap, req);
    bool overlayPushed = false;
    if (res.ok && argsObj.value("apply_pcb_overlay", false))
        overlayPushed = self.PushMultiphysicsOverlayToPcb(res.pcb_overlay);

    nlohmann::json discs = nlohmann::json::array();
    for (const auto& d : res.discontinuities)
    {
        discs.push_back({
            {"distance_mm", d.distance_mm}, {"z_measured_ohm", d.z_measured_ohm},
            {"z_expected_ohm", d.z_expected_ohm}, {"x_mm", d.x_mm}, {"y_mm", d.y_mm},
            {"cause", d.cause}, {"severity", d.severity},
        });
    }
    return {
        res.ok,
        nlohmann::json({
            {"ok", res.ok},
            {"solver_engine", res.solver_engine},
            {"elapsed_ms", res.elapsed_ms},
            {"error", res.error},
            {"net_name", res.net_name},
            {"copper_layers", static_cast<int>(snap.stackup.copper_layers.size())},
            {"is_differential", res.is_differential},
            {"total_length_mm", res.total_length_mm},
            {"total_delay_ps", res.total_delay_ps},
            {"nominal_z0_ohm", res.nominal_z0_ohm},
            {"tdr_z_min_ohm", res.tdr_z_min_ohm},
            {"tdr_z_max_ohm", res.tdr_z_max_ohm},
            {"via_count", res.via_count},
            {"max_via_stub_mm", res.max_via_stub_mm},
            {"predicted_stub_notch_ghz", res.predicted_stub_notch_ghz},
            {"plane_split_count", res.plane_split_count},
            {"eye_height_mv", res.eye_height_mv},
            {"eye_width_ps", res.eye_width_ps},
            {"eye_width_ui", res.eye_width_ui},
            {"jitter_pp_ps", res.jitter_pp_ps},
            {"next_peak_pct", res.next_peak_pct},
            {"fext_peak_pct", res.fext_peak_pct},
            {"bw_3db_ghz", res.bw_3db_ghz},
            {"s21_nyquist_db", res.s21_nyquist_db},
            {"worst_s11_inband_db", res.worst_s11_inband_db},
            {"discontinuities", discs},
            {"overlay_pushed", overlayPushed},
        }).dump(),
        res.ok ? ("SI 仿真完成 (" + res.net_name + "): Z0=" + std::to_string(static_cast<int>(std::round(res.nominal_z0_ohm))) +
                  "Ω, 眼高=" + std::to_string(static_cast<int>(std::round(res.eye_height_mv))) + "mV")
               : ("SI 仿真失败: " + res.error),
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSimRunPiAnalysis(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    lixteen::sim::SimBoardSnapshot snap;
    std::string snapErr;
    if (!self.BuildLiveSimBoardSnapshot(snap, snapErr))
        return {false, nlohmann::json({{"ok", false}, {"error", snapErr}}).dump(), snapErr};

    lixteen::sim::PiAnalysisRequest req;
    req.power_net         = argsObj.value("power_net", std::string());
    req.return_net        = argsObj.value("return_net", std::string("GND"));
    req.nominal_voltage_v = std::clamp(argsObj.value("nominal_voltage_v", 3.3), 0.5, 48.0);
    req.total_load_a      = std::clamp(argsObj.value("total_load_a", 2.0), 0.05, 100.0);
    req.board_temp_c      = std::clamp(argsObj.value("board_temp_c", 25.0), -40.0, 150.0);
    req.max_ripple_pct    = std::clamp(argsObj.value("max_ripple_pct", 5.0), 0.5, 25.0);

    const auto res = lixteen::sim::RunPiAnalysis(snap, req);
    bool overlayPushed = false;
    if (res.ok && argsObj.value("apply_pcb_overlay", false))
        overlayPushed = self.PushMultiphysicsOverlayToPcb(res.pcb_overlay);

    return {
        res.ok,
        nlohmann::json({
            {"ok", res.ok},
            {"solver_engine", res.solver_engine},
            {"elapsed_ms", res.elapsed_ms},
            {"error", res.error},
            {"power_net", res.power_net},
            {"copper_layers", static_cast<int>(snap.stackup.copper_layers.size())},
            {"nominal_voltage_v", res.nominal_voltage_v},
            {"min_voltage_v", res.min_voltage_v},
            {"max_ir_drop_mv", res.max_ir_drop_mv},
            {"max_ir_drop_pct", res.max_ir_drop_pct},
            {"effective_dc_r_mohm", res.effective_dc_r_mohm},
            {"max_current_density_a_mm2", res.max_current_density_a_mm2},
            {"dcir_unknowns", res.dcir_unknowns},
            {"dcir_iterations", res.dcir_iterations},
            {"dcir_residual", res.dcir_residual},
            {"overloaded_via_count", res.overloaded_via_count},
            {"z_target_ohm", res.z_target_ohm},
            {"z_peak_ohm", res.z_peak_ohm},
            {"z_peak_freq_mhz", res.z_peak_freq_mhz},
            {"plane_cap_nf", res.plane_cap_nf},
            {"decap_count", res.decap_count},
            {"pdn_meets_target", res.pdn_meets_target},
            {"overlay_pushed", overlayPushed},
        }).dump(),
        res.ok ? ("PI 仿真完成 (" + res.power_net + "): 最大压降 " +
                  std::to_string(static_cast<int>(std::round(res.max_ir_drop_mv))) + " mV")
               : ("PI 仿真失败: " + res.error),
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSimRunThermalAnalysis(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    lixteen::sim::SimBoardSnapshot snap;
    std::string snapErr;
    if (!self.BuildLiveSimBoardSnapshot(snap, snapErr))
        return {false, nlohmann::json({{"ok", false}, {"error", snapErr}}).dump(), snapErr};

    lixteen::sim::ThermalAnalysisRequest req;
    req.ambient_temp_c       = std::clamp(argsObj.value("ambient_temp_c", 25.0), -40.0, 125.0);
    req.h_conv_top_w_m2k     = std::clamp(argsObj.value("h_conv_top_w_m2k", 10.0), 1.0, 200.0);
    req.h_conv_bot_w_m2k     = std::clamp(argsObj.value("h_conv_bot_w_m2k", 6.0), 1.0, 200.0);
    req.run_transient        = argsObj.value("run_transient", true);
    req.transient_duration_s = std::clamp(argsObj.value("transient_duration_s", 60.0), 5.0, 3600.0);
    req.export_calculix_inp  = argsObj.value("export_calculix_inp", false);
    req.calculix_inp_path    = argsObj.value("calculix_inp_path", std::string());

    if (!argsObj.value("allow_assumed_power", false))
        return {false, R"({"ok":false,"error":"未指定实测功耗。如仅需估算，请明确启用 allow_assumed_power。","release_ready":false})",
                "缺少功耗数据，未运行热估算"};
    const auto res = lixteen::sim::RunThermalAnalysis(snap, req);
    bool overlayPushed = false;
    if (res.ok && argsObj.value("apply_pcb_overlay", false))
        overlayPushed = self.PushMultiphysicsOverlayToPcb(res.pcb_overlay);

    nlohmann::json comps = nlohmann::json::array();
    for (const auto& c : res.component_reports)
    {
        comps.push_back({
            {"ref", c.ref}, {"power_w", c.power_w}, {"t_board_c", c.t_board_c},
            {"t_junction_c", c.t_junction_c}, {"tj_max_c", c.tj_max_c},
            {"margin_c", c.margin_c}, {"over_temp", c.over_temp},
        });
    }
    return {
        res.ok,
        nlohmann::json({
            {"ok", res.ok},
            {"solver_engine", res.solver_engine},
            {"elapsed_ms", res.elapsed_ms},
            {"error", res.error},
            {"ambient_temp_c", res.ambient_temp_c},
            {"total_power_w", res.total_power_w},
            {"max_board_temp_c", res.max_board_temp_c},
            {"min_board_temp_c", res.min_board_temp_c},
            {"avg_board_temp_c", res.avg_board_temp_c},
            {"max_junction_temp_c", res.max_junction_temp_c},
            {"energy_balance_err_pct", res.energy_balance_err_pct},
            {"uses_assumed_power", res.pcb_overlay.uses_assumed_power},
            {"release_ready", false},
            {"fvm_nodes", res.fvm_nodes},
            {"fvm_layers", res.fvm_layers},
            {"thermal_vias_modeled", res.thermal_vias_modeled},
            {"over_temp_count", res.over_temp_count},
            {"component_reports", comps},
            {"calculix_inp_generated", !res.calculix_inp_excerpt.empty()},
            {"overlay_pushed", overlayPushed},
        }).dump(),
        res.ok ? ("假设功耗热估算完成，最高板温 " + std::to_string(static_cast<int>(std::round(res.max_board_temp_c))) +
                  "°C, 最高结温 " + std::to_string(static_cast<int>(std::round(res.max_junction_temp_c))) + "°C")
               : ("3D 热仿真失败: " + res.error),
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSimRunRfAntennaAnalysis(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    lixteen::sim::SimBoardSnapshot snap;
    std::string snapErr;
    if (!self.BuildLiveSimBoardSnapshot(snap, snapErr))
        return {false, nlohmann::json({{"ok", false}, {"error", snapErr}}).dump(), snapErr};

    lixteen::sim::RfAntennaRequest req;
    req.antenna_net      = argsObj.value("antenna_net", std::string("RF_ANT"));
    req.ground_net       = argsObj.value("ground_net", std::string("GND"));
    req.f_min_ghz        = std::clamp(argsObj.value("f_min_ghz", 1.5), 0.3, 15.0);
    req.f_max_ghz        = std::clamp(argsObj.value("f_max_ghz", 3.5), req.f_min_ghz + 0.2, 20.0);
    req.center_freq_ghz  = 0.5 * (req.f_min_ghz + req.f_max_ghz);
    const double lenMm   = argsObj.value("antenna_length_mm", 0.0);
    if (lenMm > 1.0) req.antenna_length_mm = lenMm;
    const std::string topo = argsObj.value("topology", std::string("auto"));
    if (topo == "ifa") req.topology = lixteen::sim::RfAntennaTopology::Ifa24Ghz;
    else if (topo == "meander") req.topology = lixteen::sim::RfAntennaTopology::Meander24Ghz;
    else if (topo == "patch") req.topology = lixteen::sim::RfAntennaTopology::MicrostripPatch;
    else if (topo == "dipole") req.topology = lixteen::sim::RfAntennaTopology::HalfWaveDipole;
    else req.topology = lixteen::sim::RfAntennaTopology::AutoFromBoard;
    req.export_openems_xml = argsObj.value("export_openems_xml", false);
    req.openems_xml_path   = argsObj.value("openems_xml_path", std::string());

    const auto res = lixteen::sim::RunRfAntennaFdtd(snap, req);
    bool overlayPushed = false;
    if (res.ok && argsObj.value("apply_pcb_overlay", false))
        overlayPushed = self.PushMultiphysicsOverlayToPcb(res.pcb_overlay);

    return {
        res.ok,
        nlohmann::json({
            {"ok", res.ok},
            {"solver_engine", res.solver_engine},
            {"elapsed_ms", res.elapsed_ms},
            {"error", res.error},
            {"antenna_net", req.antenna_net},
            {"topology", topo},
            {"uses_template_geometry", res.pcb_overlay.uses_template_geometry},
            {"geometry_source", res.pcb_overlay.geometry_source_label},
            {"grid_dims", {res.grid_nx, res.grid_ny, res.grid_nz}},
            {"dt_ps", res.dt_ps},
            {"cfl_ratio", res.cfl_ratio},
            {"time_steps", res.time_steps},
            {"stable", res.stable},
            {"resonant_freq_ghz", res.resonant_freq_ghz},
            {"min_s11_db", res.min_s11_db},
            {"min_vswr", res.min_vswr},
            {"bw_10db_mhz", res.bw_10db_mhz},
            {"z_at_resonance_r", res.z_at_resonance_r},
            {"z_at_resonance_x", res.z_at_resonance_x},
            {"peak_directivity_dbi", res.peak_directivity_dbi},
            {"peak_gain_dbi", res.peak_gain_dbi},
            {"radiation_efficiency_pct", res.radiation_efficiency_pct},
            {"openems_xml_generated", !res.openems_csx_xml.empty()},
            {"overlay_pushed", overlayPushed},
        }).dump(),
        res.ok ? ("RF FDTD 全波仿真完成: f0=" + std::to_string(res.resonant_freq_ghz).substr(0, 4) +
                  " GHz, min S11=" + std::to_string(res.min_s11_db).substr(0, 5) + " dB")
               : ("RF FDTD 仿真失败: " + res.error),
    };
}

