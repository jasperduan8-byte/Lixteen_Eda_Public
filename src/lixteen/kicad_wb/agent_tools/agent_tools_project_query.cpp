#include "kicad_wb/agent_tools/agent_tools_handlers.h"

using namespace lixteen::wb::host_detail;

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleComputeHardwareFormula(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    const std::string out = lixteen::ai::ExecuteDesignQueryTool({}, aToolName, aArgsJson);
    return {true, out, "已完成公式计算"};
}

std::atomic<std::uint64_t>& LixteenAgentToolHandlers::DesignEvidenceCacheEpoch()
{
    static std::atomic<std::uint64_t> s_epoch{1};
    return s_epoch;
}

lixteen::ai::DesignEvidenceSnapshot LixteenAgentToolHandlers::CollectDesignEvidenceFastCached(
    LIXTEEN_WORKBENCH_HOST& self,
    bool                    aOpenClosedPcb)
{
    struct FastCache
    {
        const LIXTEEN_WORKBENCH_HOST*      host              = nullptr;
        std::uint64_t                      epoch             = 0;
        std::string                        project_file;
        bool                               sch_open          = false;
        bool                               pcb_open          = false;
        bool                               sch_modified      = false;
        bool                               pcb_modified      = false;
        bool                               has_pcb_extracted = false;
        std::size_t                        diag_total        = 0;
        std::chrono::steady_clock::time_point captured_at{};
        lixteen::ai::DesignEvidenceSnapshot snap;
    };
    static FastCache s_cache;

    if (!self.m_managerFrame || !self.m_managerFrame->IsProjectActive())
    {
        return {};
    }

    const std::string   projFile = SafeUtf8(self.m_managerFrame->GetProjectFileName());
    KIWAY_PLAYER*       schP     = self.LoadedPlayer(FRAME_SCH);
    KIWAY_PLAYER*       pcbP     = self.LoadedPlayer(FRAME_PCB_EDITOR);
    const bool          schOpen  = (schP != nullptr);
    const bool          pcbOpen  = (pcbP != nullptr);
    const bool          schMod   = schP ? schP->IsContentModified() : false;
    const bool          pcbMod   = pcbP ? pcbP->IsContentModified() : false;
    const std::size_t   diagTot  = self.m_messagesBoard.Counts().total;
    const std::uint64_t curEpoch = DesignEvidenceCacheEpoch().load(std::memory_order_relaxed);
    const auto          now      = std::chrono::steady_clock::now();

    if (s_cache.host == &self &&
        s_cache.epoch == curEpoch &&
        s_cache.project_file == projFile &&
        s_cache.sch_open == schOpen &&
        s_cache.pcb_open == pcbOpen &&
        s_cache.sch_modified == schMod &&
        s_cache.pcb_modified == pcbMod &&
        s_cache.diag_total == diagTot &&
        (!aOpenClosedPcb || s_cache.has_pcb_extracted) &&
        (now - s_cache.captured_at) <= std::chrono::seconds(8))
    {
        return s_cache.snap;
    }

    lixteen::ai::DesignEvidenceSnapshot snap;
    const wxFileName projFn(self.m_managerFrame->GetProjectFileName());
    snap.project_name = SafeUtf8(projFn.GetName());

    const int previousTab = self.m_notebook ? self.m_notebook->GetSelection() : wxNOT_FOUND;

    // Fast read-only memory extraction: NEVER trigger slow full ERC/DRC on every query,
    // and only force-open a closed PCB document when a PCB-specific query explicitly requests it.
    if (schOpen || self.openOrEnsurePlayer(FRAME_SCH, false))
    {
        std::string payload = "M3_EXTRACT_EVIDENCE";
        self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                                 payload, self.m_managerFrame);
        lixteen::ai::MergeSchematicEvidenceJson(payload, snap);
    }

    bool extractedPcb = false;
    if (pcbOpen || (aOpenClosedPcb && self.openOrEnsurePlayer(FRAME_PCB_EDITOR, false)))
    {
        std::string payload = "M3_EXTRACT_EVIDENCE";
        self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                                 payload, self.m_managerFrame);
        lixteen::ai::MergePcbEvidenceJson(payload, snap);
        extractedPcb = true;
    }

    if (self.m_notebook && previousTab != wxNOT_FOUND &&
        previousTab < static_cast<int>(self.m_notebook->GetPageCount()) &&
        self.m_notebook->GetSelection() != previousTab)
    {
        self.m_notebook->ChangeSelection(static_cast<size_t>(previousTab));
        self.OnNotebookPageChanged();
    }

    for (const auto& entry : self.m_messagesBoard.Entries())
    {
        if (entry.source == lixteen::workbench::DiagnosticSource::Erc)
        {
            snap.erc_entries.push_back(entry);
        }
        else if (entry.source == lixteen::workbench::DiagnosticSource::Drc)
        {
            snap.drc_entries.push_back(entry);
        }
        else if (entry.source == lixteen::workbench::DiagnosticSource::Import)
        {
            snap.import_entries.push_back(entry);
        }
    }

    KIWAY_PLAYER* schPAfter = self.LoadedPlayer(FRAME_SCH);
    KIWAY_PLAYER* pcbPAfter = self.LoadedPlayer(FRAME_PCB_EDITOR);
    s_cache.host              = &self;
    s_cache.epoch             = curEpoch;
    s_cache.project_file      = projFile;
    s_cache.sch_open          = (schPAfter != nullptr);
    s_cache.pcb_open          = (pcbPAfter != nullptr);
    s_cache.sch_modified      = schPAfter ? schPAfter->IsContentModified() : false;
    s_cache.pcb_modified      = pcbPAfter ? pcbPAfter->IsContentModified() : false;
    s_cache.has_pcb_extracted = extractedPcb;
    s_cache.diag_total        = self.m_messagesBoard.Counts().total;
    s_cache.captured_at       = now;
    s_cache.snap              = snap;
    return snap;
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleDesignQuery(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aArgsJson;
    (void)argsObj;
    if (!self.m_managerFrame || !self.m_managerFrame->IsProjectActive())
    {
        return {false, R"({"ok":false,"error":"当前未打开工程"})", "未打开工程"};
    }
    const bool needClosedPcb = (aToolName == "query_pcb_layout_and_dfm");
    const auto snap          = CollectDesignEvidenceFastCached(self, needClosedPcb);
    const std::string out    = lixteen::ai::ExecuteDesignQueryTool(snap, aToolName, aArgsJson);
    return {true, out, "已查询内存设计数据"};
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleProjectGetState(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (!self.m_managerFrame)
    {
        return {false, R"({"ok":false,"error":"manager frame missing"})", "框架无效"};
    }
    KIWAY_PLAYER* schP = self.LoadedPlayer(FRAME_SCH);
    KIWAY_PLAYER* pcbP = self.LoadedPlayer(FRAME_PCB_EDITOR);
    const auto    ercC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Erc);
    const auto    drcC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Drc);
    const auto    impC = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Import);
    const auto    aiC  = self.m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::AiCheck);
    nlohmann::json state = nlohmann::json::parse(self.buildActiveAgentContextJson(), nullptr, false);
    state["ok"]          = true;
    state["sch_open"]    = (schP != nullptr);
    state["pcb_open"]    = (pcbP != nullptr);
    state["sch_modified"] = schP ? schP->IsContentModified() : false;
    state["pcb_modified"] = pcbP ? pcbP->IsContentModified() : false;
    state["diagnostic_counts"] = {
        {"erc", ercC.total},
        {"drc", drcC.total},
        {"import", impC.total},
        {"ai", aiC.total},
        {"total", self.m_messagesBoard.Counts().total},
    };
    return {true, state.dump(), "已读取工程状态"};
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleProjectCreateOrOpen(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (!self.m_managerFrame)
    {
        return {false, R"({"ok":false,"error":"manager frame missing"})", "框架无效"};
    }
    const std::string action = argsObj.value("action", "");
    const std::string pathU8 = argsObj.value("project_path", "");
    if (pathU8.empty() || (action != "create" && action != "open"))
    {
        return {false, R"({"ok":false,"error":"action 必须是 create 或 open，且 project_path 不能为空"})", "参数无效"};
    }

    const std::filesystem::path projPath(
        std::u8string_view(reinterpret_cast<const char8_t*>(pathU8.data()), pathU8.size()));
    if (IsUncOrDevicePath(projPath))
    {
        return {false, R"({"ok":false,"error":"出于安全策略限制，不允许打开或创建网络共享/设备路径上的工程"})", "路径被拒绝"};
    }
    {
        std::string extLow = PathToUtf8(projPath.extension());
        for (char& ch : extLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (extLow != ".kicad_pro")
        {
            return {false, R"({"ok":false,"error":"project_path 必须以 .kicad_pro 结尾"})", "路径无效"};
        }
    }
    if (action == "open")
    {
        std::error_code preEc;
        if (!std::filesystem::exists(projPath, preEc) || preEc)
        {
            return {false, R"({"ok":false,"error":"指定 .kicad_pro 工程文件不存在"})", "文件不存在"};
        }
    }

    if (action == "open" && self.m_managerFrame->IsProjectActive())
    {
        const std::filesystem::path active(self.m_managerFrame->GetProjectFileName().wc_str());
        std::error_code ec;
        if (std::filesystem::equivalent(projPath, active, ec) && !ec)
            return {true, nlohmann::json({{"ok", true}, {"project_path", pathU8},
                                          {"already_active", true}}).dump(), "工程已打开，保留当前批次"};
    }
    const bool isAutoTestActive = self.isAutoTestModeActive();
    const bool keepWorkspace = argsObj.value("keep_workspace", !isAutoTestActive);

    struct SwitchDepthGuard
    {
        int& depth;
        bool active;
        explicit SwitchDepthGuard(int& d, bool a) : depth(d), active(a)
        {
            if (active)
            {
                ++depth;
            }
        }
        ~SwitchDepthGuard()
        {
            if (active && depth > 0)
            {
                --depth;
            }
        }
    };

    self.m_managerFrame->SuppressOpenSavedWindows();
    self.m_activeAgentBatch.reset();
    self.m_completedAgentBatches.clear();

    if (action == "open" && keepWorkspace && self.m_managerFrame->IsProjectActive())
    {
        const bool switchedOk = self.SwitchToWorkspaceProject(projPath, true);
        self.SyncWorkbenchTitle();
        if (self.m_agentPane)
        {
            self.m_agentPane->RefreshPaneState();
        }
        return {
            switchedOk && self.m_managerFrame->IsProjectActive(),
            nlohmann::json({{"ok", switchedOk && self.m_managerFrame->IsProjectActive()},
                            {"project_path", pathU8}})
                .dump(),
            "已打开工程",
        };
    }

    if (keepWorkspace)
    {
        self.SnapshotActiveWorkspaceProject();
    }

    {
        SwitchDepthGuard switchGuard(self.m_projectSwitchDepth, keepWorkspace);
        if (!keepWorkspace)
        {
            self.m_suppressAutoActivateOnClose = true;
            self.ClearAllParkedHotDocuments();
        }
        if (self.m_managerFrame->IsProjectActive())
        {
            if (PgmOrNull())
            {
                Pgm().CancelPreloadDesignBlockLibraries(true);
                Pgm().GetLibraryManager().AbortAsyncLoads();
            }
            if (!keepWorkspace)
            {
                for (FRAME_T ft : {FRAME_PCB_EDITOR, FRAME_SCH})
                {
                    if (KIWAY_PLAYER* pl = self.m_managerFrame->Kiway().Player(ft, false))
                    {
                        pl->LixteenEnterEmptyStandby();
                    }
                }
            }
            self.m_managerFrame->CloseProject(false);
        }
        self.m_suppressAutoActivateOnClose = false;

        if (!keepWorkspace)
        {
            self.m_workspaceProjects.clear();
            self.m_activeWorkspaceIdx = -1;
        }

        if (action == "create")
        {
            if (projPath.has_parent_path())
            {
                std::error_code ec;
                std::filesystem::create_directories(projPath.parent_path(), ec);
                const std::filesystem::path symTbl = projPath.parent_path() / "sym-lib-table";
                const std::filesystem::path fpTbl  = projPath.parent_path() / "fp-lib-table";
                if (!std::filesystem::exists(symTbl, ec))
                {
                    WriteWholeTextFile(symTbl, "(sym_lib_table\n  (version 7)\n)\n");
                }
                if (!std::filesystem::exists(fpTbl, ec))
                {
                    WriteWholeTextFile(fpTbl, "(fp_lib_table\n  (version 7)\n)\n");
                }
            }
            const wxFileName targetProFn(PathToWx(projPath));
            self.m_managerFrame->CreateNewProject(targetProFn, true);
            self.m_managerFrame->SuppressOpenSavedWindows();
            self.m_managerFrame->LoadProject(targetProFn);
            self.m_managerFrame->SuppressOpenSavedWindows();
            self.m_managerFrame->ReCreateTreePrj();
        }
        else
        {
            std::error_code ec;
            if (!std::filesystem::exists(projPath, ec))
            {
                return {false, R"({"ok":false,"error":"指定 .kicad_pro 工程文件不存在"})", "文件不存在"};
            }
            self.m_managerFrame->LoadProject(wxFileName(PathToWx(projPath)));
        }
    }

    self.SyncWorkbenchTitle();
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }
    return {
        self.m_managerFrame->IsProjectActive(),
        nlohmann::json({{"ok", self.m_managerFrame->IsProjectActive()}, {"project_path", pathU8}}).dump(),
        action == "create" ? "已新建工程" : "已打开工程",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleProjectSaveAll(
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
    bool schSaved = true;
    bool pcbSaved = true;
    if (self.LoadedPlayer(FRAME_SCH))
    {
        lixteen::agent::SchMutationCommand cmd;
        cmd.action = "save";
        std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(cmd);
        self.m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);
        lixteen::agent::EditorMutationReply reply;
        schSaved = lixteen::agent::ParseEditorMutationReplyJson(payload, reply) && reply.ok;
    }
    if (self.LoadedPlayer(FRAME_PCB_EDITOR))
    {
        lixteen::agent::PcbMutationCommand cmd;
        cmd.action = "save";
        std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
        self.m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, self.m_managerFrame);
        lixteen::agent::EditorMutationReply reply;
        pcbSaved = lixteen::agent::ParseEditorMutationReplyJson(payload, reply) && reply.ok;
    }

    // Also commit any staged modified counterpart documents (e.g. parked dirty PCB while viewing Schematic)
    // belonging to the active project so saving the project leaves zero stale staged snapshots on close.
    self.pruneStaleStagedDocs();
    if (!self.m_stagedModifiedDocs.empty())
    {
        const std::string activeProjKey =
            NormalizeWorkspacePathKey(std::filesystem::path(self.m_managerFrame->GetProjectFileName().wc_str()));
        std::vector<LixteenStagedModifiedDoc> remaining;
        remaining.reserve(self.m_stagedModifiedDocs.size());
        for (const auto& st : self.m_stagedModifiedDocs)
        {
            if (!activeProjKey.empty() && NormalizeWorkspacePathKey(st.project_file) == activeProjKey)
            {
                if (self.commitStagedDocToRealPath(st))
                {
                    LixteenClearSessionStageRedirect(PathToWx(st.real_path), true);
                    self.RefreshParkedHotDocAfterDiskCommit(st.project_file, st.frame_type);
                }
                else
                {
                    if (st.frame_type == FRAME_PCB_EDITOR)
                        pcbSaved = false;
                    else
                        schSaved = false;
                    remaining.push_back(st);
                }
            }
            else
            {
                remaining.push_back(st);
            }
        }
        self.m_stagedModifiedDocs = std::move(remaining);
    }

    self.SyncAllPlayerTitles();
    return {
        schSaved && pcbSaved,
        nlohmann::json({{"ok", schSaved && pcbSaved}, {"sch_saved", schSaved}, {"pcb_saved", pcbSaved}}).dump(),
        (schSaved && pcbSaved) ? "工程已保存" : "保存存在失败项",
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleAgentBeginBatch(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (self.m_activeAgentBatch.has_value() &&
        (self.m_activeAgentBatch->sch_commits > 0 || self.m_activeAgentBatch->pcb_commits > 0))
    {
        self.m_completedAgentBatches.push_back(*self.m_activeAgentBatch);
    }
    const std::string label = argsObj.value("label", "Agent 事务");
    self.m_activeAgentBatch      = AgentBatchLedger{label, 0, 0};
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }
    return {true, nlohmann::json({{"ok", true}, {"label", label}}).dump(), "已开启事务: " + label};
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleAgentCommitBatch(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    if (!self.m_activeAgentBatch.has_value())
    {
        return {true, nlohmann::json({{"ok", true}, {"committed", false}, {"undoable_batches", self.GetUndoableAgentBatchCount()}}).dump(), "无活动事务"};
    }
    const AgentBatchLedger committed = *self.m_activeAgentBatch;
    self.m_activeAgentBatch.reset();
    if (committed.sch_commits > 0 || committed.pcb_commits > 0)
    {
        self.m_completedAgentBatches.push_back(committed);
    }
    if (self.m_agentPane)
    {
        self.m_agentPane->RefreshPaneState();
    }
    return {
        true,
        nlohmann::json({
            {"ok", true},
            {"committed", true},
            {"label", committed.label},
            {"sch_commits", committed.sch_commits},
            {"pcb_commits", committed.pcb_commits},
            {"undoable_batches", self.GetUndoableAgentBatchCount()},
        }).dump(),
        "已提交事务: " + committed.label,
    };
}

lixteen::agent::AgentToolResult LixteenAgentToolHandlers::HandleAgentUndoLastCommit(
    LIXTEEN_WORKBENCH_HOST& self,
    std::string_view        aToolName,
    std::string_view        aArgsJson,
    const nlohmann::json&   argsObj)
{
    (void)aToolName;
    (void)aArgsJson;
    (void)argsObj;
    (void)self;
    const std::string target = argsObj.value("target", "last_batch");
    if (target == "last_batch")
    {
        const bool ok = self.UndoLastAgentBatch();
        return {
            ok,
            nlohmann::json({{"ok", ok}, {"target", target}, {"undoable_batches", self.GetUndoableAgentBatchCount()}}).dump(),
            ok ? "已回滚最近 Agent 事务" : "无可撤回的 Agent 事务",
        };
    }

    lixteen::agent::EditorMutationReply schReply;
    lixteen::agent::EditorMutationReply pcbReply;
    bool                                ok = true;
    if (target == "sch" || target == "both")
    {
        ok &= self.undoSchStep(1, &schReply);
    }
    if (target == "pcb" || target == "both")
    {
        ok &= self.undoPcbStep(1, &pcbReply);
    }
    self.RunLiveChecks(true, true, !self.IsAgentPaneShown());
    return {
        ok,
        nlohmann::json({
            {"ok", ok},
            {"target", target},
            {"sch_undone", schReply.undone_steps},
            {"pcb_undone", pcbReply.undone_steps},
        }).dump(),
        ok ? "已执行撤销" : "撤销失败或栈为空",
    };
}

