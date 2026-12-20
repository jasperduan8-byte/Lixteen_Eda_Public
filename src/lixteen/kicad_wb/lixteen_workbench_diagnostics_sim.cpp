#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_drc_config_dialog.h"
#include "kicad_wb/lixteen_check_launcher_dialog.h"

using namespace lixteen::wb::host_detail;

void LIXTEEN_WORKBENCH_HOST::RunLiveChecks(bool aRunErc, bool aRunDrc, bool aShowInspectorPane)
{
    if (!m_managerFrame)
    {
        return;
    }

    if (!m_managerFrame->IsProjectActive())
    {
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info,
            "no_project",
            "尚未打开工程",
            "请先通过顶部工具栏新建、打开或导入一个 KiCad/外部工程，然后再运行 ERC / DRC 检查。");
        if (aShowInspectorPane)
        {
            ShowCheckInspectorPane(-1);
        }
        RefreshDiagnosticViews();
        return;
    }

    const int previousTabSelection = m_notebook ? m_notebook->GetSelection() : wxNOT_FOUND;

    if (aRunErc && openOrEnsurePlayer(FRAME_SCH, false))
    {
        std::string payload;
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
        auto ercEntries = lixteen::workbench::DeserializeEntriesPayload(payload);
        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Erc,
                                      std::move(ercEntries));
    }

    if (aRunDrc && openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        std::string payload = "LIXTEEN_RUN_PCB_DRC:" + lixteen::pcb::SerializeDrcRunProfileJson(m_pcbDrcProfile);
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
        auto drcEntries = lixteen::workbench::DeserializeEntriesPayload(payload);
        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Drc,
                                      std::move(drcEntries));
    }

    if (m_notebook && previousTabSelection != wxNOT_FOUND &&
        previousTabSelection < static_cast<int>(m_notebook->GetPageCount()) &&
        m_notebook->GetSelection() != previousTabSelection)
    {
        m_notebook->ChangeSelection(static_cast<size_t>(previousTabSelection));
        OnNotebookPageChanged();
    }

    if (m_checkInspectorPane)
    {
        m_checkInspectorPane->MarkChecksExecuted();
    }

    const auto counts =
        (aRunErc && !aRunDrc)
            ? m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Erc)
            : ((!aRunErc && aRunDrc)
                   ? m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Drc)
                   : lixteen::workbench::CountInspectionDiagnostics(m_messagesBoard));
    const size_t warnTotal = counts.warnings + counts.unconnected;
    const std::string checkTitle =
        (aRunErc && aRunDrc) ? "ERC + DRC 规则检查完成"
                             : (aRunErc ? "原理图 ERC 检查完成" : "PCB DRC 检查完成");
    const std::string checkDetail =
        "错误: " + std::to_string(counts.errors) +
        " · 警告: " + std::to_string(counts.warnings) +
        " · 未连接: " + std::to_string(counts.unconnected) +
        (counts.info > 0 ? (" · AI/提示: " + std::to_string(counts.info)) : "");
    const auto sumSev =
        counts.errors > 0 ? lixteen::workbench::DiagnosticSeverity::Error
                          : (warnTotal > 0 ? lixteen::workbench::DiagnosticSeverity::Warning
                                           : lixteen::workbench::DiagnosticSeverity::Info);
    const std::string sumCode =
        (counts.errors == 0 && warnTotal == 0) ? "check_summary_clean" : "check_summary";
    AppendSystemConsoleMessage(sumSev, sumCode, checkTitle, checkDetail);

    if (aShowInspectorPane)
    {
        ShowCheckInspectorPane(-1);
    }
    RefreshDiagnosticViews();

    const wxString summary = wxString::FromUTF8(
        std::string("检查完成 — 错误: ") + std::to_string(counts.errors) +
        " | 警告: " + std::to_string(counts.warnings) +
        " | 未连接: " + std::to_string(counts.unconnected));
    m_managerFrame->SetStatusText(summary, 0);
}

void LIXTEEN_WORKBENCH_HOST::OpenPcbDrcConfigDialog()
{
    if (!m_managerFrame)
    {
        return;
    }
    if (!m_managerFrame->IsProjectActive())
    {
        RunLiveChecks(false, true, true);
        return;
    }

    lixteen::wb::LixteenDrcConfigDialog dlg(m_managerFrame, m_pcbDrcProfile, IsDarkWorkbenchTheme());
    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }

    const auto action = dlg.GetResultAction();
    if (action == lixteen::wb::LixteenDrcConfigDialog::ResultAction::RunDrc)
    {
        m_pcbDrcProfile = dlg.GetProfile();
        RunPcbDrcWithProfile(m_pcbDrcProfile, true);
    }
    else if (action == lixteen::wb::LixteenDrcConfigDialog::ResultAction::OpenBoardRules)
    {
        RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.Control.boardSetup", true);
    }
    else if (action == lixteen::wb::LixteenDrcConfigDialog::ResultAction::ClearMarkers)
    {
        ClearPcbOnlineDrc();
    }
}

void LIXTEEN_WORKBENCH_HOST::RunPcbDrcWithProfile(const lixteen::pcb::DrcRunProfile& aProfile,
                                                  bool                               aShowInspectorPane)
{
    m_pcbDrcProfile = aProfile;
    RunLiveChecks(false, true, aShowInspectorPane);
}

void LIXTEEN_WORKBENCH_HOST::SyncExistingPcbDrcToSidebar(bool aShowInspectorPane)
{
    if (!m_managerFrame || !m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        return;
    }
    std::string payload = "LIXTEEN_COLLECT_EXISTING_PCB_DRC";
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);
    auto drcEntries = lixteen::workbench::DeserializeEntriesPayload(payload);
    m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Drc,
                                  std::move(drcEntries));
    if (m_checkInspectorPane)
    {
        m_checkInspectorPane->MarkChecksExecuted();
    }
    if (aShowInspectorPane)
    {
        ShowCheckInspectorPane(-1);
    }
    RefreshDiagnosticViews();
}

void LIXTEEN_WORKBENCH_HOST::OpenInteractiveDrcDialog()
{
    OpenPcbDrcConfigDialog();
}

void LIXTEEN_WORKBENCH_HOST::OpenInteractiveErcDialog()
{
    if (!m_managerFrame)
    {
        return;
    }
    if (!m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(
            wxString::FromUTF8("请先打开或新建一个工程，再运行原理图电气规则检查 (ERC)。"),
            wxString::FromUTF8("原理图电气规则检查 (ERC)"),
            wxOK | wxICON_INFORMATION,
            m_managerFrame);
        return;
    }

    lixteen::wb::LIXTEEN_CHECK_LAUNCHER_DIALOG dlg(
        m_managerFrame, this, lixteen::wb::CheckLauncherMode::SchematicErc);
    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }

    const auto req = dlg.BuildErcRequest();
    const int  previousTabSelection = m_notebook ? m_notebook->GetSelection() : wxNOT_FOUND;

    if (openOrEnsurePlayer(FRAME_SCH, false))
    {
        nlohmann::json j = {
            {"enabled_groups", req.enabled_groups},
            {"current_sheet_only", req.current_sheet_only},
        };
        std::string payload = "LIXTEEN_RUN_ERC_SELECTIVE:" + j.dump();
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
        auto ercEntries = lixteen::workbench::DeserializeEntriesPayload(payload);
        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::Erc,
                                      std::move(ercEntries));
    }

    if (m_notebook && previousTabSelection != wxNOT_FOUND &&
        previousTabSelection < static_cast<int>(m_notebook->GetPageCount()) &&
        m_notebook->GetSelection() != previousTabSelection)
    {
        m_notebook->ChangeSelection(static_cast<size_t>(previousTabSelection));
        OnNotebookPageChanged();
    }

    if (m_checkInspectorPane)
    {
        m_checkInspectorPane->MarkChecksExecuted();
    }

    const auto   counts    = m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Erc);
    const size_t warnTotal = counts.warnings + counts.unconnected;
    const std::string checkDetail =
        "错误: " + std::to_string(counts.errors) +
        " · 警告: " + std::to_string(counts.warnings);
    const auto sumSev =
        counts.errors > 0 ? lixteen::workbench::DiagnosticSeverity::Error
                          : (warnTotal > 0 ? lixteen::workbench::DiagnosticSeverity::Warning
                                           : lixteen::workbench::DiagnosticSeverity::Info);
    AppendSystemConsoleMessage(
        sumSev,
        (counts.errors == 0 && warnTotal == 0) ? "check_summary_clean" : "check_summary",
        "原理图 ERC 检查完成（已选 " + std::to_string(dlg.SelectedItemCount()) + " 项）",
        checkDetail);

    ShowCheckInspectorPane(-1);
    RefreshDiagnosticViews();

    const wxString summary = wxString::FromUTF8(
        std::string("ERC 检查完成 — 错误: ") + std::to_string(counts.errors) +
        " | 警告: " + std::to_string(counts.warnings));
    m_managerFrame->SetStatusText(summary, 0);
}


namespace
{

std::string CurrentLocalTimeHHMMSS()
{
    const std::time_t now = std::time(nullptr);
    std::tm           localTm{};
#ifdef _WIN32
    ::localtime_s(&localTm, &now);
#else
    ::localtime_r(&now, &localTm);
#endif
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
                  localTm.tm_hour, localTm.tm_min, localTm.tm_sec);
    return std::string(buf);
}
}  // namespace

void LIXTEEN_WORKBENCH_HOST::ClearProjectDiagnostics()
{
    m_messagesBoard.Clear();
    m_systemConsoleLog.clear();
    RefreshDiagnosticViews();
    SyncWorkbenchTitle();
}

void LIXTEEN_WORKBENCH_HOST::ClearInspectionDiagnostics()
{
    m_messagesBoard.ClearSource(lixteen::workbench::DiagnosticSource::Erc);
    m_messagesBoard.ClearSource(lixteen::workbench::DiagnosticSource::Drc);
    m_messagesBoard.ClearSource(lixteen::workbench::DiagnosticSource::AiCheck);
    m_messagesBoard.ClearSource(lixteen::workbench::DiagnosticSource::Import);
    if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        std::string payload = "LIXTEEN_CLEAR_PCB_DRC";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
    }
    if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        std::string payload = "LIXTEEN_CLEAR_SCH_ERC";
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
    }
    RefreshDiagnosticViews();
    SyncWorkbenchTitle();
}

void LIXTEEN_WORKBENCH_HOST::ClearPcbOnlineDrc()
{
    if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        std::string payload = "LIXTEEN_CLEAR_PCB_DRC";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
    }
    m_messagesBoard.ClearSource(lixteen::workbench::DiagnosticSource::Drc);
    RefreshDiagnosticViews();
    SyncWorkbenchTitle();
    if (m_managerFrame)
    {
        m_managerFrame->SetStatusText(wxString::FromUTF8("已一键清除当前 PCB 在线 DRC 标记"), 0);
    }
}

bool LIXTEEN_WORKBENCH_HOST::BuildLiveSimBoardSnapshot(lixteen::sim::SimBoardSnapshot& aOut,
                                                       std::string&                    aErr)
{
    aOut = {};
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aErr = "当前未打开工程";
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        aErr = "无法打开 PCB 编辑器";
        return false;
    }

    lixteen::agent::PcbMutationCommand qCmd;
    qCmd.action = "query_board_geometry";
    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(qCmd);
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    lixteen::agent::EditorMutationReply geo;
    if (!lixteen::agent::ParseEditorMutationReplyJson(payload, geo) || !geo.ok)
    {
        aErr = geo.error.empty() ? "读取实时 PCB 几何与叠构数据失败" : geo.error;
        return false;
    }

    const std::filesystem::path projFile(m_managerFrame->GetProjectFileName().wc_str());
    aOut.project_name = projFile.stem().u8string().empty()
                            ? "LixteenPCB"
                            : std::string(reinterpret_cast<const char*>(projFile.stem().u8string().c_str()));

    const int cuLayers = std::clamp(geo.pcb_rules.copper_layers, 2, lixteen::pcb::kMaxCopperLayers);
    const std::filesystem::path impCfgPath = lixteen::pcb::ProjectImpedanceConfigPath(projFile);
    lixteen::pcb::ProjectImpedanceConfig impCfg;
    if (lixteen::pcb::LoadProjectImpedanceConfig(impCfgPath, impCfg) && !impCfg.active_stackup_preset_id.empty())
    {
        if (const auto* preset = lixteen::pcb::FindJlcpcbPresetById(impCfg.active_stackup_preset_id);
            preset && preset->copper_layers == cuLayers)
        {
            aOut.stackup = preset->stackup;
        }
    }
    if (aOut.stackup.copper_layers.empty())
    {
        if (!geo.pcb_rules.stackup_preset_id.empty())
        {
            if (const auto* preset = lixteen::pcb::FindJlcpcbPresetById(geo.pcb_rules.stackup_preset_id);
                preset && preset->copper_layers == cuLayers)
            {
                aOut.stackup = preset->stackup;
            }
        }
    }
    if (aOut.stackup.copper_layers.empty())
    {
        aOut.stackup.NormalizeDefaultIfEmpty(cuLayers);
    }

    auto resolveLayerIdx = [&](const std::string& layerName) -> int
    {
        if (layerName == "F.Cu") return 0;
        if (layerName == "B.Cu") return std::max(1, static_cast<int>(aOut.stackup.copper_layers.size()) - 1);
        for (int i = 0; i < static_cast<int>(aOut.stackup.copper_layers.size()); ++i)
        {
            if (aOut.stackup.copper_layers[static_cast<std::size_t>(i)].layer_name == layerName)
                return i;
        }
        if (layerName.rfind("In", 0) == 0)
        {
            const std::size_t dot = layerName.find('.');
            try
            {
                const int idx = std::stoi(layerName.substr(2, dot == std::string::npos ? std::string::npos : dot - 2));
                return std::clamp(idx, 0, std::max(1, static_cast<int>(aOut.stackup.copper_layers.size()) - 1));
            }
            catch (...)
            {
            }
        }
        return 0;
    };

    if (geo.pcb_outline.has_outline && geo.pcb_outline.width_mm > 1.0 && geo.pcb_outline.height_mm > 1.0)
    {
        aOut.min_x_mm = geo.pcb_outline.x_mm;
        aOut.min_y_mm = geo.pcb_outline.y_mm;
        aOut.max_x_mm = geo.pcb_outline.x_mm + geo.pcb_outline.width_mm;
        aOut.max_y_mm = geo.pcb_outline.y_mm + geo.pcb_outline.height_mm;
        for (const auto& pt : geo.pcb_outline.points)
        {
            aOut.board_outline.push_back({pt.x_mm, pt.y_mm});
        }
    }
    else
    {
        double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
        auto expand = [&](double x, double y) {
            minX = std::min(minX, x);
            minY = std::min(minY, y);
            maxX = std::max(maxX, x);
            maxY = std::max(maxY, y);
        };
        for (const auto& fp : geo.pcb_footprints) expand(fp.x_mm, fp.y_mm);
        for (const auto& tr : geo.pcb_tracks) { expand(tr.x1_mm, tr.y1_mm); expand(tr.x2_mm, tr.y2_mm); }
        for (const auto& zn : geo.pcb_zones) { expand(zn.min_x_mm, zn.min_y_mm); expand(zn.max_x_mm, zn.max_y_mm); }
        if (minX < maxX && minY < maxY)
        {
            aOut.min_x_mm = minX - 4.0;
            aOut.min_y_mm = minY - 4.0;
            aOut.max_x_mm = maxX + 4.0;
            aOut.max_y_mm = maxY + 4.0;
        }
        else
        {
            aOut.min_x_mm = 0.0;
            aOut.min_y_mm = 0.0;
            aOut.max_x_mm = 60.0;
            aOut.max_y_mm = 40.0;
        }
    }

    aOut.tracks.reserve(geo.pcb_tracks.size());
    for (const auto& tr : geo.pcb_tracks)
    {
        lixteen::sim::SimTrackSeg s;
        s.net_name     = tr.net_name;
        s.layer_name   = tr.layer;
        s.cu_layer_idx = resolveLayerIdx(tr.layer);
        s.x1_mm        = tr.x1_mm;
        s.y1_mm        = tr.y1_mm;
        s.x2_mm        = tr.x2_mm;
        s.y2_mm        = tr.y2_mm;
        s.width_mm     = std::max(0.05, tr.width_mm);
        aOut.tracks.push_back(std::move(s));
    }

    aOut.vias.reserve(geo.pcb_vias.size());
    for (const auto& v : geo.pcb_vias)
    {
        lixteen::sim::SimVia sv;
        sv.net_name       = v.net_name;
        sv.x_mm           = v.x_mm;
        sv.y_mm           = v.y_mm;
        sv.diameter_mm    = std::max(0.12, v.diameter_mm);
        sv.drill_mm       = std::max(0.06, v.drill_mm);
        sv.via_type       = v.via_type.empty() ? "through" : v.via_type;
        sv.top_layer      = v.top_layer.empty() ? "F.Cu" : v.top_layer;
        sv.bot_layer      = v.bot_layer.empty() ? "B.Cu" : v.bot_layer;
        sv.top_cu_idx     = resolveLayerIdx(sv.top_layer);
        sv.bot_cu_idx     = resolveLayerIdx(sv.bot_layer);
        sv.backdrill_mode = v.backdrill_mode.empty() ? "none" : v.backdrill_mode;
        if (!v.top_backdrill_layer.empty())
            sv.top_backdrill_cu_idx = resolveLayerIdx(v.top_backdrill_layer);
        if (!v.bot_backdrill_layer.empty())
            sv.bot_backdrill_cu_idx = resolveLayerIdx(v.bot_backdrill_layer);
        aOut.vias.push_back(std::move(sv));
    }

    aOut.footprints.reserve(geo.pcb_footprints.size());
    for (const auto& fp : geo.pcb_footprints)
    {
        lixteen::sim::SimFootprintInfo sfp;
        sfp.ref          = fp.ref;
        sfp.value        = fp.value;
        sfp.fpid         = fp.fpid;
        sfp.x_mm         = fp.x_mm;
        sfp.y_mm         = fp.y_mm;
        sfp.layer_name   = fp.layer.empty() ? "F.Cu" : fp.layer;
        sfp.cu_layer_idx = resolveLayerIdx(sfp.layer_name);
        const double rad = fp.angle_deg * 3.14159265358979323846 / 180.0;
        const double ca  = std::cos(rad);
        const double sa  = std::sin(rad);
        const double lx0 = (fp.local_crtyd_max_x_mm > fp.local_crtyd_min_x_mm) ? fp.local_crtyd_min_x_mm : -1.5;
        const double lx1 = (fp.local_crtyd_max_x_mm > fp.local_crtyd_min_x_mm) ? fp.local_crtyd_max_x_mm : 1.5;
        const double ly0 = (fp.local_crtyd_max_y_mm > fp.local_crtyd_min_y_mm) ? fp.local_crtyd_min_y_mm : -1.5;
        const double ly1 = (fp.local_crtyd_max_y_mm > fp.local_crtyd_min_y_mm) ? fp.local_crtyd_max_y_mm : 1.5;
        const double cs[4][2] = {{lx0, ly0}, {lx1, ly0}, {lx1, ly1}, {lx0, ly1}};
        sfp.min_x_mm = 1e9; sfp.min_y_mm = 1e9; sfp.max_x_mm = -1e9; sfp.max_y_mm = -1e9;
        for (const auto& c : cs)
        {
            const double wx = fp.x_mm + c[0] * ca - c[1] * sa;
            const double wy = fp.y_mm + c[0] * sa + c[1] * ca;
            sfp.min_x_mm = std::min(sfp.min_x_mm, wx);
            sfp.min_y_mm = std::min(sfp.min_y_mm, wy);
            sfp.max_x_mm = std::max(sfp.max_x_mm, wx);
            sfp.max_y_mm = std::max(sfp.max_y_mm, wy);
        }
        aOut.footprints.push_back(std::move(sfp));

        for (const auto& pd : fp.pads)
        {
            lixteen::sim::SimPad sp;
            sp.ref        = fp.ref;
            sp.pad_number = pd.pad_number;
            sp.net_name   = pd.net_name;
            sp.x_mm       = pd.world_x_mm;
            sp.y_mm       = pd.world_y_mm;
            sp.size_x_mm  = std::max(0.15, pd.size_x_mm);
            sp.size_y_mm  = std::max(0.15, pd.size_y_mm);
            sp.drill_mm   = pd.drill_mm;
            sp.is_tht     = pd.is_tht;
            sp.is_npth    = pd.is_npth;
            if (!pd.copper_layers.empty())
            {
                for (const auto& ln : pd.copper_layers)
                    sp.cu_layer_indices.push_back(resolveLayerIdx(ln));
            }
            else if (pd.is_tht)
            {
                for (int ci = 0; ci < static_cast<int>(aOut.stackup.copper_layers.size()); ++ci)
                    sp.cu_layer_indices.push_back(ci);
            }
            else
            {
                sp.cu_layer_indices.push_back(resolveLayerIdx(fp.layer));
            }
            aOut.pads.push_back(std::move(sp));
        }
    }

    for (const auto& zn : geo.pcb_zones)
    {
        if (zn.layers.empty()) continue;
        for (const auto& ln : zn.layers)
        {
            lixteen::sim::SimZonePolygon sz;
            sz.uuid         = zn.uuid;
            sz.net_name     = zn.net_name;
            sz.layer_name   = ln;
            sz.cu_layer_idx = resolveLayerIdx(ln);
            sz.is_filled    = zn.is_filled;
            sz.min_x_mm     = zn.min_x_mm;
            sz.min_y_mm     = zn.min_y_mm;
            sz.max_x_mm     = zn.max_x_mm;
            sz.max_y_mm     = zn.max_y_mm;
            aOut.zones.push_back(std::move(sz));
        }
    }

    aOut.NormalizeStackupAndIndices();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::PushMultiphysicsOverlayToPcb(const lixteen::sim::SimOverlayPayload& aOverlay)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
        return false;
    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
        return false;
    std::string payload = "LIXTEEN_PCB_SIM_OVERLAY:" + lixteen::sim::SerializeSimOverlayJson(aOverlay);
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const auto parsed = nlohmann::json::parse(payload, nullptr, false);
    return parsed.is_object() && parsed.value("ok", false);
}

void LIXTEEN_WORKBENCH_HOST::OpenMultiphysicsSimDialog(int aInitialTab)
{
    lixteen::sim::SimBoardSnapshot snap;
    std::string err;
    if (!BuildLiveSimBoardSnapshot(snap, err))
    {
        LixteenShowMessageBox(wxString::FromUTF8("无法启动多物理场仿真：" + err),
                     wxString::FromUTF8("Lixteen 多物理场仿真"),
                     wxOK | wxICON_WARNING, m_managerFrame);
        return;
    }

    lixteen::wb::LIXTEEN_MULTIPHYSICS_SIM_DIALOG dlg(m_managerFrame, this, snap, aInitialTab);
    dlg.ApplyTheme(m_uiPrefs.dark_ui);
    dlg.ShowModal();
}

bool LIXTEEN_WORKBENCH_HOST::IsActivePcbMetricUnits() const
{
    auto checkFrame = [](KIWAY_PLAYER* aPl) -> std::optional<bool> {
        if (EDA_DRAW_FRAME* df = dynamic_cast<EDA_DRAW_FRAME*>(aPl))
        {
            const EDA_UNITS u = df->GetUserUnits();
            return u != EDA_UNITS::MILS && u != EDA_UNITS::INCH;
        }
        return std::nullopt;
    };

    if (auto res = checkFrame(ActivePlayer()))
    {
        return *res;
    }
    if (m_managerFrame)
    {
        if (auto res = checkFrame(m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false)))
        {
            return *res;
        }
        if (auto res = checkFrame(m_managerFrame->Kiway().Player(FRAME_SCH, false)))
        {
            return *res;
        }
    }
    return true;
}

void LIXTEEN_WORKBENCH_HOST::ToggleActiveEditorUnits()
{
    const bool      nextMetric = !IsActivePcbMetricUnits();
    const EDA_UNITS targetUnit = nextMetric ? EDA_UNITS::MM : EDA_UNITS::MILS;
    bool            changed    = false;

    if (EDA_DRAW_FRAME* df = dynamic_cast<EDA_DRAW_FRAME*>(ActivePlayer()))
    {
        df->ChangeUserUnits(targetUnit);
        df->Refresh();
        changed = true;
    }

    if (m_managerFrame)
    {
        for (FRAME_T ft : {FRAME_PCB_EDITOR, FRAME_SCH})
        {
            if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
            {
                if (EDA_DRAW_FRAME* df = dynamic_cast<EDA_DRAW_FRAME*>(pl))
                {
                    if (ft == FRAME_PCB_EDITOR || pl == ActivePlayer())
                    {
                        df->ChangeUserUnits(targetUnit);
                        df->Refresh();
                        changed = true;
                    }
                }
            }
        }
        if (changed)
        {
            m_managerFrame->SetStatusText(
                wxString::FromUTF8(nextMetric ? "已切换工程单位为 毫米 (mm)"
                                              : "已切换工程单位为 密耳 (mil)"),
                0);
        }
    }

    SyncToolbarChromeState();
}

void LIXTEEN_WORKBENCH_HOST::OpenEngineeringCalculatorDialog(const std::string& aInitialToolId)
{
    wxWindow* parentWin = m_managerFrame ? static_cast<wxWindow*>(m_managerFrame) : nullptr;
    lixteen::wb::LIXTEEN_CALCULATOR_DIALOG dlg(parentWin, this, aInitialToolId);
    dlg.ApplyThemeMode(GetWorkbenchThemeMode());
    dlg.ShowModal();
}

void LIXTEEN_WORKBENCH_HOST::ShowUnitConverterDialog()
{
    OpenEngineeringCalculatorDialog("unit_converter");
}

void LIXTEEN_WORKBENCH_HOST::AppendSystemConsoleMessage(
    lixteen::workbench::DiagnosticSeverity aSeverity,
    const std::string& aCode,
    const std::string& aTitle,
    const std::string& aDetail,
    const lixteen::workbench::FocusTarget& aTarget)
{
    lixteen::workbench::DiagnosticEntry entry;
    entry.source    = lixteen::workbench::DiagnosticSource::System;
    entry.severity  = aSeverity;
    entry.code      = aCode;
    entry.title     = aTitle;
    entry.detail    = aDetail;
    entry.timestamp = CurrentLocalTimeHHMMSS();
    entry.target    = aTarget;
    m_systemConsoleLog.push_back(std::move(entry));
    if (m_systemConsoleLog.size() > 60)
    {
        m_systemConsoleLog.erase(m_systemConsoleLog.begin());
    }
    if (m_messagesPane)
    {
        m_messagesPane->RefreshFromBoard();
    }
}

void LIXTEEN_WORKBENCH_HOST::ClearSystemConsoleMessages()
{
    m_systemConsoleLog.clear();
    if (m_messagesPane)
    {
        m_messagesPane->RefreshFromBoard();
    }
}

void LIXTEEN_WORKBENCH_HOST::RefreshDiagnosticViews()
{
    if (m_checkInspectorPane)
    {
        m_checkInspectorPane->RefreshFromBoard();
    }
    if (m_messagesPane)
    {
        m_messagesPane->RefreshFromBoard();
    }
    SyncToolbarChromeState();
}

void LIXTEEN_WORKBENCH_HOST::ShowCheckInspectorPane(int aSourceFilter)
{
    SetCheckInspectorPaneShown(true);
    if (m_checkInspectorPane)
    {
        if (aSourceFilter >= 0)
        {
            m_checkInspectorPane->SetSourceFilterSelection(aSourceFilter);
        }
        else
        {
            m_checkInspectorPane->RefreshFromBoard();
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::ToggleCheckInspectorPane()
{
    if (m_managerFrame)
    {
        m_managerFrame->ToggleCheckInspectorPane();
        SyncToolbarChromeState();
    }
}

void LIXTEEN_WORKBENCH_HOST::SetCheckInspectorPaneShown(bool aShow)
{
    if (m_managerFrame)
    {
        m_managerFrame->SetCheckInspectorPaneShown(aShow);
        SyncToolbarChromeState();
    }
}

bool LIXTEEN_WORKBENCH_HOST::IsCheckInspectorPaneShown() const
{
    return m_managerFrame && m_managerFrame->CheckInspectorPaneShown();
}

void LIXTEEN_WORKBENCH_HOST::NavigateToDiagnostic(const lixteen::workbench::DiagnosticEntry& aEntry)
{
    if (!m_managerFrame)
    {
        return;
    }

    if (aEntry.target.document == lixteen::workbench::DocumentKind::Welcome)
    {
        return;
    }

    const FRAME_T targetFrame = (aEntry.target.document == lixteen::workbench::DocumentKind::Schematic)
                                    ? FRAME_SCH
                                    : FRAME_PCB_EDITOR;

    const bool suppressColdSchRoot =
        (targetFrame == FRAME_SCH && m_managerFrame->Kiway().Player(FRAME_SCH, false) == nullptr);
    {
        const ScopedSuppressRecordOpenSheet suppressRec(m_suppressRecordOpenSheetDepth,
                                                        suppressColdSchRoot);
        if (!openOrEnsurePlayer(targetFrame, true))
        {
            return;
        }
    }

    std::string payload = lixteen::workbench::SerializeFocusTargetPayload(aEntry.target);
    m_managerFrame->Kiway().ExpressMail(targetFrame, MAIL_LIXTEEN_FOCUS_ITEM,
                                         payload, m_managerFrame);
    if (suppressColdSchRoot)
    {
        recordActiveSchematicSheetIfOpen();
    }
}
