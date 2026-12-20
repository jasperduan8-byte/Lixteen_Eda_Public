#include "kicad_wb/agent_tools/agent_tools_handlers.h"

using namespace lixteen::wb::host_detail;

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSchAddWiresAndLabels(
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
    if (!self.openOrEnsurePlayer(FRAME_SCH, false))
    {
        return {false, R"({"ok":false,"error":"无法打开原理图编辑器"})", "原理图未就绪"};
    }

    lixteen::agent::SchMutationCommand cmd;
    cmd.action       = "add_items";
    cmd.commit_label = argsObj.value("commit_label", "Lixteen AI 原理图修改");
    if (argsObj.contains("wires") && argsObj["wires"].is_array())
    {
        for (const auto& w : argsObj["wires"])
        {
            if (w.is_object())
            {
                cmd.wires.push_back({
                    w.value("x1_mm", 0.0), w.value("y1_mm", 0.0),
                    w.value("x2_mm", 0.0), w.value("y2_mm", 0.0),
                });
            }
        }
    }
    if (argsObj.contains("labels") && argsObj["labels"].is_array())
    {
        for (const auto& l : argsObj["labels"])
        {
            if (l.is_object())
            {
                cmd.labels.push_back({
                    l.value("text", ""),
                    l.value("x_mm", 0.0),
                    l.value("y_mm", 0.0),
                    l.value("kind", "local"),
                    l.value("angle_deg", 0),
                    l.value("justify", ""),
                });
            }
        }
    }
    if (argsObj.contains("junctions") && argsObj["junctions"].is_array())
    {
        for (const auto& jc : argsObj["junctions"])
        {
            if (jc.is_object())
            {
                cmd.junctions.push_back({
                    jc.value("x_mm", 0.0),
                    jc.value("y_mm", 0.0),
                });
            }
        }
    }

    std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "原理图修改失败" : reply.error}}).dump(),
            "原理图修改失败",
        };
    }

    const int schSteps = reply.committed_steps > 0 ? reply.committed_steps : 1;
    if (self.m_activeAgentBatch.has_value())
    {
        self.m_activeAgentBatch->sch_commits += schSteps;
    }
    else
    {
        self.m_completedAgentBatches.push_back({cmd.commit_label, schSteps, 0});
    }
    self.SyncAllPlayerTitles();
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"created_count", static_cast<int>(reply.created_uuids.size())},
            {"created_uuids", reply.created_uuids},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "原理图新增 " + std::to_string(reply.created_uuids.size()) + " 个图元",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSchPlaceComponents(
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
    if (!self.openOrEnsurePlayer(FRAME_SCH, false))
    {
        return {false, R"({"ok":false,"error":"无法打开原理图编辑器"})", "原理图未就绪"};
    }
    if (!argsObj.contains("components") || !argsObj["components"].is_array() ||
        argsObj["components"].empty())
    {
        return {false, R"({"ok":false,"error":"components 不能为空数组"})", "参数缺失"};
    }

    const bool autoLayout = argsObj.value("auto_layout", true);
    std::vector<std::string> rawLibIds;
    std::vector<std::string> rawFps;
    for (const auto& c : argsObj["components"])
    {
        rawLibIds.push_back(c.value("lib_id", ""));
        rawFps.push_back(c.value("footprint", ""));
    }

    std::vector<std::string> resolvedIds, resolvedFps;
    std::string provErr;
    if (!self.autoProvisionSymbolsAndFootprints(rawLibIds, rawFps, resolvedIds, resolvedFps, provErr))
    {
        return {false, nlohmann::json({{"ok", false}, {"error", provErr}}).dump(), "自动准备符号库失败"};
    }

    // Query current sheet obstacles to ensure zero overlap with already placed symbols.
    lixteen::agent::SchMutationCommand queryCmd;
    queryCmd.action = "query_sheet_geometry";
    std::string queryPayload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(queryCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, queryPayload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply geomReply;
    (void)lixteen::agent::ParseEditorMutationReplyJson(queryPayload, geomReply);

    std::vector<lixteen::agent::SchPlacedObstacleBox> existingObs;
    for (const auto& s : geomReply.sheet_symbols)
    {
        if (s.is_power) continue;
        existingObs.push_back({
            s.ref,
            s.full_min_x_mm - 2.54,
            s.full_min_y_mm - 2.54,
            s.full_max_x_mm + 2.54,
            s.full_max_y_mm + 2.54,
        });
    }

    std::vector<lixteen::agent::SchLayoutComponentRequest> layoutReqs;
    const auto& comps = argsObj["components"];
    layoutReqs.reserve(comps.size());
    for (std::size_t i = 0; i < comps.size(); ++i)
    {
        const auto& c = comps[i];
        lixteen::agent::SchLayoutComponentRequest lr;
        lr.ref          = c.value("ref", "U?");
        lr.zone_hint    = c.value("zone_hint", "");
        const bool hasXY = c.contains("x_mm") && c.contains("y_mm") &&
                           c["x_mm"].is_number() && c["y_mm"].is_number();
        if (hasXY && (!autoLayout || !lr.has_explicit_pos))
        {
            lr.has_explicit_pos = true;
            lr.explicit_x_mm    = c["x_mm"].get<double>();
            lr.explicit_y_mm    = c["y_mm"].get<double>();
        }
        if (autoLayout && !hasXY)
        {
            lr.has_explicit_pos = false;
        }
        // Query estimated span from built-in if available
        lixteen::agent::SynthSymbolSpec tmpl;
        if (lixteen::agent::TryBuildBuiltinSymbolSpec(resolvedIds[i], tmpl))
        {
            double bw = 10.16, bh = 10.16;
            (void)lixteen::agent::SynthesizeKiCadSymbolEntry(tmpl, nullptr, &bw, &bh);
            lr.span_w_mm = bw + 10.16;
            lr.span_h_mm = bh + 7.62;
        }
        else
        {
            lr.span_w_mm = 25.40;
            lr.span_h_mm = 17.78;
        }
        layoutReqs.push_back(std::move(lr));
    }

    const auto computedXY = lixteen::agent::ComputeSchematicBlockLayout(existingObs, layoutReqs);

    lixteen::agent::SchMutationCommand placeCmd;
    placeCmd.action       = "place_symbols";
    placeCmd.commit_label = argsObj.value("commit_label", "Lixteen AI 自动放置原理图器件");
    for (std::size_t i = 0; i < comps.size(); ++i)
    {
        const auto& c = comps[i];
        lixteen::agent::SchPlaceSymbolSpec pspec;
        pspec.lib_id    = resolvedIds[i];
        pspec.ref       = c.value("ref", "U?");
        pspec.value     = c.value("value", "");
        pspec.footprint = resolvedFps[i];
        pspec.angle_deg = c.value("angle_deg", 0);
        pspec.mirror_x  = c.value("mirror_x", false);
        pspec.mirror_y  = c.value("mirror_y", false);
        pspec.unit      = std::max(1, c.value("unit", 1));
        if (c.contains("x_mm") && c.contains("y_mm") && !autoLayout)
        {
            pspec.x_mm = lixteen::agent::SnapToGrid100MilMm(c["x_mm"].get<double>());
            pspec.y_mm = lixteen::agent::SnapToGrid100MilMm(c["y_mm"].get<double>());
        }
        else
        {
            pspec.x_mm = computedXY[i].x_mm;
            pspec.y_mm = computedXY[i].y_mm;
        }
        placeCmd.symbols.push_back(std::move(pspec));
    }

    std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(placeCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "批量放置原理图器件失败" : reply.error}}).dump(),
            "原理图放置器件失败",
        };
    }

    if (self.m_activeAgentBatch.has_value())
    {
        ++self.m_activeAgentBatch->sch_commits;
    }
    else
    {
        self.m_completedAgentBatches.push_back({placeCmd.commit_label, 1, 0});
    }
    self.SyncAllPlayerTitles();
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }

    nlohmann::json placedArr = nlohmann::json::array();
    for (const auto& s : reply.sheet_symbols)
    {
        if (std::find(reply.created_uuids.begin(), reply.created_uuids.end(), s.uuid) ==
            reply.created_uuids.end())
        {
            continue;
        }
        nlohmann::json pArr = nlohmann::json::array();
        for (const auto& p : s.pins)
        {
            pArr.push_back({
                {"number", p.number},
                {"name", p.name},
                {"electrical_type", p.elec_type},
                {"x_mm", p.x_mm},
                {"y_mm", p.y_mm},
                {"out_dx", p.out_dx},
                {"out_dy", p.out_dy},
                {"net_name", p.net_name},
            });
        }
        placedArr.push_back({
            {"uuid", s.uuid},
            {"ref", s.ref},
            {"value", s.value},
            {"lib_id", s.lib_id},
            {"footprint", s.footprint},
            {"x_mm", s.x_mm},
            {"y_mm", s.y_mm},
            {"body_bbox_mm", {
                {"min_x", s.body_min_x_mm}, {"min_y", s.body_min_y_mm},
                {"max_x", s.body_max_x_mm}, {"max_y", s.body_max_y_mm},
            }},
            {"pins", pArr},
        });
    }

    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"placed_count", static_cast<int>(placedArr.size())},
            {"created_uuids", reply.created_uuids},
            {"components", placedArr},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "原理图已网格放置 " + std::to_string(placedArr.size()) + " 个器件",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSchConnectPins(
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
    if (!self.openOrEnsurePlayer(FRAME_SCH, false))
    {
        return {false, R"({"ok":false,"error":"无法打开原理图编辑器"})", "原理图未就绪"};
    }
    if (!argsObj.contains("connections") || !argsObj["connections"].is_array() ||
        argsObj["connections"].empty())
    {
        return {false, R"({"ok":false,"error":"connections 不能为空"})", "参数缺失"};
    }

    lixteen::agent::SchMutationCommand queryCmd;
    queryCmd.action = "query_sheet_geometry";
    std::string queryPayload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(queryCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, queryPayload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply geomReply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(queryPayload, geomReply) || !geomReply.ok)
    {
        return {false, R"({"ok":false,"error":"查询原理图实时引脚几何失败"})", "几何读取失败"};
    }

    std::vector<lixteen::agent::SchPlacedObstacleBox> obs;
    std::vector<lixteen::agent::SchRouterPin>         rpins;
    for (const auto& s : geomReply.sheet_symbols)
    {
        if (!s.is_power)
        {
            obs.push_back({s.ref, s.body_min_x_mm, s.body_min_y_mm, s.body_max_x_mm, s.body_max_y_mm});
        }
        for (const auto& p : s.pins)
        {
            rpins.push_back({
                s.ref, p.number, p.name, p.x_mm, p.y_mm, p.out_dx, p.out_dy, p.net_name, s.is_power});
        }
    }
    std::vector<lixteen::agent::SchRouterWireSegment> exWires;
    for (const auto& w : geomReply.sheet_wires)
    {
        exWires.push_back({w.x1_mm, w.y1_mm, w.x2_mm, w.y2_mm, w.net_name});
    }

    std::vector<lixteen::agent::SchRouterConnectionReq> reqs;
    for (const auto& c : argsObj["connections"])
    {
        if (!c.is_object()) continue;
        lixteen::agent::SchRouterConnectionReq req;
        if (c.contains("pins") && c["pins"].is_array())
        {
            for (const auto& ep : c["pins"])
            {
                if (ep.is_string() && !ep.get<std::string>().empty())
                {
                    req.endpoints.push_back(ep.get<std::string>());
                }
            }
        }
        else
        {
            const std::string f = c.value("from", "");
            const std::string t = c.value("to", "");
            if (!f.empty()) req.endpoints.push_back(f);
            if (!t.empty()) req.endpoints.push_back(t);
        }
        req.net_name = c.value("net_name", "");
        req.style    = c.value("style", "auto");
        if (!req.endpoints.empty())
        {
            reqs.push_back(std::move(req));
        }
    }

    const auto routed =
        lixteen::agent::RouteSchematicManhattanConnections(obs, rpins, exWires, reqs);

    if (routed.wires.empty() && routed.labels.empty())
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", "未生成有效连线"}, {"warnings", routed.warnings}}).dump(),
            "语义连线未产生导线",
        };
    }

    lixteen::agent::SchMutationCommand addCmd;
    addCmd.action       = "add_items";
    addCmd.commit_label = argsObj.value("commit_label", "Lixteen AI 曼哈顿自动连线");
    for (const auto& w : routed.wires)
    {
        addCmd.wires.push_back({w.x1_mm, w.y1_mm, w.x2_mm, w.y2_mm, w.net_name});
    }
    for (const auto& jc : routed.junctions)
    {
        addCmd.junctions.push_back({jc.x_mm, jc.y_mm});
    }
    for (const auto& lbl : routed.labels)
    {
        addCmd.labels.push_back({lbl.text, lbl.x_mm, lbl.y_mm, lbl.kind, lbl.angle_deg, lbl.justify});
    }

    std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(addCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "写入原理图连线失败" : reply.error}}).dump(),
            "原理图连线失败",
        };
    }

    if (self.m_activeAgentBatch.has_value())
    {
        ++self.m_activeAgentBatch->sch_commits;
    }
    else
    {
        self.m_completedAgentBatches.push_back({addCmd.commit_label, 1, 0});
    }
    self.SyncAllPlayerTitles();
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"wire_count", static_cast<int>(routed.wires.size())},
            {"junction_count", static_cast<int>(routed.junctions.size())},
            {"label_count", static_cast<int>(routed.labels.size())},
            {"routed_wire_nets", routed.routed_wire_nets},
            {"label_fallback_nets", routed.label_fallback_nets},
            {"warnings", routed.warnings},
            {"created_uuids", reply.created_uuids},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "原理图已完成曼哈顿正交连线（导线 " + std::to_string(routed.wires.size()) +
            " 条 / 节点 " + std::to_string(routed.junctions.size()) + " 个）",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSchAttachPowerAndFlags(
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
    if (!self.openOrEnsurePlayer(FRAME_SCH, false))
    {
        return {false, R"({"ok":false,"error":"无法打开原理图编辑器"})", "原理图未就绪"};
    }

    std::vector<std::string> reqSyms;
    bool needPwrFlag = false;
    if (argsObj.contains("power_attachments") && argsObj["power_attachments"].is_array())
    {
        for (const auto& pa : argsObj["power_attachments"])
        {
            if (!pa.is_object()) continue;
            const std::string pnet = pa.value("power_net", "");
            if (!pnet.empty()) reqSyms.push_back(pnet);
            if (pa.value("add_pwr_flag", false)) needPwrFlag = true;
        }
    }
    if (needPwrFlag) reqSyms.push_back("PWR_FLAG");

    std::vector<std::string> resolvedIds, unusedFps;
    std::string provErr;
    if (!reqSyms.empty() &&
        !self.autoProvisionSymbolsAndFootprints(reqSyms, {}, resolvedIds, unusedFps, provErr))
    {
        return {false, nlohmann::json({{"ok", false}, {"error", provErr}}).dump(), "自动准备电源符号失败"};
    }

    std::map<std::string, std::string> pwrLibByInput;
    for (std::size_t i = 0; i < reqSyms.size() && i < resolvedIds.size(); ++i)
    {
        pwrLibByInput[reqSyms[i]] = resolvedIds[i];
    }

    lixteen::agent::SchMutationCommand queryCmd;
    queryCmd.action = "query_sheet_geometry";
    std::string queryPayload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(queryCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, queryPayload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply geomReply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(queryPayload, geomReply) || !geomReply.ok)
    {
        return {false, R"({"ok":false,"error":"查询原理图几何失败"})", "几何读取失败"};
    }

    int maxPwrIdx = 0;
    int maxFlgIdx = 0;
    std::set<std::string>                                  existingFlagNets;
    std::map<std::pair<int, int>, int>                     endpointWireCount;
    std::map<std::pair<int, int>, std::pair<int, int>>     wireIncomingDir;
    std::set<std::pair<int, int>>                          occupiedGridPts;
    std::map<std::string, std::vector<std::pair<int, int>>> existingPowerSymsByNet;
    int sheetMinGx = 40;
    int sheetMaxGx = 180;
    int sheetMinGy = 40;
    int sheetMaxGy = 120;

    // Also scan all sheets in the hierarchy so #PWR/#FLG references on sub-sheets never collide with root!
    const auto allHierarchyEv = self.CollectInMemoryDesignEvidence();
    for (const auto& hs : allHierarchyEv.sch_symbols)
    {
        if (hs.ref_des.rfind("#PWR", 0) == 0 && hs.ref_des.size() > 4)
        {
            try { maxPwrIdx = std::max(maxPwrIdx, std::stoi(hs.ref_des.substr(4))); } catch (...) {}
        }
        if (hs.ref_des.rfind("#FLG", 0) == 0 && hs.ref_des.size() > 4)
        {
            try { maxFlgIdx = std::max(maxFlgIdx, std::stoi(hs.ref_des.substr(4))); } catch (...) {}
        }
    }

    for (const auto& s : geomReply.sheet_symbols)
    {
        if (s.ref.rfind("#PWR", 0) == 0 && s.ref.size() > 4)
        {
            try { maxPwrIdx = std::max(maxPwrIdx, std::stoi(s.ref.substr(4))); } catch (...) {}
        }
        if (s.ref.rfind("#FLG", 0) == 0 && s.ref.size() > 4)
        {
            try { maxFlgIdx = std::max(maxFlgIdx, std::stoi(s.ref.substr(4))); } catch (...) {}
        }
        if (s.lib_id.find("PWR_FLAG") != std::string::npos && !s.pins.empty() &&
            !s.pins.front().net_name.empty())
        {
            existingFlagNets.insert(s.pins.front().net_name);
        }
        if (s.is_power && !s.value.empty() && s.value != "PWR_FLAG" && !s.pins.empty())
        {
            const int pgx = lixteen::agent::MmToGrid50Mil(s.pins.front().x_mm);
            const int pgy = lixteen::agent::MmToGrid50Mil(s.pins.front().y_mm);
            existingPowerSymsByNet[s.value].emplace_back(pgx, pgy);
        }
        for (const auto& p : s.pins)
        {
            const int pgx = lixteen::agent::MmToGrid50Mil(p.x_mm);
            const int pgy = lixteen::agent::MmToGrid50Mil(p.y_mm);
            occupiedGridPts.emplace(pgx, pgy);
            sheetMinGx = std::min(sheetMinGx, pgx);
            sheetMaxGx = std::max(sheetMaxGx, pgx);
            sheetMinGy = std::min(sheetMinGy, pgy);
            sheetMaxGy = std::max(sheetMaxGy, pgy);
        }
        if (!s.is_power)
        {
            const int bx1 = lixteen::agent::MmToGrid50Mil(s.body_min_x_mm + 0.05);
            const int by1 = lixteen::agent::MmToGrid50Mil(s.body_min_y_mm + 0.05);
            const int bx2 = lixteen::agent::MmToGrid50Mil(s.body_max_x_mm - 0.05);
            const int by2 = lixteen::agent::MmToGrid50Mil(s.body_max_y_mm - 0.05);
            sheetMinGx = std::min(sheetMinGx, bx1);
            sheetMaxGx = std::max(sheetMaxGx, bx2);
            sheetMinGy = std::min(sheetMinGy, by1);
            sheetMaxGy = std::max(sheetMaxGy, by2);
            for (int gy = by1; gy <= by2; ++gy)
            {
                for (int gx = bx1; gx <= bx2; ++gx)
                {
                    occupiedGridPts.emplace(gx, gy);
                }
            }
        }
    }
    for (const auto& nc : geomReply.sheet_no_connects)
    {
        occupiedGridPts.emplace(
            lixteen::agent::MmToGrid50Mil(nc.x_mm),
            lixteen::agent::MmToGrid50Mil(nc.y_mm));
    }
    for (const auto& w : geomReply.sheet_wires)
    {
        const int gx1 = lixteen::agent::MmToGrid50Mil(w.x1_mm);
        const int gy1 = lixteen::agent::MmToGrid50Mil(w.y1_mm);
        const int gx2 = lixteen::agent::MmToGrid50Mil(w.x2_mm);
        const int gy2 = lixteen::agent::MmToGrid50Mil(w.y2_mm);
        ++endpointWireCount[{gx1, gy1}];
        ++endpointWireCount[{gx2, gy2}];
        if (gx1 != gx2 || gy1 != gy2)
        {
            const int sdx = (gx2 > gx1) ? 1 : (gx2 < gx1 ? -1 : 0);
            const int sdy = (gy2 > gy1) ? 1 : (gy2 < gy1 ? -1 : 0);
            wireIncomingDir[{gx2, gy2}] = {sdx, sdy};
            wireIncomingDir[{gx1, gy1}] = {-sdx, -sdy};
        }
        if (gy1 == gy2)
        {
            for (int x = std::min(gx1, gx2); x <= std::max(gx1, gx2); ++x) occupiedGridPts.emplace(x, gy1);
        }
        else if (gx1 == gx2)
        {
            for (int y = std::min(gy1, gy2); y <= std::max(gy1, gy2); ++y) occupiedGridPts.emplace(gx1, y);
        }
    }

    auto findPin = [&](std::string_view key, lixteen::agent::SchLivePinInfo& outPin,
                       std::string& outExistingNet) -> bool
    {
        std::string low;
        for (const char ch : key) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        for (const auto& s : geomReply.sheet_symbols)
        {
            std::string rl;
            for (const char ch : s.ref) rl.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
            for (const auto& p : s.pins)
            {
                std::string nl, nml;
                for (const char ch : p.number) nl.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                for (const char ch : p.name) nml.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
                if ((rl + "." + nl) == low || (!nml.empty() && nml != "~" && (rl + "." + nml) == low))
                {
                    outPin         = p;
                    outExistingNet = p.net_name;
                    return true;
                }
            }
        }
        return false;
    };

    lixteen::agent::SchMutationCommand cmd;
    cmd.action       = "place_symbols";
    cmd.commit_label = argsObj.value("commit_label", "Lixteen AI 电源符号与无连接标注");
    std::vector<std::string> warnings;

    auto emitWireCellPath = [&](const std::vector<std::pair<int, int>>& path, const std::string& netName)
    {
        if (path.size() < 2) return;
        std::size_t segStart = 0;
        while (segStart + 1 < path.size())
        {
            const int dx = path[segStart + 1].first - path[segStart].first;
            const int dy = path[segStart + 1].second - path[segStart].second;
            std::size_t segEnd = segStart + 1;
            while (segEnd + 1 < path.size() &&
                   (path[segEnd + 1].first - path[segEnd].first) == dx &&
                   (path[segEnd + 1].second - path[segEnd].second) == dy)
            {
                ++segEnd;
            }
            const auto p0 = path[segStart];
            const auto p1 = path[segEnd];
            cmd.wires.push_back({
                lixteen::agent::Grid50MilToMm(p0.first),
                lixteen::agent::Grid50MilToMm(p0.second),
                lixteen::agent::Grid50MilToMm(p1.first),
                lixteen::agent::Grid50MilToMm(p1.second),
                netName,
            });
            ++endpointWireCount[p0];
            ++endpointWireCount[p1];
            if (p0.first != p1.first || p0.second != p1.second)
            {
                const int sdx = (p1.first > p0.first) ? 1 : (p1.first < p0.first ? -1 : 0);
                const int sdy = (p1.second > p0.second) ? 1 : (p1.second < p0.second ? -1 : 0);
                wireIncomingDir[p1] = {sdx, sdy};
            }
            segStart = segEnd;
        }
        for (std::size_t i = 1; i < path.size(); ++i)
        {
            occupiedGridPts.insert(path[i]);
        }
    };

    auto findStubPathFromPin = [&](int gx0, int gy0, int outDx, int outDy, bool isGnd,
                                   std::vector<std::pair<int, int>>& outPath) -> bool
    {
        outPath.clear();
        if (endpointWireCount[{gx0, gy0}] >= 2)
        {
            return false;
        }

        std::vector<std::pair<int, int>> dirs;
        auto pushDir = [&](int dx, int dy)
        {
            if (dx == 0 && dy == 0) return;
            for (const auto& d : dirs)
            {
                if (d.first == dx && d.second == dy) return;
            }
            dirs.emplace_back(dx, dy);
        };
        if (endpointWireCount[{gx0, gy0}] > 0 && outDy == 0)
        {
            pushDir(0, isGnd ? 1 : -1);
            pushDir(outDx, 0);
            pushDir(0, isGnd ? -1 : 1);
        }
        else
        {
            pushDir(outDx, outDy);
            pushDir(0, isGnd ? 1 : -1);
            pushDir(0, isGnd ? -1 : 1);
        }
        pushDir(1, 0);
        pushDir(-1, 0);
        pushDir(0, 1);
        pushDir(0, -1);

        // When a pin exits horizontally (outDx != 0, outDy == 0), prefer a neat L-stub:
        // 2 cells outward horizontally + 2 cells vertically (DOWN for GND, UP for positive rail)
        // so power/GND symbols always hang vertically and never sit awkwardly sideways.
        if (outDx != 0 && outDy == 0 && endpointWireCount[{gx0, gy0}] == 0)
        {
            const int vdy = isGnd ? 1 : -1;
            for (int hlen : {2, 3, 4})
            {
                bool okL = true;
                for (int s = 1; s <= hlen; ++s)
                {
                    if (occupiedGridPts.count({gx0 + outDx * s, gy0}) > 0) { okL = false; break; }
                }
                const int ex = gx0 + outDx * hlen;
                for (int s = 1; okL && s <= 2; ++s)
                {
                    if (occupiedGridPts.count({ex, gy0 + vdy * s}) > 0) { okL = false; break; }
                }
                if (okL)
                {
                    for (int s = 0; s <= hlen; ++s) outPath.emplace_back(gx0 + outDx * s, gy0);
                    for (int s = 1; s <= 2; ++s) outPath.emplace_back(ex, gy0 + vdy * s);
                    return true;
                }
            }
        }

        // For bottom-exiting GND pins (e.g. IC bottom GND/EP pins), prefer a 3-cell (3.81 mm)
        // vertical drop first so the GND symbol never collides with pin numbers.
        const std::initializer_list<int> lens =
            (outDx == 0 && outDy != 0 && isGnd) ? std::initializer_list<int>{3, 4, 2, 6, 8}
                                                : std::initializer_list<int>{2, 4, 6, 8};

        for (const auto& [dx, dy] : dirs)
        {
            for (int len : lens)
            {
                bool clear = true;
                for (int step = 1; step <= len; ++step)
                {
                    if (occupiedGridPts.count({gx0 + dx * step, gy0 + dy * step}) > 0)
                    {
                        clear = false;
                        break;
                    }
                }
                if (clear)
                {
                    for (int step = 0; step <= len; ++step)
                    {
                        outPath.emplace_back(gx0 + dx * step, gy0 + dy * step);
                    }
                    return true;
                }
            }
        }

        // Obstacle-avoiding BFS on 50-mil grid (max 20 steps) if direct rays hit adjacent items.
        struct Node { int x, y; int dist; };
        std::queue<Node> q;
        std::map<std::pair<int, int>, std::pair<int, int>> parent;
        q.push({gx0, gy0, 0});
        parent[{gx0, gy0}] = {gx0, gy0};
        std::pair<int, int> goal{gx0, gy0};
        bool found = false;

        while (!q.empty())
        {
            const Node cur = q.front();
            q.pop();
            if (cur.dist >= 2 && cur.dist <= 20)
            {
                // Prefer an open terminal with free +/-2 space when possible.
                if (occupiedGridPts.count({cur.x, cur.y}) == 0 &&
                    (cur.dist >= 3 || (std::abs(cur.x - gx0) + std::abs(cur.y - gy0) >= 2)))
                {
                    goal = {cur.x, cur.y};
                    found = true;
                    break;
                }
            }
            if (cur.dist >= 20) continue;
            for (const auto& [dx, dy] : dirs)
            {
                const int nx = cur.x + dx;
                const int ny = cur.y + dy;
                if (std::abs(nx - gx0) > 20 || std::abs(ny - gy0) > 20) continue;
                if (occupiedGridPts.count({nx, ny}) > 0) continue;
                if (parent.count({nx, ny}) > 0) continue;
                parent[{nx, ny}] = {cur.x, cur.y};
                q.push({nx, ny, cur.dist + 1});
            }
        }
        if (!found) return false;

        std::vector<std::pair<int, int>> rev;
        std::pair<int, int> cur = goal;
        while (cur != std::make_pair(gx0, gy0))
        {
            rev.push_back(cur);
            cur = parent[cur];
        }
        rev.emplace_back(gx0, gy0);
        outPath.assign(rev.rbegin(), rev.rend());
        return outPath.size() >= 2;
    };

    auto findClearRayFromTerminal = [&](int px, int py, int inDx, int inDy, bool isGnd,
                                        std::vector<std::pair<int, int>>& outPath) -> bool
    {
        outPath.clear();
        // Reject interior wire points so GLOBAL_CLEANUP can never coalesce through a pin.
        if (endpointWireCount[{px, py}] > 1) return false;

        std::vector<std::pair<int, int>> dirs;
        auto pushDir = [&](int dx, int dy)
        {
            if (dx == 0 && dy == 0) return;
            for (const auto& d : dirs)
            {
                if (d.first == dx && d.second == dy) return;
            }
            dirs.emplace_back(dx, dy);
        };
        // Prefer perpendicular rays FIRST so the new wire forms an L at (px, py) and stays distinct.
        if (inDx != 0 && inDy == 0)
        {
            pushDir(0, isGnd ? 1 : -1);
            pushDir(0, isGnd ? -1 : 1);
        }
        else if (inDy != 0 && inDx == 0)
        {
            pushDir(1, 0);
            pushDir(-1, 0);
        }
        else
        {
            pushDir(1, 0);
            pushDir(0, isGnd ? 1 : -1);
        }
        pushDir(inDx, inDy);
        pushDir(1, 0);
        pushDir(-1, 0);
        pushDir(0, 1);
        pushDir(0, -1);

        for (const auto& [dx, dy] : dirs)
        {
            for (int len : {2, 4, 6})
            {
                bool clear = true;
                for (int step = 1; step <= len; ++step)
                {
                    if (occupiedGridPts.count({px + dx * step, py + dy * step}) > 0)
                    {
                        clear = false;
                        break;
                    }
                }
                if (clear)
                {
                    for (int step = 0; step <= len; ++step)
                    {
                        outPath.emplace_back(px + dx * step, py + dy * step);
                    }
                    return true;
                }
            }
        }
        return false;
    };

    auto placeStandalonePowerAndFlagPair = [&](const std::string& powerNet)
    {
        const int startY = sheetMaxGy + 6;
        int foundX = sheetMinGx;
        int foundY = startY;
        bool located = false;
        for (int gy = startY; gy <= startY + 60 && !located; gy += 6)
        {
            for (int gx = sheetMinGx; gx <= std::max(sheetMaxGx, sheetMinGx + 60) && !located; gx += 6)
            {
                bool patchFree = true;
                for (int dy = -1; dy <= 1 && patchFree; ++dy)
                {
                    for (int dx = -1; dx <= 3 && patchFree; ++dx)
                    {
                        if (occupiedGridPts.count({gx + dx, gy + dy}) > 0) patchFree = false;
                    }
                }
                if (patchFree)
                {
                    foundX = gx;
                    foundY = gy;
                    located = true;
                }
            }
        }
        emitWireCellPath({{foundX, foundY}, {foundX + 2, foundY}}, powerNet);
        occupiedGridPts.emplace(foundX, foundY);
        occupiedGridPts.emplace(foundX + 2, foundY);

        char pwrRef[32] = {};
        std::snprintf(pwrRef, sizeof(pwrRef), "#PWR%02d", ++maxPwrIdx);
        lixteen::agent::SchPlaceSymbolSpec pwrSym;
        pwrSym.lib_id   = pwrLibByInput[powerNet];
        pwrSym.ref      = pwrRef;
        pwrSym.value    = powerNet;
        pwrSym.x_mm     = lixteen::agent::Grid50MilToMm(foundX);
        pwrSym.y_mm     = lixteen::agent::Grid50MilToMm(foundY);
        pwrSym.is_power = true;
        cmd.symbols.push_back(std::move(pwrSym));

        char flgRef[32] = {};
        std::snprintf(flgRef, sizeof(flgRef), "#FLG%02d", ++maxFlgIdx);
        lixteen::agent::SchPlaceSymbolSpec flgSym;
        flgSym.lib_id   = pwrLibByInput["PWR_FLAG"];
        flgSym.ref      = flgRef;
        flgSym.value    = "PWR_FLAG";
        flgSym.x_mm     = lixteen::agent::Grid50MilToMm(foundX + 2);
        flgSym.y_mm     = lixteen::agent::Grid50MilToMm(foundY);
        flgSym.is_power = true;
        cmd.symbols.push_back(std::move(flgSym));
        existingPowerSymsByNet[powerNet].emplace_back(foundX, foundY);
    };

    if (argsObj.contains("power_attachments") && argsObj["power_attachments"].is_array())
    {
        for (const auto& pa : argsObj["power_attachments"])
        {
            if (!pa.is_object()) continue;
            const std::string pinKey   = pa.value("pin", "");
            const std::string powerNet = pa.value("power_net", "");
            const bool        wantFlag = pa.value("add_pwr_flag", false);

            lixteen::agent::SchLivePinInfo pinfo;
            std::string exNet;
            if (!findPin(pinKey, pinfo, exNet))
            {
                warnings.push_back("未找到引脚: " + pinKey);
                continue;
            }

            const int gx0 = lixteen::agent::MmToGrid50Mil(pinfo.x_mm);
            const int gy0 = lixteen::agent::MmToGrid50Mil(pinfo.y_mm);
            const bool isGnd    = (powerNet == "GND" || powerNet == "gnd");
            const bool onlyFlag = (powerNet == "PWR_FLAG" || powerNet == "pwr_flag");

            if (onlyFlag)
            {
                if (!exNet.empty() && !existingFlagNets.insert(exNet).second)
                {
                    continue;
                }
                std::vector<std::pair<int, int>> flgPath;
                if (findStubPathFromPin(gx0, gy0, pinfo.out_dx, pinfo.out_dy, true, flgPath))
                {
                    emitWireCellPath(flgPath, exNet);
                    const auto [fx, fy] = flgPath.back();
                    char flgRef[32] = {};
                    std::snprintf(flgRef, sizeof(flgRef), "#FLG%02d", ++maxFlgIdx);
                    lixteen::agent::SchPlaceSymbolSpec flgSym;
                    flgSym.lib_id   = pwrLibByInput["PWR_FLAG"];
                    flgSym.ref      = flgRef;
                    flgSym.value    = "PWR_FLAG";
                    flgSym.x_mm     = lixteen::agent::Grid50MilToMm(fx);
                    flgSym.y_mm     = lixteen::agent::Grid50MilToMm(fy);
                    flgSym.is_power = true;
                    cmd.symbols.push_back(std::move(flgSym));
                }
                else
                {
                    warnings.push_back("引脚 " + pinKey + " 周围无空闲网格放置 PWR_FLAG");
                }
                continue;
            }

            if (!exNet.empty() && exNet == powerNet)
            {
                if (wantFlag && existingFlagNets.insert(powerNet).second)
                {
                    bool attachedFlag = false;
                    if (auto it = existingPowerSymsByNet.find(powerNet);
                        it != existingPowerSymsByNet.end())
                    {
                        for (const auto& [px, py] : it->second)
                        {
                            if (endpointWireCount[{px, py}] != 1) continue;
                            const auto inDir = wireIncomingDir[{px, py}];
                            std::vector<std::pair<int, int>> flgPath;
                            if (findClearRayFromTerminal(px, py, inDir.first, inDir.second, isGnd, flgPath))
                            {
                                emitWireCellPath(flgPath, powerNet);
                                const auto [fx, fy] = flgPath.back();
                                char flgRef[32] = {};
                                std::snprintf(flgRef, sizeof(flgRef), "#FLG%02d", ++maxFlgIdx);
                                lixteen::agent::SchPlaceSymbolSpec flgSym;
                                flgSym.lib_id   = pwrLibByInput["PWR_FLAG"];
                                flgSym.ref      = flgRef;
                                flgSym.value    = "PWR_FLAG";
                                flgSym.x_mm     = lixteen::agent::Grid50MilToMm(fx);
                                flgSym.y_mm     = lixteen::agent::Grid50MilToMm(fy);
                                flgSym.is_power = true;
                                cmd.symbols.push_back(std::move(flgSym));
                                attachedFlag = true;
                                break;
                            }
                        }
                    }
                    if (!attachedFlag)
                    {
                        placeStandalonePowerAndFlagPair(powerNet);
                    }
                }
                continue;
            }

            std::vector<std::pair<int, int>> stubPath;
            if (!findStubPathFromPin(gx0, gy0, pinfo.out_dx, pinfo.out_dy, isGnd, stubPath))
            {
                warnings.push_back("引脚 " + pinKey + " 周围无空闲网格通道挂载电源符号");
                if (wantFlag && existingFlagNets.insert(powerNet).second)
                {
                    placeStandalonePowerAndFlagPair(powerNet);
                }
                continue;
            }

            emitWireCellPath(stubPath, powerNet);
            const auto [sx, sy] = stubPath.back();

            char pwrRef[32] = {};
            std::snprintf(pwrRef, sizeof(pwrRef), "#PWR%02d", ++maxPwrIdx);
            lixteen::agent::SchPlaceSymbolSpec pwrSym;
            pwrSym.lib_id   = pwrLibByInput[powerNet];
            pwrSym.ref      = pwrRef;
            pwrSym.value    = powerNet;
            pwrSym.x_mm     = lixteen::agent::Grid50MilToMm(sx);
            pwrSym.y_mm     = lixteen::agent::Grid50MilToMm(sy);
            pwrSym.is_power = true;
            cmd.symbols.push_back(std::move(pwrSym));
            existingPowerSymsByNet[powerNet].emplace_back(sx, sy);

            if (wantFlag && existingFlagNets.insert(powerNet).second)
            {
                const auto inDir = wireIncomingDir[{sx, sy}];
                std::vector<std::pair<int, int>> flgPath;
                if (findClearRayFromTerminal(sx, sy, inDir.first, inDir.second, isGnd, flgPath))
                {
                    emitWireCellPath(flgPath, powerNet);
                    const auto [fx, fy] = flgPath.back();
                    char flgRef[32] = {};
                    std::snprintf(flgRef, sizeof(flgRef), "#FLG%02d", ++maxFlgIdx);
                    lixteen::agent::SchPlaceSymbolSpec flgSym;
                    flgSym.lib_id   = pwrLibByInput["PWR_FLAG"];
                    flgSym.ref      = flgRef;
                    flgSym.value    = "PWR_FLAG";
                    flgSym.x_mm     = lixteen::agent::Grid50MilToMm(fx);
                    flgSym.y_mm     = lixteen::agent::Grid50MilToMm(fy);
                    flgSym.is_power = true;
                    cmd.symbols.push_back(std::move(flgSym));
                }
                else
                {
                    placeStandalonePowerAndFlagPair(powerNet);
                }
            }
        }
    }

    if (argsObj.contains("no_connect_pins") && argsObj["no_connect_pins"].is_array())
    {
        for (const auto& ncItem : argsObj["no_connect_pins"])
        {
            if (!ncItem.is_string()) continue;
            lixteen::agent::SchLivePinInfo pinfo;
            std::string exNet;
            if (!findPin(ncItem.get<std::string>(), pinfo, exNet))
            {
                warnings.push_back("未找到 No-Connect 引脚: " + ncItem.get<std::string>());
                continue;
            }
            cmd.no_connects.push_back({pinfo.x_mm, pinfo.y_mm});
        }
    }

    if (cmd.symbols.empty() && cmd.wires.empty() && cmd.no_connects.empty())
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", "未生成电源符号或无连接标注"}, {"warnings", warnings}}).dump(),
            "未匹配目标引脚",
        };
    }

    std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "挂接电源标志失败" : reply.error}}).dump(),
            "挂接电源标志失败",
        };
    }

    const int schSteps = reply.committed_steps > 0 ? reply.committed_steps : 1;
    if (self.m_activeAgentBatch.has_value())
    {
        self.m_activeAgentBatch->sch_commits += schSteps;
    }
    else
    {
        self.m_completedAgentBatches.push_back({cmd.commit_label, schSteps, 0});
    }
    self.SyncAllPlayerTitles();
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"attached_symbols", static_cast<int>(cmd.symbols.size())},
            {"attached_wires", static_cast<int>(cmd.wires.size())},
            {"no_connect_count", static_cast<int>(cmd.no_connects.size())},
            {"warnings", warnings},
            {"created_uuids", reply.created_uuids},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "已挂接 " + std::to_string(cmd.symbols.size()) + " 个电源/PWR_FLAG 与 " +
            std::to_string(cmd.no_connects.size()) + " 个 No-Connect",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSchModifyOrDeleteItems(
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
    if (!self.openOrEnsurePlayer(FRAME_SCH, false))
    {
        return {false, R"({"ok":false,"error":"无法打开原理图编辑器"})", "原理图未就绪"};
    }

    lixteen::agent::SchMutationCommand cmd;
    cmd.action       = "modify_or_delete";
    cmd.commit_label = argsObj.value("commit_label", "Lixteen AI 调整原理图图元");
    if (argsObj.contains("updates") && argsObj["updates"].is_array())
    {
        for (const auto& u : argsObj["updates"])
        {
            if (!u.is_object()) continue;
            lixteen::agent::SchUpdateSymbolSpec up;
            up.target_ref    = u.value("ref", std::string());
            if (up.target_ref.empty()) up.target_ref = u.value("target_ref", std::string());
            up.target_uuid   = u.value("uuid", std::string());
            if (up.target_uuid.empty()) up.target_uuid = u.value("target_uuid", std::string());
            up.new_ref       = u.value("new_ref", "");
            up.new_value     = u.value("value", "");
            up.new_footprint = u.value("footprint", "");
            if (u.contains("x_mm") && u.contains("y_mm") &&
                u["x_mm"].is_number() && u["y_mm"].is_number())
            {
                up.move_pos = true;
                up.x_mm     = lixteen::agent::SnapToGrid100MilMm(u["x_mm"].get<double>());
                up.y_mm     = lixteen::agent::SnapToGrid100MilMm(u["y_mm"].get<double>());
            }
            if (u.contains("angle_deg") && u["angle_deg"].is_number_integer())
            {
                up.set_angle = true;
                up.angle_deg = u["angle_deg"].get<int>();
            }
            cmd.updates.push_back(std::move(up));
        }
    }
    if (argsObj.contains("delete_refs") && argsObj["delete_refs"].is_array())
    {
        for (const auto& dr : argsObj["delete_refs"])
        {
            if (dr.is_string()) cmd.delete_refs.push_back(dr.get<std::string>());
        }
    }
    if (argsObj.contains("delete_uuids") && argsObj["delete_uuids"].is_array())
    {
        for (const auto& du : argsObj["delete_uuids"])
        {
            if (du.is_string()) cmd.delete_uuids.push_back(du.get<std::string>());
        }
    }

    std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "修改原理图图元失败" : reply.error}}).dump(),
            "原理图调整失败",
        };
    }

    if (reply.modified_count > 0 || reply.deleted_count > 0)
    {
        if (self.m_activeAgentBatch.has_value())
        {
            ++self.m_activeAgentBatch->sch_commits;
        }
        else
        {
            self.m_completedAgentBatches.push_back({cmd.commit_label, 1, 0});
        }
    }
    self.SyncAllPlayerTitles();
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"modified_count", reply.modified_count},
            {"deleted_count", reply.deleted_count},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "原理图已更新 " + std::to_string(reply.modified_count) + " 个 / 删除 " +
            std::to_string(reply.deleted_count) + " 个图元",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleSchSynthesizeModule(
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
    if (!self.openOrEnsurePlayer(FRAME_SCH, false))
        return {false, R"({"ok":false,"error":"无法打开原理图编辑器"})", "原理图未就绪"};

    nlohmann::json modulesArr = nlohmann::json::array();
    if (argsObj.contains("modules") && argsObj["modules"].is_array() && !argsObj["modules"].empty())
    {
        modulesArr = argsObj["modules"];
    }
    else if (argsObj.contains("module_kind") && argsObj["module_kind"].is_string())
    {
        modulesArr.push_back(argsObj);
    }
    if (modulesArr.empty())
    {
        return {false, R"({"ok":false,"error":"modules 不能为空数组（需至少包含一个电路模块）"})", "参数缺失"};
    }

    const std::string targetSheetName = argsObj.value("target_sheet_name", "");
    const std::string targetSheetFile = argsObj.value("target_sheet_file", "");
    const bool        defaultGlobal   = argsObj.value("use_global_intermodule_labels", false);
    const std::string commitLabel     = argsObj.value("commit_label", "Lixteen AI 参数化电路模块综合");

    const bool openedLocalBatch = !self.m_activeAgentBatch.has_value();
    if (openedLocalBatch)
        self.m_activeAgentBatch = AgentBatchLedger{commitLabel, 0, 0};

    auto finishLocalBatch = [&](bool aSuccess)
    {
        if (!openedLocalBatch || !self.m_activeAgentBatch.has_value())
            return;
        const AgentBatchLedger ledger = *self.m_activeAgentBatch;
        self.m_activeAgentBatch.reset();
        if (aSuccess)
        {
            if (ledger.sch_commits > 0 || ledger.pcb_commits > 0)
                self.m_completedAgentBatches.push_back(ledger);
        }
        else
        {
            if (ledger.sch_commits > 0) self.undoSchStep(ledger.sch_commits);
            if (ledger.pcb_commits > 0) self.undoPcbStep(ledger.pcb_commits);
        }
        if (self.m_agentPane) self.m_agentPane->RefreshPaneState();
    };

    if (!targetSheetName.empty() || !targetSheetFile.empty())
    {
        lixteen::agent::SchMutationCommand sheetCmd;
        sheetCmd.action            = "select_or_create_sheet";
        sheetCmd.target_sheet_name = targetSheetName;
        sheetCmd.target_sheet_file = targetSheetFile;
        sheetCmd.sheet_x_mm        = argsObj.value("sheet_x_mm", 185.42);
        sheetCmd.sheet_y_mm        = argsObj.value("sheet_y_mm", 142.24);
        sheetCmd.sheet_w_mm        = argsObj.value("sheet_w_mm", 35.56);
        sheetCmd.sheet_h_mm        = argsObj.value("sheet_h_mm", 20.32);
        sheetCmd.commit_label      = commitLabel + "（切换/创建层级子图）";

        std::string spayload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(sheetCmd);
        self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, spayload, self.m_managerFrame);

        lixteen::agent::EditorMutationReply sreply;
        if (!lixteen::agent::ParseEditorMutationReplyJson(spayload, sreply) || !sreply.ok)
        {
            finishLocalBatch(false);
            return {
                false,
                nlohmann::json({{"ok", false}, {"error", sreply.error.empty() ? "切换或创建层级子图失败" : sreply.error}}).dump(),
                "子图切换失败",
            };
        }
        if (sreply.committed_steps > 0 && self.m_activeAgentBatch.has_value())
            self.m_activeAgentBatch->sch_commits += sreply.committed_steps;
    }

    // Gather existing references on current sheet to prevent any duplicate RefDes
    lixteen::agent::SchMutationCommand queryCmd;
    queryCmd.action = "query_sheet_geometry";
    std::string qPayload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(queryCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, qPayload, self.m_managerFrame);
    lixteen::agent::EditorMutationReply geomReply;
    (void)lixteen::agent::ParseEditorMutationReplyJson(qPayload, geomReply);

    std::vector<std::string> existingRefs;
    for (const auto& s : geomReply.sheet_symbols)
    {
        if (!s.is_power && !s.ref.empty())
            existingRefs.push_back(s.ref);
    }
    // Also merge RefDes across all sheets in the schematic hierarchy so sub-sheet synthesis never collides!
    const auto hierarchyEvidence = self.CollectInMemoryDesignEvidence();
    for (const auto& sym : hierarchyEvidence.sch_symbols)
    {
        if (!sym.is_power && !sym.ref_des.empty() && sym.ref_des.front() != '#')
            existingRefs.push_back(sym.ref_des);
    }

    const std::string nick = self.activeAgentLibNick();
    auto qualifyFp = [&](const std::string& rawFp) -> std::string
    {
        if (rawFp.empty()) return {};
        const std::size_t col = rawFp.rfind(':');
        const std::string item = (col == std::string::npos) ? rawFp : rawFp.substr(col + 1);
        return nick + ":" + item;
    };

    std::vector<lixteen::agent::SynthSymbolSpec>        allCustomSyms;
    std::vector<lixteen::agent::SynthFootprintSpec>     allCustomFps;
    std::set<std::string>                               seenCustomSymNames;
    std::set<std::string>                               seenCustomFpNames;
    nlohmann::json                                      placeCompsArr = nlohmann::json::array();
    nlohmann::json                                      connArr       = nlohmann::json::array();
    nlohmann::json                                      pwrArr        = nlohmann::json::array();
    nlohmann::json                                      ncArr         = nlohmann::json::array();
    nlohmann::json                                      emblemArr     = nlohmann::json::array();
    nlohmann::json                                      modSummaries  = nlohmann::json::array();
    std::vector<std::string>                            placedRefs;

    for (std::size_t mi = 0; mi < modulesArr.size(); ++mi)
    {
        const auto& m = modulesArr[mi];
        if (!m.is_object()) continue;

        lixteen::agent::SchModuleSynthesisSpec spec;
        spec.module_kind                  = m.value("module_kind", "");
        spec.instance_prefix              = m.value("instance_prefix", "");
        spec.start_index                  = m.value("start_index", 1);
        spec.bay_index                    = m.value("bay_index", static_cast<int>(mi));
        spec.vin_net                      = m.value("vin_net", "+5V");
        spec.vout_net                     = m.value("vout_net", "+3V3");
        spec.gnd_net                      = m.value("gnd_net", "GND");
        spec.vout_target_v                = m.value("vout_target_v", 3.3);
        spec.vfb_ref_v                    = m.value("vfb_ref_v", 0.80);
        spec.crystal_mhz                  = m.value("crystal_mhz", 8.0);
        spec.ic_part_name                 = m.value("ic_part_name", "");
        spec.use_global_intermodule_labels = m.value("use_global_intermodule_labels", defaultGlobal);
        if (m.contains("origin_x_mm") && m.contains("origin_y_mm") &&
            m["origin_x_mm"].is_number() && m["origin_y_mm"].is_number())
        {
            spec.has_explicit_origin = true;
            spec.origin_x_mm         = m["origin_x_mm"].get<double>();
            spec.origin_y_mm         = m["origin_y_mm"].get<double>();
        }

        const auto syn = lixteen::agent::SynthesizeSchematicModuleTopology(spec, existingRefs);
        if (!syn.ok)
        {
            finishLocalBatch(false);
            return {
                false,
                nlohmann::json({{"ok", false}, {"error", syn.error.empty() ? "模块综合失败" : syn.error}}).dump(),
                "电路模块综合失败",
            };
        }

        for (auto cs : syn.custom_symbols)
        {
            if (seenCustomSymNames.insert(cs.name).second)
            {
                if (!cs.default_footprint.empty())
                    cs.default_footprint = qualifyFp(cs.default_footprint);
                allCustomSyms.push_back(std::move(cs));
            }
        }
        for (const auto& cf : syn.custom_footprints)
        {
            if (seenCustomFpNames.insert(cf.name).second)
                allCustomFps.push_back(cf);
        }

        nlohmann::json modRefs = nlohmann::json::array();
        for (const auto& cp : syn.components)
        {
            existingRefs.push_back(cp.ref);
            placedRefs.push_back(cp.ref);
            modRefs.push_back(cp.ref);
            placeCompsArr.push_back({
                {"lib_id", cp.lib_id},
                {"ref", cp.ref},
                {"value", cp.value},
                {"footprint", cp.footprint},
                {"x_mm", cp.x_mm},
                {"y_mm", cp.y_mm},
                {"angle_deg", cp.angle_deg},
            });
        }
        for (const auto& cn : syn.connections)
        {
            connArr.push_back({
                {"pins", cn.endpoints},
                {"net_name", cn.net_name},
                {"style", cn.style},
            });
        }
        for (const auto& pa : syn.power_attachments)
        {
            pwrArr.push_back({
                {"pin", pa.pin},
                {"power_net", pa.power_net},
                {"add_pwr_flag", pa.add_pwr_flag},
            });
        }
        for (const auto& nc : syn.no_connect_pins)
        {
            ncArr.push_back(nc);
        }
        for (const auto& emb : syn.extra_emblems)
        {
            emblemArr.push_back({
                {"text", emb.text},
                {"x_mm", emb.x_mm},
                {"y_mm", emb.y_mm},
                {"kind", emb.kind},
                {"angle_deg", emb.angle_deg},
                {"justify", emb.justify},
            });
        }
        modSummaries.push_back({
            {"module_kind", syn.module_kind},
            {"component_refs", modRefs},
            {"achieved_vout_v", syn.achieved_vout_v},
            {"r_fb_top_kohm", syn.r_fb_top_kohm},
            {"r_fb_bot_kohm", syn.r_fb_bot_kohm},
            {"summary_note", syn.summary_note},
        });
    }

    if (!allCustomSyms.empty() || !allCustomFps.empty())
    {
        std::string usedNick, libErr;
        std::filesystem::path symFile, prettyDir;
        if (!self.ensureAgentProjectLibsReady(allCustomSyms, allCustomFps, usedNick, symFile, prettyDir, libErr))
        {
            finishLocalBatch(false);
            return {false, nlohmann::json({{"ok", false}, {"error", libErr}}).dump(), "自定义符号/封装建库失败"};
        }
    }

    const auto placeRes = self.executeAgentToolOnMainThread(
        "sch_place_components",
        nlohmann::json({
            {"auto_layout", false},
            {"commit_label", commitLabel + "（放置器件）"},
            {"components", placeCompsArr},
        }).dump());
    if (!placeRes.ok)
    {
        finishLocalBatch(false);
        return placeRes;
    }

    int wireCount  = 0;
    int labelCount = 0;
    if (!connArr.empty())
    {
        const auto connRes = self.executeAgentToolOnMainThread(
            "sch_connect_pins",
            nlohmann::json({
                {"commit_label", commitLabel + "（正交连线）"},
                {"connections", connArr},
            }).dump());
        if (!connRes.ok)
        {
            finishLocalBatch(false);
            return connRes;
        }
        const auto cj = nlohmann::json::parse(connRes.content_json, nullptr, false);
        if (cj.is_object())
        {
            wireCount  = cj.value("wire_count", 0);
            labelCount = cj.value("label_count", 0);
        }
    }

    if (!emblemArr.empty())
    {
        const auto embRes = self.executeAgentToolOnMainThread(
            "sch_add_wires_and_labels",
            nlohmann::json({
                {"commit_label", commitLabel + "（差分标识）"},
                {"labels", emblemArr},
            }).dump());
        if (embRes.ok)
            labelCount += static_cast<int>(emblemArr.size());
    }

    if (!pwrArr.empty() || !ncArr.empty())
    {
        const auto pwrRes = self.executeAgentToolOnMainThread(
            "sch_attach_power_and_flags",
            nlohmann::json({
                {"commit_label", commitLabel + "（电源/PWR_FLAG/NC）"},
                {"power_attachments", pwrArr},
                {"no_connect_pins", ncArr},
            }).dump());
        if (!pwrRes.ok)
        {
            finishLocalBatch(false);
            return pwrRes;
        }
    }

    finishLocalBatch(true);
    self.RunLiveChecks(true, false, !self.IsAgentPaneShown());
    const auto ercC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Erc);

    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"modules_synthesized", static_cast<int>(modSummaries.size())},
            {"target_sheet_name", targetSheetName},
            {"placed_count", static_cast<int>(placedRefs.size())},
            {"placed_refs", placedRefs},
            {"wire_count", wireCount},
            {"label_count", labelCount},
            {"erc_count", static_cast<int>(ercC.total)},
            {"erc_errors", static_cast<int>(ercC.errors)},
            {"erc_warnings", static_cast<int>(ercC.warnings)},
            {"modules", modSummaries},
            {"undoable_batches", self.GetUndoableAgentBatchCount()},
        }).dump(),
        "已完成 " + std::to_string(modSummaries.size()) + " 个电路模块综合（" +
            std::to_string(placedRefs.size()) + " 器件 / ERC=" + std::to_string(ercC.total) + "）",
    };
}

