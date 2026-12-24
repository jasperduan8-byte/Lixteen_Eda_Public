#include "kicad_wb/agent_tools/agent_tools_handlers.h"

using namespace lixteen::wb::host_detail;

void LixteenAgentToolHandlers::RecordPcbSteps(LIXTEEN_WORKBENCH_HOST& self, const std::string& label, int steps)
{
    if (steps <= 0) return;
    if (self.m_activeAgentBatch.has_value())
        self.m_activeAgentBatch->pcb_commits += steps;
    else
        self.m_completedAgentBatches.push_back({label, 0, steps});
}

bool LixteenAgentToolHandlers::QueryLivePcbGeometry(LIXTEEN_WORKBENCH_HOST& self,
                                 lixteen::agent::EditorMutationReply& outReply,
                                 std::string& outErr)
{
    if (!self.m_managerFrame || !self.m_managerFrame->IsProjectActive())
    {
        outErr = "当前未打开工程";
        return false;
    }
    if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        outErr = "无法打开 PCB 编辑器";
        return false;
    }
    lixteen::agent::PcbMutationCommand qCmd;
    qCmd.action = "query_board_geometry";
    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(qCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, outReply) || !outReply.ok)
    {
        outErr = outReply.error.empty() ? "读取实时 PCB 几何信息失败" : outReply.error;
        return false;
    }
    return true;
}

lixteen::agent::PcbOutlineSpec LixteenAgentToolHandlers::ToPcbOutlineSpec(const lixteen::agent::PcbBoardOutlineInfo& info)
{
    lixteen::agent::PcbOutlineSpec spec;
    spec.shape            = info.shape.empty() ? "rect" : info.shape;
    spec.x_mm             = info.x_mm;
    spec.y_mm             = info.y_mm;
    spec.width_mm         = info.width_mm;
    spec.height_mm        = info.height_mm;
    spec.corner_radius_mm = info.corner_radius_mm;
    for (const auto& pt : info.points)
        spec.points_mm.push_back({pt.x_mm, pt.y_mm});
    for (const auto& mh : info.mounting_holes)
        spec.mounting_holes.push_back({mh.x_mm, mh.y_mm, mh.drill_mm, mh.pad_diameter_mm, mh.plated, mh.ref});
    return spec;
}

std::vector<lixteen::agent::PcbFootprintLayoutInput> LixteenAgentToolHandlers::ToLayoutInputs(
    const std::vector<lixteen::agent::PcbLiveFootprintInfo>& liveFps)
{
    std::vector<lixteen::agent::PcbFootprintLayoutInput> out;
    out.reserve(liveFps.size());
    for (const auto& fp : liveFps)
    {
        lixteen::agent::PcbFootprintLayoutInput in;
        in.ref           = fp.ref;
        in.fpid          = fp.fpid;
        in.value         = fp.value;
        in.cur_x_mm      = fp.x_mm;
        in.cur_y_mm      = fp.y_mm;
        in.cur_angle_deg = fp.angle_deg;
        in.cur_layer     = fp.layer;
        in.local_crtyd_mm = {
            fp.local_crtyd_min_x_mm, fp.local_crtyd_min_y_mm,
            fp.local_crtyd_max_x_mm, fp.local_crtyd_max_y_mm,
        };
        in.locked        = fp.locked;
        in.is_board_only = fp.is_board_only;
        for (const auto& pd : fp.pads)
        {
            in.pads.push_back({
                pd.pad_number, pd.local_x_mm, pd.local_y_mm,
                pd.size_x_mm, pd.size_y_mm, pd.drill_mm,
                pd.is_tht, pd.is_npth, pd.net_name,
            });
        }
        out.push_back(std::move(in));
    }
    return out;
}

std::vector<lixteen::agent::PcbPlacementConstraintReq> LixteenAgentToolHandlers::ParsePlacementConstraintsJson(
    const nlohmann::json& argsObj)
{
    std::vector<lixteen::agent::PcbPlacementConstraintReq> cons;
    if (!argsObj.contains("constraints") || !argsObj["constraints"].is_array())
    {
        return cons;
    }
    for (const auto& c : argsObj["constraints"])
    {
        if (!c.is_object()) continue;
        lixteen::agent::PcbPlacementConstraintReq cr;
        cr.type        = c.value("type", "");
        cr.ref         = c.value("ref", "");
        cr.edge        = c.value("edge", "");
        cr.target      = c.value("target", "");
        cr.max_dist_mm = c.value("max_dist_mm", 4.0);
        cr.min_x_mm    = c.value("min_x_mm", 0.0);
        cr.min_y_mm    = c.value("min_y_mm", 0.0);
        cr.max_x_mm    = c.value("max_x_mm", 0.0);
        cr.max_y_mm    = c.value("max_y_mm", 0.0);
        cr.has_angle   = c.contains("angle_deg");
        cr.angle_deg   = c.value("angle_deg", 0.0);
        cons.push_back(std::move(cr));
    }
    return cons;
}

std::vector<lixteen::agent::PcbHeightKeepoutSpec> LixteenAgentToolHandlers::ParseHeightKeepoutsJson(
    const nlohmann::json& argsObj)
{
    std::vector<lixteen::agent::PcbHeightKeepoutSpec> heightKeepouts;
    if (!argsObj.contains("height_keepouts") || !argsObj["height_keepouts"].is_array())
    {
        return heightKeepouts;
    }
    for (const auto& hk : argsObj["height_keepouts"])
    {
        if (!hk.is_object()) continue;
        lixteen::agent::PcbHeightKeepoutSpec sp;
        sp.min_x_mm      = hk.value("min_x_mm", 0.0);
        sp.min_y_mm      = hk.value("min_y_mm", 0.0);
        sp.max_x_mm      = hk.value("max_x_mm", 0.0);
        sp.max_y_mm      = hk.value("max_y_mm", 0.0);
        sp.max_height_mm = hk.value("max_height_mm", 2.0);
        sp.layer         = hk.value("layer", "");
        sp.name          = hk.value("name", "");
        if (sp.max_x_mm > sp.min_x_mm && sp.max_y_mm > sp.min_y_mm)
            heightKeepouts.push_back(std::move(sp));
    }
    return heightKeepouts;
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbAddTracksAndGraphics(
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
    if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        return {false, R"({"ok":false,"error":"无法打开 PCB 编辑器"})", "PCB 未就绪"};
    }

    lixteen::agent::PcbMutationCommand cmd;
    cmd.action       = "add_items";
    cmd.commit_label = argsObj.value("commit_label", "Lixteen AI PCB 修改");
    if (argsObj.contains("tracks") && argsObj["tracks"].is_array())
    {
        for (const auto& t : argsObj["tracks"])
        {
            if (t.is_object())
            {
                cmd.tracks.push_back({
                    t.value("x1_mm", 0.0), t.value("y1_mm", 0.0),
                    t.value("x2_mm", 0.0), t.value("y2_mm", 0.0),
                    t.value("width_mm", 0.25),
                    t.value("layer", "F.Cu"),
                    t.value("net_name", ""),
                });
            }
        }
    }
    if (argsObj.contains("vias") && argsObj["vias"].is_array())
    {
        for (const auto& v : argsObj["vias"])
        {
            if (v.is_object())
            {
                cmd.vias.push_back({
                    v.value("x_mm", 0.0),
                    v.value("y_mm", 0.0),
                    v.value("diameter_mm", 0.60),
                    v.value("drill_mm", 0.30),
                    v.value("top_layer", "F.Cu"),
                    v.value("bot_layer", "B.Cu"),
                    v.value("net_name", ""),
                });
            }
        }
    }
    if (argsObj.contains("outline_rect") && argsObj["outline_rect"].is_object())
    {
        const nlohmann::json& r = argsObj["outline_rect"];
        cmd.has_outline_rect    = true;
        cmd.outline_rect        = {
            r.value("x_mm", 0.0),
            r.value("y_mm", 0.0),
            r.value("width_mm", 0.0),
            r.value("height_mm", 0.0),
            r.value("stroke_mm", 0.1),
        };
    }

    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "PCB 修改失败" : reply.error}}).dump(),
            "PCB 修改失败",
        };
    }

    const int pcbSteps = reply.committed_steps > 0 ? reply.committed_steps : 1;
    if (self.m_activeAgentBatch.has_value())
    {
        self.m_activeAgentBatch->pcb_commits += pcbSteps;
    }
    else
    {
        self.m_completedAgentBatches.push_back({cmd.commit_label, 0, pcbSteps});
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
        "PCB 新增 " + std::to_string(reply.created_uuids.size()) + " 个图元",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbSyncFromSchematic(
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
        return {false, R"({"ok":false,"error":"无法打开原理图编辑器以读取最新网表"})", "原理图未就绪"};
    if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
        return {false, R"({"ok":false,"error":"无法打开 PCB 编辑器"})", "PCB 未就绪"};

    lixteen::agent::PcbMutationCommand cmd;
    cmd.action                   = "sync_from_schematic";
    cmd.delete_unused_footprints = argsObj.value("delete_unused_footprints", false);
    cmd.update_footprint_links   = argsObj.value("update_footprint_links", true);
    cmd.replace_footprints       = argsObj.value("replace_footprints", false);
    cmd.commit_label             = argsObj.value("commit_label", "Lixteen AI 同步原理图到 PCB");

    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    const bool parsed = lixteen::agent::ParseEditorMutationReplyJson(payload, reply);
    if (parsed && reply.committed_steps > 0)
        RecordPcbSteps(self, cmd.commit_label, reply.committed_steps);
    if (!parsed || !reply.ok)
    {
        const bool partial = parsed && reply.committed_steps > 0;
        self.SyncAllPlayerTitles();
        if (self.m_agentPane) self.m_agentPane->RefreshPaneState();
        return {false, nlohmann::json({
            {"ok", false}, {"partial", partial}, {"state_known", parsed},
            {"committed_steps", reply.committed_steps}, {"undo_stack_depth", reply.undo_stack_depth},
            {"report_text", reply.report_text},
            {"error", reply.error.empty() ? "从原理图同步网表到 PCB 失败" : reply.error}
        }).dump(), partial ? "同步未完成，已登记变更，可撤销" : "网表同步失败"};
    }

    self.SyncAllPlayerTitles();
    if (self.m_agentPane) self.m_agentPane->RefreshPaneState();

    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"synced_footprint_count", reply.modified_count},
            {"committed_steps", reply.committed_steps},
            {"undo_stack_depth", reply.undo_stack_depth},
            {"report_text", reply.report_text},
        }).dump(),
        "已从原理图同步 " + std::to_string(reply.modified_count) + " 个封装与网络",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbSetBoardOutline(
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
    if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
        return {false, R"({"ok":false,"error":"无法打开 PCB 编辑器"})", "PCB 未就绪"};

    lixteen::agent::PcbMutationCommand cmd;
    cmd.action                   = "set_board_outline";
    cmd.has_outline_shape        = true;
    cmd.outline_shape            = argsObj.value("shape", "rect");
    cmd.outline_rect             = {
        argsObj.value("x_mm", 100.0),
        argsObj.value("y_mm", 100.0),
        argsObj.value("width_mm", 60.0),
        argsObj.value("height_mm", 40.0),
        argsObj.value("stroke_mm", 0.1),
    };
    cmd.outline_corner_radius_mm = argsObj.value("corner_radius_mm", 2.0);
    cmd.replace_existing_outline = argsObj.value("replace_existing", true);
    cmd.commit_label             = argsObj.value("commit_label", "Lixteen AI 设置板框");

    if (argsObj.contains("points") && argsObj["points"].is_array())
    {
        for (const auto& pt : argsObj["points"])
        {
            if (pt.is_object())
                cmd.outline_points.push_back({pt.value("x_mm", 0.0), pt.value("y_mm", 0.0)});
        }
    }
    if (argsObj.contains("mounting_holes") && argsObj["mounting_holes"].is_array())
    {
        for (const auto& mh : argsObj["mounting_holes"])
        {
            if (!mh.is_object()) continue;
            cmd.mounting_holes.push_back({
                mh.value("x_mm", 0.0),
                mh.value("y_mm", 0.0),
                mh.value("drill_mm", 2.7),
                mh.value("pad_diameter_mm", 0.0),
                mh.value("plated", false),
                mh.value("ref", ""),
            });
        }
    }

    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "设置板框失败" : reply.error}}).dump(),
            "设置板框失败",
        };
    }

    RecordPcbSteps(self, cmd.commit_label, reply.committed_steps);
    self.SyncAllPlayerTitles();
    if (self.m_agentPane) self.m_agentPane->RefreshPaneState();

    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"shape", cmd.outline_shape},
            {"created_count", static_cast<int>(reply.created_uuids.size())},
            {"deleted_count", reply.deleted_count},
            {"committed_steps", reply.committed_steps},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "已绘制闭合板框（新建 " + std::to_string(reply.created_uuids.size()) + " 个图元）",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbConfigureDesignRules(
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
    if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
        return {false, R"({"ok":false,"error":"无法打开 PCB 编辑器"})", "PCB 未就绪"};

    lixteen::agent::PcbMutationCommand cmd;
    cmd.action       = "configure_design_rules";
    cmd.commit_label = argsObj.value("commit_label", "Lixteen AI 配置 PCB 规则");
    auto& dr         = cmd.design_rules;
    dr.apply_rules              = true;
    dr.copper_layers            = argsObj.value("copper_layers", 2);
    dr.stackup_preset_id        = argsObj.value("stackup_preset_id", "");
    dr.hdi_mode                 = argsObj.value("hdi_mode", "none");
    dr.allow_blind_buried_vias  = argsObj.value("allow_blind_buried_vias", false);
    dr.allow_microvias          = argsObj.value("allow_microvias", false);
    dr.min_microvia_diameter_mm = argsObj.value("min_microvia_diameter_mm", 0.20);
    dr.min_microvia_drill_mm    = argsObj.value("min_microvia_drill_mm", 0.10);
    if (!dr.stackup_preset_id.empty())
    {
        if (const auto* pr = lixteen::pcb::FindJlcpcbPresetById(dr.stackup_preset_id))
        {
            if (dr.hdi_mode == "none" && !pr->hdi_tier.empty() && pr->hdi_tier != "standard")
            {
                dr.hdi_mode = pr->hdi_tier;
            }
            if (dr.hdi_mode != "none" && dr.hdi_mode != "standard")
            {
                dr.allow_blind_buried_vias = true;
                dr.allow_microvias         = true;
            }
        }
    }
    dr.board_thickness_mm       = argsObj.value("board_thickness_mm", 1.6);
    dr.track_width_mm           = argsObj.value("track_width_mm", 0.25);
    dr.clearance_mm             = argsObj.value("clearance_mm", 0.20);
    dr.via_diameter_mm          = argsObj.value("via_diameter_mm", 0.60);
    dr.via_drill_mm             = argsObj.value("via_drill_mm", 0.30);
    dr.min_track_width_mm       = argsObj.value("min_track_width_mm", 0.15);
    dr.min_via_diameter_mm      = argsObj.value("min_via_diameter_mm", 0.45);
    dr.min_via_drill_mm         = argsObj.value("min_via_drill_mm", 0.25);
    dr.copper_edge_clearance_mm = argsObj.value("copper_edge_clearance_mm", 0.50);
    dr.hole_clearance_mm        = argsObj.value("hole_clearance_mm", 0.30);
    dr.hole_to_hole_mm          = argsObj.value("hole_to_hole_mm", 0.30);

    if (argsObj.contains("net_classes") && argsObj["net_classes"].is_array())
    {
        for (const auto& nc : argsObj["net_classes"])
        {
            if (!nc.is_object()) continue;
            lixteen::agent::PcbNetClassCmdSpec spec;
            spec.name               = nc.value("name", "");
            spec.track_width_mm     = nc.value("track_width_mm", dr.track_width_mm);
            spec.clearance_mm       = nc.value("clearance_mm", dr.clearance_mm);
            spec.via_diameter_mm    = nc.value("via_diameter_mm", dr.via_diameter_mm);
            spec.via_drill_mm       = nc.value("via_drill_mm", dr.via_drill_mm);
            spec.diff_pair_width_mm = nc.value("diff_pair_width_mm", 0.0);
            spec.diff_pair_gap_mm   = nc.value("diff_pair_gap_mm", 0.0);
            if (nc.contains("nets") && nc["nets"].is_array())
            {
                for (const auto& nn : nc["nets"])
                {
                    if (nn.is_string()) spec.nets.push_back(nn.get<std::string>());
                }
            }
            if (!spec.name.empty())
                dr.net_classes.push_back(std::move(spec));
        }
    }

    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "配置设计规则失败" : reply.error}}).dump(),
            "规则配置失败",
        };
    }

    RecordPcbSteps(self, cmd.commit_label, reply.committed_steps);
    self.SyncAllPlayerTitles();
    int effLayers = dr.copper_layers;
    if (!dr.stackup_preset_id.empty())
    {
        if (const auto* preset = lixteen::pcb::FindJlcpcbPresetById(dr.stackup_preset_id))
            effLayers = preset->copper_layers;
    }
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"copper_layers", effLayers},
            {"stackup_preset_id", dr.stackup_preset_id},
            {"net_class_count", static_cast<int>(dr.net_classes.size())},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "已更新 PCB " + std::to_string(effLayers) + " 层规则" +
            (dr.stackup_preset_id.empty() ? "" : ("（叠构 " + dr.stackup_preset_id + "）")) +
            "与 " + std::to_string(dr.net_classes.size()) + " 个 NetClass",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbPlaceFootprints(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    lixteen::agent::EditorMutationReply geoReply;
    std::string                         geoErr;
    if (!QueryLivePcbGeometry(self, geoReply, geoErr))
        return {false, nlohmann::json({{"ok", false}, {"error", geoErr}}).dump(), "读取板况失败"};

    const bool autoLayout       = argsObj.value("auto_layout", true);
    const bool adjustSilkscreen = argsObj.value("adjust_silkscreen", true);
    if (autoLayout && !geoReply.pcb_outline.has_outline)
        return {false, R"({"ok":false,"error":"当前板框为空，请先调用 pcb_set_board_outline 绘制闭合 Edge.Cuts 板框"})", "缺少板框"};

    std::vector<lixteen::agent::PcbExplicitPlacementReq> explicitReqs;
    if (argsObj.contains("placements") && argsObj["placements"].is_array())
    {
        for (const auto& pl : argsObj["placements"])
        {
            if (!pl.is_object()) continue;
            lixteen::agent::PcbExplicitPlacementReq req;
            req.ref       = pl.value("ref", "");
            req.has_pos   = pl.contains("x_mm") && pl.contains("y_mm");
            req.x_mm      = pl.value("x_mm", 0.0);
            req.y_mm      = pl.value("y_mm", 0.0);
            req.has_angle = pl.contains("angle_deg");
            req.angle_deg = pl.value("angle_deg", 0.0);
            req.layer     = pl.value("layer", "");
            if (!req.ref.empty())
                explicitReqs.push_back(std::move(req));
        }
    }

    const auto cons           = ParsePlacementConstraintsJson(argsObj);
    const auto heightKeepouts = ParseHeightKeepoutsJson(argsObj);

    lixteen::agent::PcbMutationCommand placeCmd;
    placeCmd.action            = "place_footprints";
    placeCmd.adjust_silkscreen = adjustSilkscreen;
    placeCmd.commit_label      = argsObj.value("commit_label", "Lixteen AI 自动 PCB 布局");

    std::vector<std::string> warnings;
    double                   initialWlMm        = 0.0;
    double                   optimizedWlMm      = 0.0;
    double                   maxDecouplingLoop  = 0.0;
    nlohmann::json           crystalKeepoutArr  = nlohmann::json::array();
    if (autoLayout)
    {
        lixteen::agent::PcbLayoutSolveOptions opts;
        opts.grid_step_mm     = argsObj.value("grid_step_mm", 0.5);
        opts.edge_margin_mm   = argsObj.value("edge_margin_mm", 1.6);
        opts.courtyard_gap_mm = argsObj.value("courtyard_gap_mm", 1.6);
        opts.enable_hybrid_sa = argsObj.value("enable_hybrid_sa", true);
        opts.sa_iterations    = std::clamp(argsObj.value("sa_iterations", 1500), 100, 6000);
        opts.height_keepouts  = heightKeepouts;

        const auto outlineSpec = ToPcbOutlineSpec(geoReply.pcb_outline);
        const auto fpInputs    = ToLayoutInputs(geoReply.pcb_footprints);
        const auto solved      = lixteen::agent::ComputePcbConstraintLayout(
            outlineSpec, fpInputs, explicitReqs, cons, opts);
        warnings               = solved.warnings;
        initialWlMm            = solved.initial_wirelength_mm;
        optimizedWlMm          = solved.optimized_wirelength_mm;
        maxDecouplingLoop      = solved.max_decoupling_loop_mm;
        self.m_lastCrystalKeepouts  = solved.crystal_keepouts;
        for (const auto& ck : solved.crystal_keepouts)
        {
            crystalKeepoutArr.push_back({
                {"min_x_mm", ck.min_x_mm}, {"min_y_mm", ck.min_y_mm},
                {"max_x_mm", ck.max_x_mm}, {"max_y_mm", ck.max_y_mm},
            });
        }
        for (const auto& pose : solved.placements)
        {
            placeCmd.placements.push_back({pose.ref, true, pose.x_mm, pose.y_mm, true, pose.angle_deg, pose.layer});
        }
    }
    else
    {
        for (const auto& er : explicitReqs)
        {
            placeCmd.placements.push_back({er.ref, er.has_pos, er.x_mm, er.y_mm, er.has_angle, er.angle_deg, er.layer});
        }
    }

    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(placeCmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "PCB 摆放封装失败" : reply.error}}).dump(),
            "布局失败",
        };
    }

    RecordPcbSteps(self, placeCmd.commit_label, reply.committed_steps);
    self.SyncAllPlayerTitles();
    if (self.m_agentPane) self.m_agentPane->RefreshPaneState();

    lixteen::agent::EditorMutationReply postGeo;
    std::string                         postErr;
    (void)QueryLivePcbGeometry(self, postGeo, postErr);
    const auto postOutline = ToPcbOutlineSpec(postGeo.pcb_outline);
    const auto postFps     = ToLayoutInputs(postGeo.pcb_footprints);
    const auto eval        = lixteen::agent::EvaluatePcbPlacement(
        postOutline, postFps, 0.35, heightKeepouts, cons);

    nlohmann::json poseArr = nlohmann::json::array();
    for (const auto& fp : postGeo.pcb_footprints)
    {
        if (fp.is_board_only) continue;
        poseArr.push_back({
            {"ref", fp.ref}, {"x_mm", fp.x_mm}, {"y_mm", fp.y_mm},
            {"angle_deg", fp.angle_deg}, {"layer", fp.layer},
        });
    }
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"modified_count", reply.modified_count},
            {"courtyard_collision_count", static_cast<int>(eval.courtyard_collisions.size())},
            {"hole_courtyard_collision_count", static_cast<int>(eval.hole_courtyard_collisions.size())},
            {"out_of_board_count", static_cast<int>(eval.out_of_board_refs.size())},
            {"height_keepout_violation_count", static_cast<int>(eval.height_keepout_violations.size())},
            {"height_keepout_violations", eval.height_keepout_violations},
            {"constraint_violation_count", static_cast<int>(eval.constraint_violations.size())},
            {"max_decoupling_pad_dist_mm", eval.max_decoupling_pad_dist_mm},
            {"decoupling_reversed_count", eval.decoupling_reversed_count},
            {"decoupling_reversed_refs", eval.decoupling_reversed_refs},
            {"misaligned_connector_refs", eval.misaligned_connector_refs},
            {"estimated_ratsnest_crossings", eval.estimated_ratsnest_crossings},
            {"total_manhattan_wirelength_mm", eval.total_manhattan_wirelength_mm},
            {"initial_wirelength_mm", initialWlMm},
            {"optimized_wirelength_mm", optimizedWlMm},
            {"max_decoupling_loop_mm", maxDecouplingLoop},
            {"crystal_keepouts", crystalKeepoutArr},
            {"placements", poseArr},
            {"warnings", warnings},
            {"committed_steps", reply.committed_steps},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "已完成 " + std::to_string(reply.modified_count) + " 个封装布局，碰撞=" +
            std::to_string(eval.courtyard_collisions.size() + eval.hole_courtyard_collisions.size()) +
            "，限高违规=" + std::to_string(eval.height_keepout_violations.size()),
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbEvaluatePlacement(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    lixteen::agent::EditorMutationReply geoReply;
    std::string                         geoErr;
    if (!QueryLivePcbGeometry(self, geoReply, geoErr))
        return {false, nlohmann::json({{"ok", false}, {"error", geoErr}}).dump(), "读取板况失败"};

    const auto   heightKeepouts = ParseHeightKeepoutsJson(argsObj);
    const auto   cons           = ParsePlacementConstraintsJson(argsObj);
    const double edgeMargin     = argsObj.value("edge_margin_mm", 0.35);
    const auto   eval           = lixteen::agent::EvaluatePcbPlacement(
        ToPcbOutlineSpec(geoReply.pcb_outline),
        ToLayoutInputs(geoReply.pcb_footprints),
        edgeMargin,
        heightKeepouts,
        cons);

    nlohmann::json colArr = nlohmann::json::array();
    for (const auto& cp : eval.courtyard_collisions)
        colArr.push_back({{"ref_a", cp.ref_a}, {"ref_b", cp.ref_b}, {"overlap_area_mm2", cp.overlap_area_mm2}});
    nlohmann::json hcolArr = nlohmann::json::array();
    for (const auto& cp : eval.hole_courtyard_collisions)
        hcolArr.push_back({{"ref_a", cp.ref_a}, {"ref_b", cp.ref_b}, {"overlap_area_mm2", cp.overlap_area_mm2}});
    nlohmann::json cviolArr = nlohmann::json::array();
    for (const auto& cv : eval.constraint_violations)
        cviolArr.push_back({{"type", cv.type}, {"ref", cv.ref}, {"target", cv.target}, {"actual_mm", cv.actual_mm}, {"limit_mm", cv.limit_mm}, {"detail", cv.detail}});
    nlohmann::json netLens = nlohmann::json::array();
    for (const auto& [nn, wl] : eval.net_wirelengths_mm)
        netLens.push_back({{"net", nn}, {"manhattan_mm", wl}});

    const bool valid = eval.courtyard_collisions.empty() &&
                       eval.hole_courtyard_collisions.empty() &&
                       eval.out_of_board_refs.empty() &&
                       eval.height_keepout_violations.empty() &&
                       eval.constraint_violations.empty() &&
                       eval.misaligned_connector_refs.empty() &&
                       eval.decoupling_reversed_count == 0;
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"placement_valid", valid},
            {"courtyard_collision_count", static_cast<int>(eval.courtyard_collisions.size())},
            {"courtyard_collisions", colArr},
            {"hole_courtyard_collision_count", static_cast<int>(eval.hole_courtyard_collisions.size())},
            {"hole_courtyard_collisions", hcolArr},
            {"out_of_board_count", static_cast<int>(eval.out_of_board_refs.size())},
            {"out_of_board_refs", eval.out_of_board_refs},
            {"height_keepout_violation_count", static_cast<int>(eval.height_keepout_violations.size())},
            {"height_keepout_violations", eval.height_keepout_violations},
            {"constraint_violation_count", static_cast<int>(eval.constraint_violations.size())},
            {"constraint_violations", cviolArr},
            {"max_decoupling_pad_dist_mm", eval.max_decoupling_pad_dist_mm},
            {"decoupling_cap_count", eval.decoupling_cap_count},
            {"decoupling_reversed_count", eval.decoupling_reversed_count},
            {"decoupling_reversed_refs", eval.decoupling_reversed_refs},
            {"misaligned_connector_refs", eval.misaligned_connector_refs},
            {"estimated_ratsnest_crossings", eval.estimated_ratsnest_crossings},
            {"total_manhattan_wirelength_mm", eval.total_manhattan_wirelength_mm},
            {"net_wirelengths_mm", netLens},
        }).dump(),
        valid ? "布局检验通过（零碰撞/出界/限高/约束违规，连接器与去耦朝向正常）"
              : "发现布局碰撞、越界、约束超距或连接器/去耦朝向异常",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbAutorouteNets(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    lixteen::agent::EditorMutationReply geoReply;
    std::string                         geoErr;
    if (!QueryLivePcbGeometry(self, geoReply, geoErr))
        return {false, nlohmann::json({{"ok", false}, {"error", geoErr}}).dump(), "读取板况失败"};

    if (!geoReply.pcb_outline.has_outline)
        return {false, R"({"ok":false,"error":"当前板框为空，请先调用 pcb_set_board_outline 绘制闭合 Edge.Cuts 板框"})", "缺少板框"};

    lixteen::agent::PcbAutorouteOptions opts;
    if (argsObj.contains("layers") && argsObj["layers"].is_array() && !argsObj["layers"].empty())
    {
        opts.layer_names.clear();
        for (const auto& l : argsObj["layers"])
        {
            if (l.is_string() && !l.get<std::string>().empty())
                opts.layer_names.push_back(l.get<std::string>());
        }
    }
    else if (!geoReply.pcb_rules.copper_layer_names.empty())
    {
        opts.layer_names = geoReply.pcb_rules.copper_layer_names;
    }
    else
    {
        opts.layer_names = {"F.Cu"};
        const int innerN = std::max(0, geoReply.pcb_rules.copper_layers - 2);
        for (int i = 1; i <= innerN; ++i)
            opts.layer_names.push_back("In" + std::to_string(i) + ".Cu");
        opts.layer_names.push_back("B.Cu");
    }

    opts.auto_impedance           = argsObj.value("auto_impedance", true);
    opts.auto_detect_diff_pairs   = argsObj.value("auto_detect_diff_pairs", true);
    opts.cleanup_geometry         = argsObj.value("cleanup_geometry", true);
    opts.default_track_width_mm   = argsObj.value("track_width_mm", geoReply.pcb_rules.track_width_mm);
    opts.default_clearance_mm     = argsObj.value("clearance_mm", geoReply.pcb_rules.clearance_mm);
    opts.default_via_diameter_mm  = argsObj.value("via_diameter_mm", geoReply.pcb_rules.via_diameter_mm);
    opts.default_via_drill_mm     = argsObj.value("via_drill_mm", geoReply.pcb_rules.via_drill_mm);
    opts.copper_edge_clearance_mm = std::max(0.35, geoReply.pcb_rules.copper_edge_clearance_mm);
    opts.hole_clearance_mm        = std::max(0.12, geoReply.pcb_rules.hole_clearance_mm);
    opts.hole_to_hole_mm          = std::max(0.12, geoReply.pcb_rules.hole_to_hole_mm);
    opts.grid_step_mm             = argsObj.value("grid_step_mm", 0.25);
    opts.neckdown_width_mm        = argsObj.value("neckdown_width_mm", 0.0);
    opts.allow_vias               = argsObj.value("allow_vias", true);

    if (argsObj.contains("plane_layers") && argsObj["plane_layers"].is_array())
    {
        for (const auto& pl : argsObj["plane_layers"])
        {
            if (pl.is_string() && !pl.get<std::string>().empty())
                opts.plane_layers.push_back(pl.get<std::string>());
        }
    }
    else if (geoReply.pcb_rules.copper_layers >= 4)
    {
        std::set<std::string> autoPlanes;
        for (const auto& zn : geoReply.pcb_zones)
        {
            for (const auto& zl : zn.layers)
            {
                if (zl.rfind("In", 0) == 0)
                    autoPlanes.insert(zl);
            }
        }
        opts.plane_layers.assign(autoPlanes.begin(), autoPlanes.end());
    }

    std::set<std::string> planeLayerSet(opts.plane_layers.begin(), opts.plane_layers.end());
    for (const auto& zn : geoReply.pcb_zones)
    {
        if (zn.max_x_mm > zn.min_x_mm && zn.max_y_mm > zn.min_y_mm && !zn.net_name.empty())
        {
            opts.reference_plane_boxes.push_back({zn.min_x_mm, zn.min_y_mm, zn.max_x_mm, zn.max_y_mm});
            for (const auto& zl : zn.layers)
            {
                if (planeLayerSet.count(zl) > 0)
                {
                    opts.plane_zone_boxes_by_net[zn.net_name].push_back(
                        {zn.min_x_mm, zn.min_y_mm, zn.max_x_mm, zn.max_y_mm});
                    opts.plane_zone_layers_by_net[zn.net_name].push_back(zl);
                    break;
                }
            }
        }
    }

    if (argsObj.contains("crystal_keepouts") && argsObj["crystal_keepouts"].is_array())
    {
        for (const auto& ck : argsObj["crystal_keepouts"])
        {
            if (!ck.is_object()) continue;
            const double x0 = ck.value("min_x_mm", 0.0), y0 = ck.value("min_y_mm", 0.0);
            const double x1 = ck.value("max_x_mm", 0.0), y1 = ck.value("max_y_mm", 0.0);
            if (x1 > x0 && y1 > y0)
                opts.crystal_keepouts.push_back({x0, y0, x1, y1});
        }
    }
    else
    {
        opts.crystal_keepouts = self.m_lastCrystalKeepouts;
    }

    opts.hdi_mode = argsObj.value("hdi_mode", "none");
    if (argsObj.contains("via_spans") && argsObj["via_spans"].is_array())
    {
        for (const auto& vs : argsObj["via_spans"])
        {
            if (!vs.is_object()) continue;
            lixteen::pcb::HdiViaSpanPreset sp;
            sp.via_type    = vs.value("via_type", "through");
            sp.top_layer   = vs.value("top_layer", "F.Cu");
            sp.bot_layer   = vs.value("bot_layer", "B.Cu");
            sp.diameter_mm = vs.value("diameter_mm", sp.via_type == "microvia" ? 0.20 : 0.45);
            sp.drill_mm    = vs.value("drill_mm", sp.via_type == "microvia" ? 0.10 : 0.20);
            sp.cost_weight = vs.value("cost_weight", sp.via_type == "microvia" ? 0.70 : 0.90);
            opts.via_spans.push_back(std::move(sp));
        }
    }
    // Load project stackup preset for accurate microstrip/stripline impedance & HDI span synthesis
    if (self.m_managerFrame && self.m_managerFrame->IsProjectActive())
    {
        const std::filesystem::path projFile(self.m_managerFrame->GetProjectFileName().wc_str());
        const std::filesystem::path impCfgPath = lixteen::pcb::ProjectImpedanceConfigPath(projFile);
        lixteen::pcb::ProjectImpedanceConfig impCfg;
        if (lixteen::pcb::LoadProjectImpedanceConfig(impCfgPath, impCfg) && !impCfg.active_stackup_preset_id.empty())
        {
            if (const auto* preset = lixteen::pcb::FindJlcpcbPresetById(impCfg.active_stackup_preset_id);
                preset && preset->copper_layers == geoReply.pcb_rules.copper_layers)
            {
                opts.stackup = preset->stackup;
                if (opts.hdi_mode == "none" && opts.via_spans.empty() &&
                    !preset->hdi_tier.empty() && preset->hdi_tier != "standard")
                {
                    opts.hdi_mode  = preset->hdi_tier;
                    opts.via_spans = preset->via_spans;
                }
            }
        }
    }
    if (opts.stackup.copper_layers.empty())
    {
        opts.stackup.NormalizeDefaultIfEmpty(std::max(2, geoReply.pcb_rules.copper_layers));
    }

    if (argsObj.contains("nets") && argsObj["nets"].is_array())
    {
        for (const auto& nn : argsObj["nets"])
        {
            if (nn.is_string()) opts.target_nets.push_back(nn.get<std::string>());
        }
    }
    if (argsObj.contains("skip_nets") && argsObj["skip_nets"].is_array())
    {
        for (const auto& sn : argsObj["skip_nets"])
        {
            if (sn.is_string()) opts.skip_nets.push_back(sn.get<std::string>());
        }
    }
    const bool explicitTargetOverride = !opts.target_nets.empty();
    for (const auto& nr : geoReply.pcb_net_rules)
    {
        const bool customTrackW = (std::abs(nr.track_width_mm - geoReply.pcb_rules.track_width_mm) > 0.005);
        const bool customClr    = (std::abs(nr.clearance_mm - geoReply.pcb_rules.clearance_mm) > 0.005);
        const bool customViaD   = (std::abs(nr.via_diameter_mm - geoReply.pcb_rules.via_diameter_mm) > 0.005);
        const bool customViaDr  = (std::abs(nr.via_drill_mm - geoReply.pcb_rules.via_drill_mm) > 0.005);
        opts.net_rules.push_back({
            nr.net_name,
            (argsObj.contains("track_width_mm") && (explicitTargetOverride || !customTrackW))
                ? opts.default_track_width_mm : nr.track_width_mm,
            (argsObj.contains("clearance_mm") && (explicitTargetOverride || !customClr))
                ? opts.default_clearance_mm : nr.clearance_mm,
            (argsObj.contains("via_diameter_mm") && (explicitTargetOverride || !customViaD))
                ? opts.default_via_diameter_mm : nr.via_diameter_mm,
            (argsObj.contains("via_drill_mm") && (explicitTargetOverride || !customViaDr))
                ? opts.default_via_drill_mm : nr.via_drill_mm,
            0,
        });
    }

    auto stripLeadingSlash = [](const std::string& s) -> std::string
    {
        return (!s.empty() && s[0] == '/') ? s.substr(1) : s;
    };
    const bool ripupExisting = argsObj.value("ripup_existing", false);
    std::set<std::string> targetSet;
    std::set<std::string> normTargetSet;
    for (const auto& tn : opts.target_nets)
    {
        targetSet.insert(tn);
        normTargetSet.insert(stripLeadingSlash(tn));
    }
    std::set<std::string> skipSet;
    std::set<std::string> normSkipSet;
    for (const auto& sn : opts.skip_nets)
    {
        skipSet.insert(sn);
        normSkipSet.insert(stripLeadingSlash(sn));
    }

    std::vector<lixteen::agent::PcbRouterPadInput> routerPads;
    std::set<std::string> activeTargetNets;
    for (const auto& fp : geoReply.pcb_footprints)
    {
        for (const auto& pd : fp.pads)
        {
            routerPads.push_back({
                fp.ref, pd.pad_number, pd.world_x_mm, pd.world_y_mm,
                pd.size_x_mm, pd.size_y_mm, pd.drill_mm,
                pd.is_tht, pd.is_npth, pd.copper_layers, pd.net_name,
            });
            const std::string normPadNet = stripLeadingSlash(pd.net_name);
            const bool skipped = (skipSet.count(pd.net_name) > 0) ||
                                 (!normPadNet.empty() && normSkipSet.count(normPadNet) > 0);
            const bool matched = targetSet.empty() ||
                                 (targetSet.count(pd.net_name) > 0) ||
                                 (!normPadNet.empty() && normTargetSet.count(normPadNet) > 0);
            if (!pd.net_name.empty() && !skipped && matched)
            {
                activeTargetNets.insert(pd.net_name);
            }
        }
    }
    if (!opts.target_nets.empty())
    {
        opts.target_nets.assign(activeTargetNets.begin(), activeTargetNets.end());
    }
    if (!opts.skip_nets.empty())
    {
        std::set<std::string> resolvedSkip;
        for (const auto& rp : routerPads)
        {
            const std::string nrp = stripLeadingSlash(rp.net_name);
            if (skipSet.count(rp.net_name) > 0 || (!nrp.empty() && normSkipSet.count(nrp) > 0))
                resolvedSkip.insert(rp.net_name);
        }
        if (!resolvedSkip.empty())
            opts.skip_nets.assign(resolvedSkip.begin(), resolvedSkip.end());
    }

    if (argsObj.contains("diff_pairs") && argsObj["diff_pairs"].is_array())
    {
        auto resolveBoardNetName = [&](const std::string& raw) -> std::string
        {
            if (raw.empty()) return {};
            const std::string norm = stripLeadingSlash(raw);
            for (const auto& rp : routerPads)
            {
                if (rp.net_name == raw) return rp.net_name;
            }
            for (const auto& rp : routerPads)
            {
                if (!rp.net_name.empty() && stripLeadingSlash(rp.net_name) == norm) return rp.net_name;
            }
            return raw;
        };
        for (const auto& dp : argsObj["diff_pairs"])
        {
            if (!dp.is_object()) continue;
            const std::string rawPos = dp.contains("pos") ? dp.value("pos", "") : dp.value("pos_net", "");
            const std::string rawNeg = dp.contains("neg") ? dp.value("neg", "") : dp.value("neg_net", "");
            lixteen::agent::PcbDiffPairRoutingReq req;
            req.pos_net     = resolveBoardNetName(rawPos);
            req.neg_net     = resolveBoardNetName(rawNeg);
            req.width_mm    = dp.value("width_mm", 0.0);
            req.gap_mm      = dp.value("gap_mm", 0.0);
            req.target_ohms = dp.value("target_ohms", 0.0);
            if (!req.pos_net.empty() && !req.neg_net.empty() && req.pos_net != req.neg_net)
            {
                opts.diff_pairs.push_back(std::move(req));
            }
        }
    }

    std::vector<lixteen::agent::PcbExistingTrackInput> exTracks;
    for (const auto& tr : geoReply.pcb_tracks)
    {
        if (ripupExisting && activeTargetNets.count(tr.net_name) > 0) continue;
        exTracks.push_back({tr.x1_mm, tr.y1_mm, tr.x2_mm, tr.y2_mm, tr.width_mm, tr.layer, tr.net_name});
    }
    std::vector<lixteen::agent::PcbExistingViaInput> exVias;
    for (const auto& vi : geoReply.pcb_vias)
    {
        if (ripupExisting && activeTargetNets.count(vi.net_name) > 0) continue;
        exVias.push_back({vi.x_mm, vi.y_mm, vi.diameter_mm, vi.drill_mm, vi.net_name,
                          vi.top_layer, vi.bot_layer, vi.via_type});
    }

    const auto routeRes = lixteen::agent::AutoroutePcbNets(
        ToPcbOutlineSpec(geoReply.pcb_outline), routerPads, exTracks, exVias, opts);

    lixteen::agent::PcbMutationCommand addCmd;
    addCmd.action       = "add_items";
    addCmd.commit_label = argsObj.value("commit_label", "Lixteen AI 自动布线");
    if (ripupExisting)
    {
        for (const auto& an : activeTargetNets)
            addCmd.ripup_nets.push_back(an);
    }
    for (const auto& seg : routeRes.tracks)
        addCmd.tracks.push_back({seg.x1_mm, seg.y1_mm, seg.x2_mm, seg.y2_mm, seg.width_mm, seg.layer, seg.net_name});
    for (const auto& via : routeRes.vias)
        addCmd.vias.push_back({via.x_mm, via.y_mm, via.diameter_mm, via.drill_mm, via.top_layer, via.bot_layer, via.net_name, via.via_type});

    int committedSteps = 0;
    int undoDepth      = geoReply.undo_stack_depth;
    if (!addCmd.tracks.empty() || !addCmd.vias.empty() || !addCmd.ripup_nets.empty())
    {
        std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(addCmd);
        self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

        lixteen::agent::EditorMutationReply reply;
        if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
        {
            return {
                false,
                nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "写入自动布线结果失败" : reply.error}}).dump(),
                "写入布线失败",
            };
        }
        committedSteps = reply.committed_steps;
        undoDepth      = reply.undo_stack_depth;
        RecordPcbSteps(self, addCmd.commit_label, committedSteps);
    }

    self.SyncAllPlayerTitles();
    if (self.m_agentPane) self.m_agentPane->RefreshPaneState();

    nlohmann::json netSums = nlohmann::json::array();
    for (const auto& s : routeRes.net_summaries)
    {
        netSums.push_back({
            {"net_name", s.net_name}, {"pad_count", s.pad_count},
            {"routed", s.routed}, {"track_count", s.track_count},
            {"via_count", s.via_count}, {"length_mm", s.length_mm}, {"note", s.note},
        });
    }
    const bool allRouted     = (routeRes.unrouted_nets == 0);
    const bool partialRouted = (!allRouted && routeRes.routed_nets > 0);
    const bool callOk        = allRouted || partialRouted;
    return {
        callOk,
        nlohmann::json({
            {"ok", callOk},
            {"all_routed", allRouted},
            {"partial", partialRouted},
            {"total_nets", routeRes.total_nets},
            {"routed_nets", routeRes.routed_nets},
            {"unrouted_nets", routeRes.unrouted_nets},
            {"track_count", static_cast<int>(routeRes.tracks.size())},
            {"via_count", static_cast<int>(routeRes.vias.size())},
            {"corners_mitered", routeRes.corners_mitered},
            {"acute_angles_beveled", routeRes.acute_angles_beveled},
            {"impedance_nets_tuned", routeRes.impedance_nets_tuned},
            {"plane_layers", opts.plane_layers},
            {"net_summaries", netSums},
            {"warnings", routeRes.warnings},
            {"committed_steps", committedSteps},
            {"undo_stack_depth", undoDepth},
        }).dump(),
        "已布通 " + std::to_string(routeRes.routed_nets) + "/" + std::to_string(routeRes.total_nets) +
            " 条网络（" + std::to_string(routeRes.tracks.size()) + " 段走线，" +
            std::to_string(routeRes.vias.size()) + " 个过孔）",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbRipupTracks(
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
    if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
        return {false, R"({"ok":false,"error":"无法打开 PCB 编辑器"})", "PCB 未就绪"};

    lixteen::agent::PcbMutationCommand cmd;
    cmd.action        = "ripup_tracks";
    cmd.ripup_all     = argsObj.value("all", false);
    cmd.include_vias  = argsObj.value("include_vias", true);
    cmd.include_zones = argsObj.value("include_zones", false);
    cmd.commit_label  = argsObj.value("commit_label", "Lixteen AI 拆线");
    if (argsObj.contains("nets") && argsObj["nets"].is_array())
    {
        for (const auto& nn : argsObj["nets"])
        {
            if (nn.is_string()) cmd.ripup_nets.push_back(nn.get<std::string>());
        }
    }

    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "拆除 PCB 走线失败" : reply.error}}).dump(),
            "拆线失败",
        };
    }

    RecordPcbSteps(self, cmd.commit_label, reply.committed_steps);
    self.SyncAllPlayerTitles();
    if (self.m_agentPane) self.m_agentPane->RefreshPaneState();

    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"deleted_count", reply.deleted_count},
            {"committed_steps", reply.committed_steps},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "已拆除 " + std::to_string(reply.deleted_count) + " 个铜箔对象",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbManageCopperZones(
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
    if (!self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
        return {false, R"({"ok":false,"error":"无法打开 PCB 编辑器"})", "PCB 未就绪"};

    lixteen::agent::PcbMutationCommand cmd;
    cmd.action                    = "manage_copper_zones";
    cmd.commit_label              = argsObj.value("commit_label", "Lixteen AI 铺铜管理");
    cmd.zone.op                   = argsObj.value("action", "add_and_fill");
    cmd.zone.net_name             = argsObj.value("net_name", "GND");
    cmd.zone.use_board_outline    = argsObj.value("use_board_outline", true);
    cmd.zone.edge_inset_mm        = argsObj.value("edge_inset_mm", 0.55);
    cmd.zone.clearance_mm         = argsObj.value("clearance_mm", 0.25);
    cmd.zone.min_thickness_mm     = argsObj.value("min_thickness_mm", 0.20);
    cmd.zone.pad_connection       = argsObj.value("pad_connection", "thermal");
    cmd.zone.thermal_gap_mm       = argsObj.value("thermal_gap_mm", 0.25);
    cmd.zone.thermal_bridge_mm    = argsObj.value("thermal_bridge_mm", 0.35);
    cmd.zone.remove_islands       = argsObj.value("remove_islands", "always");
    cmd.zone.priority             = argsObj.value("priority", 0);

    if (argsObj.contains("layers") && argsObj["layers"].is_array())
    {
        cmd.zone.layers.clear();
        for (const auto& ly : argsObj["layers"])
        {
            if (ly.is_string()) cmd.zone.layers.push_back(ly.get<std::string>());
        }
    }
    if (cmd.zone.layers.empty())
        cmd.zone.layers = {"F.Cu", "B.Cu"};

    if (argsObj.contains("polygon_points") && argsObj["polygon_points"].is_array())
    {
        for (const auto& pt : argsObj["polygon_points"])
        {
            if (pt.is_object())
                cmd.zone.points.push_back({pt.value("x_mm", 0.0), pt.value("y_mm", 0.0)});
        }
    }

    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
    self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, reply) || !reply.ok)
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", reply.error.empty() ? "铺铜操作失败" : reply.error}}).dump(),
            "铺铜失败",
        };
    }

    RecordPcbSteps(self, cmd.commit_label, reply.committed_steps);
    self.SyncAllPlayerTitles();
    if (self.m_agentPane) self.m_agentPane->RefreshPaneState();

    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"action", cmd.zone.op},
            {"net_name", cmd.zone.net_name},
            {"layers", cmd.zone.layers},
            {"created_uuids", reply.created_uuids},
            {"modified_count", reply.modified_count},
            {"deleted_count", reply.deleted_count},
            {"committed_steps", reply.committed_steps},
            {"undo_stack_depth", reply.undo_stack_depth},
        }).dump(),
        "已完成铺铜操作 (" + cmd.zone.op + " / " + cmd.zone.net_name + ")",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandlePcbExportManufacturingPackage(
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

    const std::string profile = argsObj.value("profile", std::string("jlcpcb"));
    std::string       outDir  = argsObj.value("output_dir", std::string());
    const bool refillZones    = argsObj.value("refill_zones", true);
    const bool smdOnlyCpl     = argsObj.value("smd_only_cpl", false);
    const bool excludeDnp     = argsObj.value("exclude_dnp", true);
    if (!outDir.empty())
    {
        const std::filesystem::path projDir(self.m_managerFrame->Prj().GetProjectPath().wc_str());
        const std::filesystem::path rawOut = PathFromUtf8(outDir);
        const std::filesystem::path absOut =
            rawOut.is_absolute() ? rawOut.lexically_normal() : (projDir / rawOut).lexically_normal();
        if (!IsPathWithinDir(absOut, projDir))
        {
            return {false, R"({"ok":false,"error":"出于安全策略限制，AI 工具只能将制造包导出到当前工程目录内"})", "路径越界"};
        }
        outDir = PathToUtf8(absOut);
    }

    std::string resJson;
    std::string errMsg;
    if (!self.ExportManufacturingPackage(profile, outDir, refillZones, smdOnlyCpl, excludeDnp,
                                    resJson, errMsg))
    {
        return {
            false,
            nlohmann::json({{"ok", false}, {"error", errMsg}}).dump(),
            errMsg.empty() ? "导出制造生产包失败" : errMsg,
        };
    }
    return {
        true,
        resJson,
        "已导出制造资料，请核对装配报告，尚未投产签核 (" + profile + ")",
    };
}

