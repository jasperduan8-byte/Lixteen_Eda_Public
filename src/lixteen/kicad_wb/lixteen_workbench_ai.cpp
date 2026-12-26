#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "lixteen/agent/agent_interaction.h"

#ifndef __WXMSW__
#include <cstdlib>
#include <unistd.h>
#endif

using namespace lixteen::wb::host_detail;

lixteen::ai::AiEndpointConfig LIXTEEN_WORKBENCH_HOST::LoadAiEndpointConfig() const
{
    std::lock_guard<std::mutex> lock(m_aiCfgMutex);
    if (m_cachedAiEndpointCfg.has_value())
    {
        return *m_cachedAiEndpointCfg;
    }
    lixteen::ai::AiEndpointConfig cfg = lixteen::ai::DefaultEndpointPresets().front();
    const std::filesystem::path cfgPath =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_ai_endpoint.json";
    const std::string raw = ReadWholeTextFile(cfgPath);
    if (!raw.empty())
    {
        lixteen::ai::DeserializeEndpointConfigJson(raw, cfg);
    }
    m_cachedAiEndpointCfg = cfg;
    return cfg;
}

bool LIXTEEN_WORKBENCH_HOST::SaveAiEndpointConfig(const lixteen::ai::AiEndpointConfig& aConfig) const
{
    const std::filesystem::path cfgPath =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_ai_endpoint.json";
    {
        std::lock_guard<std::mutex> lock(m_aiCfgMutex);
        m_cachedAiEndpointCfg = aConfig;
        WriteWholeTextFile(cfgPath, lixteen::ai::SerializeEndpointConfigJson(aConfig) + "\n");
    }
    if (m_welcomePanel)
    {
        m_welcomePanel->InvalidateAiCache();
    }
    if (m_agentPane)
    {
        m_agentPane->RefreshPaneState();
    }
    std::error_code ec;
    const bool      ok = std::filesystem::exists(cfgPath, ec);
    if (ok)
    {
        const_cast<LIXTEEN_WORKBENCH_HOST*>(this)->ScheduleDebouncedCloudPush("ai_prefs");
    }
    return ok;
}

void LIXTEEN_WORKBENCH_HOST::OpenAiSettingsDialog(int aInitialPage)
{
    if (!m_managerFrame)
    {
        return;
    }

    const auto cfg = LoadAiEndpointConfig();
    LIXTEEN_AI_SETTINGS_DIALOG dlg(m_managerFrame, cfg, m_uiPrefs.dark_ui, this, aInitialPage);
    const int modalRc = dlg.ShowModal();
    if (m_welcomePanel)
    {
        m_welcomePanel->InvalidateAiCache();
    }
    RefreshWelcomePanel();
    if (m_agentPane)
    {
        m_agentPane->RefreshPaneState();
    }
    if (modalRc != wxID_OK)
    {
        return;
    }

    m_verifiedAgyCliPath.clear();
    m_verifiedCodexCliPath.clear();
    SaveAiEndpointConfig(dlg.GetConfig());
    RefreshWelcomePanel();
    if (dlg.ShouldRunReviewImmediately())
    {
        TriggerAiDesignReview();
    }
}

lixteen::ai::DesignEvidenceSnapshot LIXTEEN_WORKBENCH_HOST::CollectInMemoryDesignEvidence(
    bool aRunErc,
    bool aRunDrc)
{
    lixteen::ai::DesignEvidenceSnapshot snap;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return snap;
    }

    const wxFileName projFn(m_managerFrame->GetProjectFileName());
    snap.project_name = SafeUtf8(projFn.GetName());

    if (aRunErc || aRunDrc)
    {
        RunLiveChecks(aRunErc, aRunDrc, !IsAgentPaneShown());
        InvalidateDesignEvidenceCache();
    }

    const int previousTab = m_notebook ? m_notebook->GetSelection() : wxNOT_FOUND;

    if (openOrEnsurePlayer(FRAME_SCH, false))
    {
        std::string payload = "M3_EXTRACT_EVIDENCE";
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
        lixteen::ai::MergeSchematicEvidenceJson(payload, snap);
    }

    if (openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        std::string payload = "M3_EXTRACT_EVIDENCE";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
        lixteen::ai::MergePcbEvidenceJson(payload, snap);
    }

    if (m_notebook && previousTab != wxNOT_FOUND &&
        previousTab < static_cast<int>(m_notebook->GetPageCount()) &&
        m_notebook->GetSelection() != previousTab)
    {
        m_notebook->ChangeSelection(static_cast<size_t>(previousTab));
        OnNotebookPageChanged();
    }

    for (const auto& entry : m_messagesBoard.Entries())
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

    return snap;
}

void LIXTEEN_WORKBENCH_HOST::CancelAiDesignReview()
{
    m_aiCancelFlag.store(true);
    if (m_managerFrame)
    {
        m_managerFrame->SetStatusText(wxString::FromUTF8("正在取消 AI 审查请求..."), 0);
    }
}

void LIXTEEN_WORKBENCH_HOST::TriggerAiDesignReview(
    std::optional<lixteen::ai::AiReviewScope> aScopeOverride)
{
    if (!m_managerFrame)
    {
        return;
    }

    if (m_aiReviewRunning)
    {
        m_managerFrame->SetStatusText(wxString::FromUTF8("AI 智能审查正在运行中..."), 0);
        return;
    }

    if (!m_managerFrame->IsProjectActive())
    {
        lixteen::workbench::DiagnosticEntry notice;
        notice.source   = lixteen::workbench::DiagnosticSource::AiCheck;
        notice.severity = lixteen::workbench::DiagnosticSeverity::Info;
        notice.code     = "no_project";
        notice.title    = "尚未打开工程";
        notice.detail   = "请先新建、打开或导入工程，然后再执行 AI 智能设计审查。";
        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::AiCheck, {notice});
        ShowCheckInspectorPane(3);
        RefreshDiagnosticViews();
        return;
    }

    const auto cfg   = LoadAiEndpointConfig();
    const auto route = lixteen::ai::ResolveTaskRoutingForPrompt(cfg, "设计审查", true);
    if (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop)
    {
        std::string agyErr;
        if (!EnsureAntigravityCliReady(!isAutoTestModeActive(), &agyErr))
        {
            lixteen::workbench::DiagnosticEntry notice;
            notice.source   = lixteen::workbench::DiagnosticSource::AiCheck;
            notice.severity = lixteen::workbench::DiagnosticSeverity::Warning;
            notice.code     = "ANTIGRAVITY_CLI_UNREADY";
            notice.title    = "Antigravity CLI (agy) 尚未完成安装或登录";
            notice.detail   = !agyErr.empty()
                                  ? agyErr
                                  : "请在「AI 设置 -> Antigravity 套餐」中完成 agy 安装与账号登录后重试。";
            m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::AiCheck, {notice});
            ShowCheckInspectorPane(3);
            RefreshDiagnosticViews();
            return;
        }
    }
    else if (cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
    {
        std::string codexErr;
        if (!EnsureCodexCliReady(!isAutoTestModeActive(), &codexErr))
        {
            lixteen::workbench::DiagnosticEntry notice;
            notice.source   = lixteen::workbench::DiagnosticSource::AiCheck;
            notice.severity = lixteen::workbench::DiagnosticSeverity::Warning;
            notice.code     = "CODEX_CLI_UNREADY";
            notice.title    = "OpenAI Codex CLI (codex) 尚未完成安装或登录";
            notice.detail   = !codexErr.empty()
                                  ? codexErr
                                  : "请在「AI 设置 -> Codex 套餐」中完成 codex 安装与 ChatGPT 账号登录后重试。";
            m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::AiCheck, {notice});
            ShowCheckInspectorPane(3);
            RefreshDiagnosticViews();
            return;
        }
    }

    std::string activeKey;
    if (cfg.provider != lixteen::ai::AiProviderKind::AntigravityDesktop &&
        cfg.provider != lixteen::ai::AiProviderKind::CodexCli)
    {
        const auto keyStatus = lixteen::ai::GetProviderApiKeyStatus(cfg.provider);
        if (keyStatus == lixteen::ai::ModelApiKeyStatus::Disabled)
        {
            m_managerFrame->SetStatusText(
                wxString::FromUTF8("当前服务商 (" + std::string(lixteen::ai::ProviderName(cfg.provider)) +
                                   ") 的 API 密钥已禁用，请在密钥库页启用"), 0);
            OpenAiSettingsDialog(1);
            return;
        }
        (void)lixteen::ai::LoadApiKeyForProvider(cfg.provider, activeKey, true);

        if (activeKey.empty())
        {
            OpenAiSettingsDialog(0);
            return;
        }
    }

    if (m_aiThread.joinable())
    {
        m_aiThread.join();
    }

    const lixteen::ai::AiReviewScope requestedScope =
        aScopeOverride.value_or(m_checkInspectorPane
                                    ? m_checkInspectorPane->SelectedAiReviewScope()
                                    : lixteen::ai::AiReviewScope::AutoStage);
    const bool runErc = (requestedScope != lixteen::ai::AiReviewScope::PcbOnly);
    const bool runDrc = (requestedScope != lixteen::ai::AiReviewScope::SchematicOnly);

    auto snap = CollectInMemoryDesignEvidence(runErc, runDrc);
    const lixteen::ai::AiReviewScope effectiveScope =
        lixteen::ai::ResolveEffectiveReviewScope(requestedScope, snap);
    const wxString bannerText =
        wxString::FromUTF8(std::string(lixteen::ai::ReviewScopeBannerTextZh(effectiveScope)));

    m_aiCancelFlag.store(false);
    m_aiReviewRunning = true;
    if (m_checkInspectorPane)
    {
        m_checkInspectorPane->MarkChecksExecuted();
        m_checkInspectorPane->SetAiReviewRunning(true, bannerText);
    }
    if (m_messagesPane)
    {
        m_messagesPane->SetAiReviewRunning(true);
    }

    const std::string dataDesc =
        (effectiveScope == lixteen::ai::AiReviewScope::SchematicOnly)
            ? "已提取当前原理图设计数据（仅审查原理图）"
        : (effectiveScope == lixteen::ai::AiReviewScope::PcbOnly)
            ? "已提取当前 PCB 设计数据（仅审查 PCB）"
            : "已提取当前原理图与 PCB 设计数据";

    lixteen::workbench::DiagnosticEntry pending;
    pending.source   = lixteen::workbench::DiagnosticSource::AiCheck;
    pending.severity = lixteen::workbench::DiagnosticSeverity::Info;
    pending.code     = "AI_REVIEW_RUNNING";
    pending.title    = bannerText.ToUTF8().data();
    pending.detail   = (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop ||
                        cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
                           ? (dataDesc + "，正通过 " + route.route_summary_zh + " 执行规范检查...")
                           : (dataDesc + "，正在连接 " + route.route_summary_zh + " 执行规范检查...");
    pending.location = cfg.base_url;
    m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::AiCheck, {pending});

    ShowCheckInspectorPane(3);
    RefreshDiagnosticViews();

    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
    m_aiThread = std::thread(
        [this, aliveWeak, cfg, snap = std::move(snap), activeKey = std::move(activeKey),
         effectiveScope]() mutable
        {
            auto progressCb = [this, aliveWeak](int round, std::string_view statusText)
            {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame)
                {
                    return;
                }
                std::string statusCopy(statusText);
                m_managerFrame->CallAfter([this, aliveWeak, round, statusCopy]()
                {
                    const auto lockAlive = aliveWeak.lock();
                    if (!lockAlive || !lockAlive->load() || !m_aiReviewRunning)
                    {
                        return;
                    }
                    lixteen::workbench::DiagnosticEntry step;
                    step.source   = lixteen::workbench::DiagnosticSource::AiCheck;
                    step.severity = lixteen::workbench::DiagnosticSeverity::Info;
                    step.code     = "AI_REVIEW_RUNNING";
                    step.title    = "AI 审查第 " + std::to_string(round) + " 轮进行中";
                    step.detail   = statusCopy;
                    m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::AiCheck, {step});
                    RefreshDiagnosticViews();
                    if (m_managerFrame)
                    {
                        m_managerFrame->SetStatusText(wxString::FromUTF8(statusCopy), 0);
                    }
                });
            };

            lixteen::ai::AiReviewSessionResult sessionResult;
            try
            {
                sessionResult = lixteen::ai::RunAiDesignReviewSession(
                    cfg, snap, activeKey, LixteenLibCurlHttpTransport, &m_aiCancelFlag, progressCb,
                    effectiveScope);
            }
            catch (const std::exception& ex)
            {
                sessionResult.ok            = false;
                sessionResult.error_message = std::string("AI 审查执行异常: ") + ex.what();
            }
            catch (...)
            {
                sessionResult.ok            = false;
                sessionResult.error_message = "AI 审查执行发生未知异常";
            }

            // Scrub key copy in worker thread immediately after HTTP session completes.
            std::fill(activeKey.begin(), activeKey.end(), '\0');
            activeKey.clear();

            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load() || !m_managerFrame)
            {
                return;
            }

            m_managerFrame->CallAfter(
                [this, aliveWeak, sessionResult = std::move(sessionResult)]() mutable
                {
                    const auto lockAlive = aliveWeak.lock();
                    if (!lockAlive || !lockAlive->load() || !m_managerFrame)
                    {
                        return;
                    }

                    m_aiReviewRunning = false;
                    if (m_checkInspectorPane)
                    {
                        m_checkInspectorPane->SetAiReviewRunning(false);
                    }
                    if (m_messagesPane)
                    {
                        m_messagesPane->SetAiReviewRunning(false);
                    }

                    m_lastAiResult    = sessionResult;
                    m_hasLastAiResult = true;

                    if (sessionResult.ok)
                    {
                        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::AiCheck,
                                                      sessionResult.diagnostic_entries);
                        const std::string aiSummary =
                            "问题数: " + std::to_string(sessionResult.findings.size()) +
                            " · 覆盖规范: " + std::to_string(sessionResult.rule_coverage.size()) +
                            " 项 · 工具调用: " + std::to_string(sessionResult.tool_call_count) + " 次";
                        AppendSystemConsoleMessage(
                            sessionResult.findings.empty()
                                ? lixteen::workbench::DiagnosticSeverity::Info
                                : lixteen::workbench::DiagnosticSeverity::Warning,
                            "ai_review_summary",
                            "AI 设计规范审查完成",
                            aiSummary);
                        m_managerFrame->SetStatusText(
                            wxString::FromUTF8(
                                "AI 审查完成 — 问题数: " +
                                std::to_string(sessionResult.findings.size()) +
                                " | 覆盖规范: " +
                                std::to_string(sessionResult.rule_coverage.size()) +
                                " 项 | 工具调用: " +
                                std::to_string(sessionResult.tool_call_count) + " 次"),
                            0);
                    }
                    else
                    {
                        lixteen::workbench::DiagnosticEntry errEntry;
                        errEntry.source   = lixteen::workbench::DiagnosticSource::AiCheck;
                        errEntry.severity = sessionResult.cancelled
                                                ? lixteen::workbench::DiagnosticSeverity::Info
                                                : lixteen::workbench::DiagnosticSeverity::Error;
                        errEntry.code     = sessionResult.cancelled ? "AI_CANCELLED" : "AI_ERROR";
                        errEntry.title    = sessionResult.cancelled ? "AI 审查已取消" : "AI 审查未能完成";
                        errEntry.detail   = sessionResult.error_message;
                        m_messagesBoard.ReplaceSource(lixteen::workbench::DiagnosticSource::AiCheck,
                                                      {errEntry});
                        AppendSystemConsoleMessage(
                            errEntry.severity,
                            "ai_review_summary",
                            errEntry.title,
                            errEntry.detail);
                        m_managerFrame->SetStatusText(
                            wxString::FromUTF8(sessionResult.error_message), 0);
                    }

                    ShowCheckInspectorPane(3);
                    RefreshDiagnosticViews();
                    RefreshWelcomePanel();
                });
        });
}

bool LIXTEEN_WORKBENCH_HOST::ExportDiagnosticsReportToFile(const std::filesystem::path& aOutputPath)
{
    std::string projName;
    if (m_managerFrame && m_managerFrame->IsProjectActive())
    {
        const wxFileName projFn(m_managerFrame->GetProjectFileName());
        if (projFn.IsOk())
        {
            projName = SafeUtf8(projFn.GetName());
        }
    }

    std::string ext;
    if (aOutputPath.has_extension())
    {
        ext = PathToUtf8(aOutputPath.extension());
        for (char& ch : ext)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
    }

    const lixteen::ai::AiReviewSessionResult* aiPtr = m_hasLastAiResult ? &m_lastAiResult : nullptr;
    const std::string content =
        (ext == ".json")
            ? lixteen::ai::FormatDiagnosticsAndAiReportJson(projName, m_messagesBoard, aiPtr)
            : lixteen::ai::FormatDiagnosticsAndAiReportMarkdown(projName, m_messagesBoard, aiPtr);

    std::error_code ec;
    if (aOutputPath.has_parent_path())
    {
        std::filesystem::create_directories(aOutputPath.parent_path(), ec);
    }
    WriteWholeTextFile(aOutputPath, content);
    return std::filesystem::exists(aOutputPath, ec) && std::filesystem::file_size(aOutputPath, ec) > 0;
}

void LIXTEEN_WORKBENCH_HOST::PromptExportDiagnosticsReport()
{
    if (!m_managerFrame)
    {
        return;
    }

    wxString defaultDir  = wxEmptyString;
    wxString defaultFile = wxString::FromUTF8("lixteen_design_report.md");
    if (m_managerFrame->IsProjectActive())
    {
        const wxFileName fn(m_managerFrame->GetProjectFileName());
        defaultDir  = fn.GetPath();
        defaultFile = fn.GetName() + wxString::FromUTF8("_report.md");
    }

    wxFileDialog dlg(
        m_managerFrame,
        wxString::FromUTF8("导出设计诊断与 AI 审查报告"),
        defaultDir,
        defaultFile,
        wxString::FromUTF8("Markdown 报告 (*.md)|*.md|JSON 结构化报告 (*.json)|*.json"),
        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK)
    {
        return;
    }

    std::filesystem::path outPath(dlg.GetPath().wc_str());
    if (!outPath.has_extension())
    {
        outPath += (dlg.GetFilterIndex() == 1) ? L".json" : L".md";
    }

    if (ExportDiagnosticsReportToFile(outPath))
    {
        m_managerFrame->SetStatusText(
            wxString::FromUTF8("已导出设计诊断与 AI 审查报告: ") + PathToWx(outPath), 0);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("写入报告文件失败，请检查目标目录写入权限。"),
                     wxString::FromUTF8("ViaLeap"),
                     wxOK | wxICON_ERROR, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::ToggleAgentPane()
{
    SetAgentPaneShown(!IsAgentPaneShown());
}

void LIXTEEN_WORKBENCH_HOST::SetExternalMcpEnabled(bool aEnabled)
{
    m_externalMcpEnabled = aEnabled;
    auto cfg = LoadAiEndpointConfig();
    cfg.enable_external_mcp = aEnabled;
    SaveAiEndpointConfig(cfg);

    if (aEnabled)
    {
        startMcpPipeServer();
    }
    else
    {
        stopMcpPipeServer();
    }

    if (m_agentPane)
    {
        m_agentPane->RefreshPaneState();
    }
}

void LIXTEEN_WORKBENCH_HOST::CopyMcpClientConfigToClipboard()
{
    if (!m_externalMcpEnabled)
    {
        SetExternalMcpEnabled(true);
    }
    else if (!m_mcpIpcServer.IsRunning())
    {
        startMcpPipeServer();
    }
    const std::string cfgJson =
        lixteen::agent::BuildMcpClientConfigJson(FindMcpServerExePath(), m_mcpSessionFilePath);
    if (wxTheClipboard && wxTheClipboard->Open())
    {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(cfgJson)));
        wxTheClipboard->Close();
        if (m_managerFrame)
        {
            m_managerFrame->SetStatusText(
                wxString::FromUTF8("已将 MCP 客户端配置 JSON 复制到剪贴板"), 0);
        }
    }
    if (m_agentPane)
    {
        m_agentPane->AppendSystemLine("MCP 配置示例已复制到剪贴板：\n" + cfgJson);
    }
}

namespace
{

std::filesystem::path ResolveWindowsUserHomeDir()
{
#ifdef _WIN32
    if (const wchar_t* up = _wgetenv(L"USERPROFILE"); up && *up)
    {
        return std::filesystem::path(up);
    }
    if (const wchar_t* hd = _wgetenv(L"HOMEDRIVE"))
    {
        const wchar_t* hp = _wgetenv(L"HOMEPATH");
        return std::filesystem::path(std::wstring(hd) + (hp ? hp : L""));
    }
#else
    if (const char* home = std::getenv("HOME"); home && *home)
    {
        return std::filesystem::path(home);
    }
#endif
    return {};
}

template <typename InstallFn, typename AuthCheckFn, typename InteractiveLoginFn>
bool EnsureSubscriptionCliReadyCommon(
    bool                                    aInteractivePrompts,
    std::string*                            aOutErr,
    wxWindow*                               aParentFrame,
    bool&                                   aCliEnsureBusy,
    std::shared_ptr<std::atomic<bool>>      aAliveFlag,
    LIXTEEN_AGENT_PANE*                     aAgentPane,
    const std::function<void()>&            aEnsureMcpActive,
    const std::function<void(int)>&         aOpenSettingsDialog,
    const std::function<void()>&            aSaveCliExeInCfg,
    std::string&                            aCliPathInOut,
    const char*                             aDisplayName,
    const char*                             aExeFileName,
    const char*                             aLoginCmdName,
    const char*                             aAccountProviderLabel,
    const char*                             aInstallExplainSuffix,
    int                                     aLoginTimeoutMs,
    InstallFn&&                             aInstallFn,
    AuthCheckFn&&                           aAuthCheckFn,
    InteractiveLoginFn&&                    aInteractiveLoginFn,
    const std::function<bool(std::string*)>& aSyncMcpFn)
{
    if (aOutErr)
    {
        aOutErr->clear();
    }
    if (!aParentFrame)
    {
        return false;
    }
    if (aCliEnsureBusy)
    {
        if (aOutErr)
        {
            *aOutErr = "当前已有 CLI 安装或登录流程正在执行，请稍候或前往「AI 设置」查看进度。";
        }
        return false;
    }
    struct BusyGuard
    {
        bool& busy;
        ~BusyGuard() { busy = false; }
    } busyGuard{aCliEnsureBusy};
    aCliEnsureBusy = true;

    if (aCliPathInOut.empty())
    {
        if (!aInteractivePrompts)
        {
            if (aOutErr)
            {
                *aOutErr = std::string("未检测到 ") + aDisplayName + " (" + aExeFileName + ")。";
            }
            return false;
        }
        const wxString askInstall = wxString::FromUTF8(
            std::string("当前已选择关联本机 ") + aDisplayName + " 客户端，但尚未检测到 " +
            aExeFileName + "。\n\n点击「确定」将从官方源自动下载并安装（" +
            aInstallExplainSuffix + "）；\n点击「取消」可在设置页查看状态或切换其他模型接口。");
        if (!IsOK(aParentFrame, askInstall))
        {
            aOpenSettingsDialog(0);
            if (aOutErr) *aOutErr = std::string("已取消安装 ") + aDisplayName + "。";
            return false;
        }
        if (aAgentPane)
        {
            aAgentPane->AppendSystemLine(
                std::string("正在启动 8 线程断点续传部署官方 ") + aDisplayName + " (" + aExeFileName + ")...");
        }
        struct EnsureProgState
        {
            std::mutex               mtx;
            std::vector<std::string> pendingLines;
            std::string              lastPhase;
            int                      lastMilestonePct = -1;
            std::atomic<bool>        flushQueued{false};
            std::atomic<bool>        done{false};
        };
        auto        progState = std::make_shared<EnsureProgState>();
        bool        instOk    = false;
        std::string instLog;
        std::string instErr;
        auto        waitLoop = std::make_shared<wxEventLoop>();
        std::thread instThread([&]() {
            instOk = aInstallFn(
                &aCliPathInOut,
                &instLog,
                &instErr,
                [aAgentPane, aAliveFlag, progState](
                    std::string_view phase, std::uint64_t doneBytes, std::uint64_t totalBytes,
                    const std::string& statusText) {
                    bool shouldQueue = false;
                    {
                        std::lock_guard<std::mutex> lk(progState->mtx);
                        if (phase == "downloading" && totalBytes > 0)
                        {
                            const int pct10 = static_cast<int>((doneBytes * 10ULL) / totalBytes);
                            if (pct10 > progState->lastMilestonePct && !statusText.empty())
                            {
                                progState->lastMilestonePct = pct10;
                                progState->pendingLines.push_back(statusText);
                                shouldQueue = true;
                            }
                        }
                        else if (phase != progState->lastPhase && !statusText.empty())
                        {
                            progState->lastPhase = std::string(phase);
                            progState->pendingLines.push_back(statusText);
                            shouldQueue = true;
                        }
                    }
                    if (shouldQueue && wxTheApp && aAliveFlag &&
                        aAliveFlag->load(std::memory_order_acquire) &&
                        !progState->flushQueued.exchange(true, std::memory_order_acq_rel))
                    {
                        wxTheApp->CallAfter([aAgentPane, aAliveFlag, progState]() {
                            progState->flushQueued.store(false, std::memory_order_release);
                            if (!aAliveFlag || !aAliveFlag->load(std::memory_order_acquire) || !aAgentPane)
                            {
                                return;
                            }
                            std::vector<std::string> flushLines;
                            {
                                std::lock_guard<std::mutex> lk(progState->mtx);
                                flushLines.swap(progState->pendingLines);
                            }
                            for (const auto& ln : flushLines)
                            {
                                aAgentPane->AppendSystemLine(ln);
                            }
                        });
                    }
                });
            progState->done.store(true, std::memory_order_release);
            if (wxTheApp)
            {
                wxTheApp->CallAfter([waitLoop]() {
                    if (waitLoop->IsRunning())
                    {
                        waitLoop->ScheduleExit(0);
                    }
                });
            }
        });
        if (!progState->done.load(std::memory_order_acquire))
        {
            waitLoop->Run();
        }
        instThread.join();
        if (aAgentPane)
        {
            std::lock_guard<std::mutex> lk(progState->mtx);
            for (const auto& ln : progState->pendingLines)
            {
                aAgentPane->AppendSystemLine(ln);
            }
        }
        if (!instOk || aCliPathInOut.empty())
        {
            if (aOutErr) *aOutErr = !instErr.empty() ? instErr : (std::string("自动安装 ") + aDisplayName + " 失败。");
            if (aAgentPane)
            {
                aAgentPane->AppendSystemLine(
                    std::string("安装 ") + aDisplayName + " 失败：" + (aOutErr ? *aOutErr : instErr));
            }
            aOpenSettingsDialog(0);
            return false;
        }
        aSaveCliExeInCfg();
        if (aAgentPane)
        {
            aAgentPane->AppendSystemLine(std::string(aDisplayName) + " 部署成功：" + aCliPathInOut);
        }
    }

    const auto auth = aAuthCheckFn(aCliPathInOut, 10000);
    if (!auth.authenticated)
    {
        if (!aInteractivePrompts)
        {
            if (aOutErr)
            {
                *aOutErr = !auth.error_message.empty()
                               ? auth.error_message
                               : (std::string(aDisplayName) + " 尚未登录账号。");
            }
            return false;
        }
        const wxString askLogin = wxString::FromUTF8(
            std::string("已检测到 ") + aDisplayName + " (" + aCliPathInOut +
            ")，但当前尚未登录" + aAccountProviderLabel +
            "账号或登录态已失效。\n\n点击「确定」将运行 " + aLoginCmdName +
            " 完成一次账号授权；点击「取消」打开设置页调整。");
        if (!IsOK(aParentFrame, askLogin))
        {
            aOpenSettingsDialog(0);
            if (aOutErr) *aOutErr = std::string("尚未完成 ") + aAccountProviderLabel + " 账号登录。";
            return false;
        }
        if (aAgentPane)
        {
            aAgentPane->AppendSystemLine(
                std::string("正在启动 ") + aLoginCmdName + " 进行账号授权，请在弹出终端/浏览器中完成登录...");
        }
        std::atomic<bool> loginDone{false};
        bool              loginOk = false;
        std::string       loginStatus;
        std::string       loginErr;
        auto              waitLoop = std::make_shared<wxEventLoop>();
        std::thread       loginThread([&]() {
            loginOk = aInteractiveLoginFn(aCliPathInOut, &loginStatus, &loginErr, aLoginTimeoutMs);
            loginDone.store(true, std::memory_order_release);
            if (wxTheApp)
            {
                wxTheApp->CallAfter([waitLoop]() {
                    if (waitLoop->IsRunning())
                    {
                        waitLoop->ScheduleExit(0);
                    }
                });
            }
        });
        if (!loginDone.load(std::memory_order_acquire))
        {
            waitLoop->Run();
        }
        loginThread.join();
        if (!loginOk)
        {
            if (aOutErr)
            {
                *aOutErr = !loginErr.empty() ? loginErr : (std::string(aDisplayName) + " 账号登录未完成。");
            }
            if (aAgentPane)
            {
                aAgentPane->AppendSystemLine(
                    std::string(aDisplayName) + " 登录未完成：" + (aOutErr ? *aOutErr : loginErr));
            }
            return false;
        }
        if (aAgentPane)
        {
            aAgentPane->AppendSystemLine(std::string(aDisplayName) + " 账号授权已就绪：" + loginStatus);
        }
    }

    aEnsureMcpActive();
    (void)aSyncMcpFn(nullptr);
    return true;
}

}  // namespace

bool LIXTEEN_WORKBENCH_HOST::BindAntigravityGlobalMcpConfig()
{
    if (!m_managerFrame)
    {
        return false;
    }

    if (!m_externalMcpEnabled)
    {
        SetExternalMcpEnabled(true);
    }
    else if (!m_mcpIpcServer.IsRunning())
    {
        startMcpPipeServer();
    }

    const std::filesystem::path homeDir = ResolveWindowsUserHomeDir();

    if (homeDir.empty())
    {
        DisplayErrorMessage(m_managerFrame, wxString::FromUTF8("无法定位当前用户主目录 (USERPROFILE)。"));
        return false;
    }

    const std::filesystem::path cfgRoot = homeDir / ".gemini" / "config";
    const std::filesystem::path cfgPath = cfgRoot / "mcp_config.json";
    const std::filesystem::path mcpExe  = FindMcpServerExePath();
    const wxString promptMsg = wxString::FromUTF8(
        "将在保留现有其他 MCP 服务的基础上，把 ViaLeap 插件规则与 MCP 服务安装到：\n\n" +
        PathToUtf8(cfgRoot / "plugins" / "lixteen-eda") + "\n" +
        PathToUtf8(cfgPath) +
        "\n\n绑定工具路径：\n" + PathToUtf8(mcpExe) +
        "\n\n配置后无论是右侧栏 agy CLI 还是外部 Antigravity 桌面端均可直接识别并操控 ViaLeap 工程，是否继续？");

    if (!IsOK(m_managerFrame, promptMsg))
    {
        return false;
    }

    std::string errMsg;
    if (!lixteen::agent::InstallOrUpdateAntigravityLixteenPlugin(
            cfgRoot, mcpExe, errMsg, m_mcpSessionFilePath))
    {
        DisplayErrorMessage(m_managerFrame, wxString::FromUTF8(
            errMsg.empty() ? "写入 Antigravity 全局插件与 MCP 配置失败。" : errMsg));
        return false;
    }

    if (m_agentPane)
    {
        m_agentPane->AppendSystemLine(
            "已绑定 ViaLeap 全局插件规则与 MCP 配置到：" + PathToUtf8(cfgRoot));
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SyncAntigravityPluginAndMcpSilent(std::string* aOutDiag)
{
    if (aOutDiag)
    {
        aOutDiag->clear();
    }
    if (!m_managerFrame || isAutoTestModeActive())
    {
        return false;
    }
    if (!m_externalMcpEnabled)
    {
        SetExternalMcpEnabled(true);
    }
    else if (!m_mcpIpcServer.IsRunning())
    {
        startMcpPipeServer();
    }

    const std::filesystem::path homeDir = ResolveWindowsUserHomeDir();
    const std::filesystem::path mcpExe = FindMcpServerExePath();
    bool okAll = true;
    std::string errMsg;
    if (!homeDir.empty())
    {
        const std::filesystem::path cfgRoot = homeDir / ".gemini" / "config";
        const std::filesystem::path cliRoot = homeDir / ".gemini" / "antigravity-cli";
        std::error_code agyEc;
        // On silent startup sync, update whenever Antigravity config or CLI is present on this machine.
        const bool hasAgyPresence =
            (std::filesystem::exists(cfgRoot, agyEc) && !agyEc) ||
            (std::filesystem::exists(cliRoot, agyEc) && !agyEc) ||
            !lixteen::ai::FindAntigravityCliExePath().empty();
        if (hasAgyPresence)
        {
            if (!lixteen::agent::InstallOrUpdateAntigravityLixteenPlugin(
                    cfgRoot, mcpExe, errMsg, m_mcpSessionFilePath))
            {
                okAll = false;
                if (aOutDiag) *aOutDiag = errMsg;
            }
        }
    }
    if (m_managerFrame->IsProjectActive())
    {
        const std::filesystem::path projDir = PathFromUtf8(SafeUtf8(m_managerFrame->Prj().GetProjectPath()));
        const std::filesystem::path wsCfg = projDir / ".agents" / "mcp_config.json";
        std::error_code cfgEc;
        // Only refresh an existing workspace config; never silently plant .agents/ into user git repos.
        if (!projDir.empty() && std::filesystem::exists(wsCfg, cfgEc) && !cfgEc)
        {
            std::string wsErr;
            (void)lixteen::agent::MergeLixteenIntoAntigravityMcpConfigFile(
                wsCfg, mcpExe, wsErr, m_mcpSessionFilePath);
        }
    }
    return okAll;
}

bool LIXTEEN_WORKBENCH_HOST::EnsureAntigravityCliReady(bool aInteractivePrompts, std::string* aOutErr)
{
    auto cfg     = LoadAiEndpointConfig();
    std::string cliPath = lixteen::ai::FindAntigravityCliExePath(cfg.antigravity_cli_exe);
    return EnsureSubscriptionCliReadyCommon(
        aInteractivePrompts,
        aOutErr,
        m_managerFrame,
        m_cliEnsureBusy,
        m_aliveFlag,
        m_agentPane,
        [this]() {
            if (!m_externalMcpEnabled) SetExternalMcpEnabled(true);
            else if (!m_mcpIpcServer.IsRunning()) startMcpPipeServer();
        },
        [this](int p) {
            if (!m_appClosing && !Pgm().m_Quitting && m_managerFrame && !m_managerFrame->IsBeingDeleted())
                OpenAiSettingsDialog(p);
        },
        [this, &cfg, &cliPath]() {
            cfg.antigravity_cli_exe = cliPath;
            SaveAiEndpointConfig(cfg);
        },
        cliPath,
        "Antigravity CLI",
#ifdef _WIN32
        "agy.exe",
#else
        "agy",
#endif
        "agy login",
        "Google Antigravity ",
        "支持断点续传，无需管理员权限",
        120000,
        [](std::string* outCli, std::string* outLog, std::string* outErr, const auto& progFn) {
            lixteen::ai::AntigravityCliInstallOptions opts;
            return lixteen::ai::InstallAntigravityCliWithProgress(
                opts, outCli, outLog, outErr, nullptr,
                [&progFn](const lixteen::ai::AntigravityCliInstallProgress& p) {
                    progFn(p.phase, p.downloaded_bytes, p.total_bytes, p.status_text);
                });
        },
        [](std::string_view p, int ms) { return lixteen::ai::CheckAntigravityCliAuthStatus(p, ms); },
        [](std::string_view p, std::string* st, std::string* er, int ms) {
            return lixteen::ai::RunAntigravityCliInteractiveLogin(p, st, er, ms);
        },
        [this](std::string* diag) { return SyncAntigravityPluginAndMcpSilent(diag); });
}

bool LIXTEEN_WORKBENCH_HOST::BindCodexGlobalMcpConfig()
{
    if (!m_managerFrame)
    {
        return false;
    }

    if (!m_externalMcpEnabled)
    {
        SetExternalMcpEnabled(true);
    }
    else if (!m_mcpIpcServer.IsRunning())
    {
        startMcpPipeServer();
    }

    std::filesystem::path codexHome;
#ifdef _WIN32
    if (const wchar_t* ch = _wgetenv(L"CODEX_HOME"); ch && *ch)
    {
        codexHome = std::filesystem::path(ch);
    }
#else
    if (const char* ch = std::getenv("CODEX_HOME"); ch && *ch)
    {
        codexHome = std::filesystem::path(ch);
    }
#endif
    else if (const auto home = ResolveWindowsUserHomeDir(); !home.empty())
    {
        codexHome = home / ".codex";
    }
    if (codexHome.empty())
    {
        DisplayErrorMessage(m_managerFrame, wxString::FromUTF8("无法定位当前用户 Codex 配置目录 (~/.codex)。"));
        return false;
    }

    const std::filesystem::path mcpExe = FindMcpServerExePath();
    std::string                 errMsg;
    if (!lixteen::agent::InstallOrUpdateCodexLixteenConfig(
            codexHome, mcpExe, errMsg, m_mcpSessionFilePath))
    {
        DisplayErrorMessage(m_managerFrame, wxString::FromUTF8(
            errMsg.empty() ? "写入 Codex config.toml / AGENTS.md 失败。" : errMsg));
        return false;
    }

    if (m_agentPane)
    {
        m_agentPane->AppendSystemLine(
            "已同步 ViaLeap MCP 服务与操作规范到 Codex：" + PathToUtf8(codexHome / "config.toml"));
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SyncCodexMcpConfigSilent(std::string* aOutDiag)
{
    if (aOutDiag)
    {
        aOutDiag->clear();
    }
    if (!m_managerFrame || isAutoTestModeActive())
    {
        return false;
    }
    if (!m_externalMcpEnabled)
    {
        SetExternalMcpEnabled(true);
    }
    else if (!m_mcpIpcServer.IsRunning())
    {
        startMcpPipeServer();
    }

    std::filesystem::path codexHome;
#ifdef _WIN32
    if (const wchar_t* ch = _wgetenv(L"CODEX_HOME"); ch && *ch)
    {
        codexHome = std::filesystem::path(ch);
    }
#else
    if (const char* ch = std::getenv("CODEX_HOME"); ch && *ch)
    {
        codexHome = std::filesystem::path(ch);
    }
#endif
    else if (const auto home = ResolveWindowsUserHomeDir(); !home.empty())
    {
        codexHome = home / ".codex";
    }
    if (codexHome.empty())
    {
        return false;
    }

    std::error_code cxEc;
    // On silent startup sync, only update an already-present Codex config home.
    if (!std::filesystem::exists(codexHome, cxEc) || cxEc)
    {
        return true;
    }

    const std::filesystem::path mcpExe = FindMcpServerExePath();
    std::string                 errMsg;
    if (!lixteen::agent::InstallOrUpdateCodexLixteenConfig(
            codexHome, mcpExe, errMsg, m_mcpSessionFilePath))
    {
        if (aOutDiag) *aOutDiag = errMsg;
        return false;
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::EnsureCodexCliReady(bool aInteractivePrompts, std::string* aOutErr)
{
    auto        cfg     = LoadAiEndpointConfig();
    std::string cliPath = lixteen::ai::FindCodexCliExePath(cfg.codex_cli_exe);
    return EnsureSubscriptionCliReadyCommon(
        aInteractivePrompts,
        aOutErr,
        m_managerFrame,
        m_cliEnsureBusy,
        m_aliveFlag,
        m_agentPane,
        [this]() {
            if (!m_externalMcpEnabled) SetExternalMcpEnabled(true);
            else if (!m_mcpIpcServer.IsRunning()) startMcpPipeServer();
        },
        [this](int p) {
            if (!m_appClosing && !Pgm().m_Quitting && m_managerFrame && !m_managerFrame->IsBeingDeleted())
                OpenAiSettingsDialog(p);
        },
        [this, &cfg, &cliPath]() {
            cfg.codex_cli_exe = cliPath;
            SaveAiEndpointConfig(cfg);
        },
        cliPath,
        "OpenAI Codex CLI",
#ifdef _WIN32
        "codex.exe",
#else
        "codex",
#endif
        "codex login",
        "ChatGPT Plus/Pro/Team ",
        "支持断点续传与 SHA-256 校验",
        180000,
        [](std::string* outCli, std::string* outLog, std::string* outErr, const auto& progFn) {
            lixteen::ai::CodexCliInstallOptions opts;
            return lixteen::ai::InstallCodexCliWithProgress(
                opts, outCli, outLog, outErr, nullptr,
                [&progFn](const lixteen::ai::CodexCliInstallProgress& p) {
                    progFn(p.phase, p.downloaded_bytes, p.total_bytes, p.status_text);
                });
        },
        [](std::string_view p, int ms) { return lixteen::ai::CheckCodexCliAuthStatus(p, ms); },
        [](std::string_view p, std::string* st, std::string* er, int ms) {
            return lixteen::ai::RunCodexCliInteractiveLogin(p, st, er, ms);
        },
        [this](std::string* diag) { return SyncCodexMcpConfigSilent(diag); });
}

bool LIXTEEN_WORKBENCH_HOST::BindAntigravityWorkspaceMcpConfig()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        if (m_agentPane)
        {
            m_agentPane->AppendSystemLine("当前未打开工程，请先打开或新建一个工程后再写入工程级 .agents/mcp_config.json。");
        }
        return false;
    }

    if (!m_externalMcpEnabled)
    {
        SetExternalMcpEnabled(true);
    }
    else if (!m_mcpIpcServer.IsRunning())
    {
        startMcpPipeServer();
    }

    const std::filesystem::path projDir = PathFromUtf8(SafeUtf8(m_managerFrame->Prj().GetProjectPath()));
    const std::filesystem::path cfgPath = projDir / ".agents" / "mcp_config.json";
    const std::filesystem::path mcpExe  = FindMcpServerExePath();

    std::string errMsg;
    if (!lixteen::agent::MergeLixteenIntoAntigravityMcpConfigFile(
            cfgPath, mcpExe, errMsg, m_mcpSessionFilePath))
    {
        if (m_agentPane)
        {
            m_agentPane->AppendSystemLine("写入工程 Antigravity MCP 配置失败：" + errMsg);
        }
        return false;
    }

    if (m_agentPane)
    {
        m_agentPane->AppendSystemLine(
            "已写入当前工程 Antigravity MCP 配置：" + PathToUtf8(cfgPath));
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::LaunchAndLinkAntigravityDesktop(
    const std::string& aOptionalPromptToCopy,
    bool aOpenSettingsOnMissing)
{
    if (!m_managerFrame)
    {
        return false;
    }

    auto              cfg     = LoadAiEndpointConfig();
    const std::string exePath = lixteen::ai::FindAntigravityDesktopExePath(cfg.antigravity_desktop_exe);
    if (exePath.empty())
    {
        if (m_agentPane)
        {
#ifdef _WIN32
            m_agentPane->AppendSystemLine(
                "未在本机检测到 Antigravity 桌面端程序 (Antigravity.exe)。"
                "请在打开的设置中手动浏览选择 Antigravity.exe 路径，或切换至「原生 API 直连」。");
#elif defined(__APPLE__)
            m_agentPane->AppendSystemLine(
                "未在本机检测到 Antigravity 桌面端程序 (Antigravity.app)。"
                "请在打开的设置中手动浏览选择 /Applications/Antigravity.app，或切换至「原生 API 直连」。");
#else
            m_agentPane->AppendSystemLine(
                "未在本机检测到 Antigravity 桌面端程序。"
                "请在打开的设置中手动浏览选择程序路径，或切换至「原生 API 直连」。");
#endif
        }
        m_managerFrame->SetStatusText(wxString::FromUTF8("未检测到 Antigravity 桌面端程序"), 0);
        if (aOpenSettingsOnMissing)
        {
            OpenAiSettingsDialog(0);
        }
        return false;
    }

    if (cfg.antigravity_desktop_exe != exePath)
    {
        cfg.antigravity_desktop_exe = exePath;
        SaveAiEndpointConfig(cfg);
    }

    if (!m_externalMcpEnabled)
    {
        SetExternalMcpEnabled(true);
    }
    else if (!m_mcpIpcServer.IsRunning())
    {
        startMcpPipeServer();
    }

    const std::filesystem::path mcpExe = FindMcpServerExePath();
    std::string                 syncedTargets;

    const std::filesystem::path homeDir = ResolveWindowsUserHomeDir();
    if (!homeDir.empty())
    {
        const std::filesystem::path globalCfgRoot = homeDir / ".gemini" / "config";
        std::string                 gErr;
        if (lixteen::agent::InstallOrUpdateAntigravityLixteenPlugin(
                globalCfgRoot, mcpExe, gErr, m_mcpSessionFilePath))
        {
            syncedTargets += PathToUtf8(globalCfgRoot / "mcp_config.json");
        }
    }

    std::filesystem::path projDir;
    if (m_managerFrame->IsProjectActive())
    {
        projDir = std::filesystem::path(m_managerFrame->Prj().GetProjectPath().wc_str());
        if (!projDir.empty())
        {
            const std::filesystem::path wsCfg = projDir / ".agents" / "mcp_config.json";
            std::string                 wErr;
            if (lixteen::agent::MergeLixteenIntoAntigravityMcpConfigFile(
                    wsCfg, mcpExe, wErr, m_mcpSessionFilePath))
            {
                if (!syncedTargets.empty())
                {
                    syncedTargets += " 及 ";
                }
                syncedTargets += PathToUtf8(wsCfg);
            }
        }
    }

    bool copiedPrompt = false;
    if (!aOptionalPromptToCopy.empty() && wxTheClipboard && wxTheClipboard->Open())
    {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(aOptionalPromptToCopy)));
        wxTheClipboard->Close();
        copiedPrompt = true;
    }

    std::string launchErr;
    const bool  launched = lixteen::ai::LaunchOrFocusAntigravityDesktop(exePath, projDir, &launchErr);
    if (!launched)
    {
        if (m_agentPane)
        {
            m_agentPane->AppendSystemLine("唤起 Antigravity 桌面端失败：" + launchErr);
        }
        m_managerFrame->SetStatusText(wxString::FromUTF8(launchErr), 0);
        return false;
    }

    std::string note = "已同步本地连接配置（" +
                       (syncedTargets.empty() ? std::string("Antigravity") : syncedTargets) +
                       "），正在打开本机 Antigravity 客户端。";
    if (copiedPrompt)
    {
        note += "\n当前设计需求已复制到剪贴板，可在客户端中直接粘贴继续操作。";
    }
    if (m_agentPane)
    {
        m_agentPane->AppendSystemLine(note);
        m_agentPane->RefreshPaneState();
    }
    m_managerFrame->SetStatusText(
        wxString::FromUTF8("已连接并打开本机 Antigravity 客户端"), 0);
    return true;
}

void LIXTEEN_WORKBENCH_HOST::registerAgentToolsAndStartMcp()
{
    m_agentRegistry = lixteen::agent::AgentToolRegistry();
    lixteen::agent::RegisterCanonicalM51Tools(
        m_agentRegistry,
        [this](std::string_view toolName, std::string_view argsJson)
        {
            return dispatchAgentToolThreadSafe(toolName, argsJson);
        });

    m_externalMcpEnabled = LoadAiEndpointConfig().enable_external_mcp;
    if (m_externalMcpEnabled)
    {
        startMcpPipeServer();
    }
}

void LIXTEEN_WORKBENCH_HOST::startMcpPipeServer()
{
    if (m_mcpIpcServer.IsRunning())
    {
        return;
    }

    const unsigned long pid =
#ifdef __WXMSW__
        ::GetCurrentProcessId();
#else
        static_cast<unsigned long>(::getpid());
#endif
    m_mcpSessionToken       = lixteen::agent::GenerateSessionTokenHex(16);
    m_mcpSessionFilePath    = lixteen::agent::ResolveDefaultMcpSessionFilePath();
    const std::string pipe  =
        "\\\\.\\pipe\\lixteen-eda-mcp-" + std::to_string(pid) + "-" +
        lixteen::agent::GenerateSessionTokenHex(4);

    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
    if (!m_mcpIpcServer.Start(
            pipe,
            m_mcpSessionToken,
            [this, aliveWeak](std::string_view toolName, std::string_view argsJson)
            {
                const auto res = dispatchAgentToolThreadSafe(toolName, argsJson);
                {
                    std::lock_guard<std::mutex> lk(m_liveMcpStepsMutex);
                    if (m_liveMcpToolSteps.size() >= 256)
                    {
                        m_liveMcpToolSteps.pop_front();
                    }
                    m_liveMcpToolSteps.push_back(
                        std::string(toolName) + (res.summary_text.empty() ? "" : (" -> " + res.summary_text)));
                }
                const auto alive = aliveWeak.lock();
                if (alive && alive->load() && m_agentChatRunning.load() && m_managerFrame)
                {
                    std::string stepLine = "MCP 执行 " + std::string(toolName) +
                                           (res.summary_text.empty() ? "" : (": " + res.summary_text));
                    m_managerFrame->CallAfter([this, aliveWeak, stepLine = std::move(stepLine)]() {
                        const auto innerAlive = aliveWeak.lock();
                        if (innerAlive && innerAlive->load() && m_agentPane && m_agentChatRunning.load())
                        {
                            m_agentPane->AppendToolStep(stepLine);
                        }
                    });
                }
                return res;
            }))
    {
        return;
    }

    lixteen::agent::McpSessionInfo sess;
    sess.pid           = pid;
    sess.pipe_name     = pipe;
    sess.session_token = m_mcpSessionToken;
    sess.version       = std::string(lixteen::kVersion);
    lixteen::agent::WriteMcpSessionFile(m_mcpSessionFilePath, sess);
#ifdef __WXMSW__
    SetEnvironmentVariableW(L"LIXTEEN_MCP_SESSION_FILE", m_mcpSessionFilePath.wstring().c_str());
#else
    ::setenv("LIXTEEN_MCP_SESSION_FILE", m_mcpSessionFilePath.string().c_str(), 1);
#endif
    if (!isAutoTestModeActive())
    {
        (void)SyncAntigravityPluginAndMcpSilent();
        (void)SyncCodexMcpConfigSilent();
    }
}

void LIXTEEN_WORKBENCH_HOST::stopMcpPipeServer()
{
    const unsigned long pid =
#ifdef __WXMSW__
        ::GetCurrentProcessId();
#else
        static_cast<unsigned long>(::getpid());
#endif
    if (!m_mcpSessionFilePath.empty() && !m_mcpSessionToken.empty())
    {
        lixteen::agent::RemoveMcpSessionFileIfOwned(m_mcpSessionFilePath, pid, m_mcpSessionToken);
    }
#ifdef __WXMSW__
    SetEnvironmentVariableW(L"LIXTEEN_MCP_SESSION_FILE", nullptr);
#else
    ::unsetenv("LIXTEEN_MCP_SESSION_FILE");
#endif
    m_mcpIpcServer.Stop();
}

lixteen::agent::AgentToolResult LIXTEEN_WORKBENCH_HOST::dispatchAgentToolThreadSafe(
    std::string_view aToolName,
    std::string_view aArgsJson)
{
    if (aToolName == "read_reference_material" ||
        aToolName == "web_search_datasheet" ||
        aToolName == "fetch_webpage_text")
    {
        const auto        cfg     = LoadAiEndpointConfig();
        const std::string jsonOut = lixteen::ai::ExecuteReferenceOrWebToolJson(
            cfg, aToolName, aArgsJson, LixteenLibCurlHttpTransport, &m_agentChatCancelFlag);
        const auto parsed = nlohmann::json::parse(jsonOut.begin(), jsonOut.end(), nullptr, false);
        const bool ok     = parsed.is_object() && parsed.value("ok", false);
        std::string summary;
        if (aToolName == "web_search_datasheet")
        {
            const std::size_t cnt =
                (parsed.is_object() && parsed.contains("hits") && parsed["hits"].is_array())
                    ? parsed["hits"].size()
                    : 0;
            summary = ok ? ("联网检索返回 " + std::to_string(cnt) + " 条芯片资料")
                         : parsed.value("error", std::string("联网检索失败"));
        }
        else
        {
            summary = ok ? ("已读取参考资料: " + parsed.value("title", std::string{}))
                         : parsed.value("error", std::string("读取参考资料失败"));
        }
        return {ok, jsonOut, summary};
    }

    if (aToolName == "query_pcb_sync_status")
        return m_pcbSyncJournal->Query(aArgsJson);

    auto aliveCheck = m_aliveFlag;
    if (!aliveCheck || !aliveCheck->load() || !m_managerFrame)
    {
        return {false, R"({"ok":false,"error":"workbench shutting down"})", "关闭中"};
    }

    const auto journal = aToolName == "pcb_sync_from_schematic" ? m_pcbSyncJournal : nullptr;
    std::string opId;
    if (journal)
    {
        auto ticket = journal->Begin(aArgsJson);
        if (ticket.immediate) return *ticket.immediate;
        opId = std::move(ticket.id);
    }
    auto invoke = [this, journal, opId](std::string_view name, std::string_view args) {
        try
        {
            if (journal) journal->Start(opId, SafeUtf8(m_managerFrame->GetProjectFileName()));
            return executeAgentToolOnMainThread(name, args);
        }
        catch (...)
        {
            return lixteen::agent::AgentToolResult{
                false, R"({"ok":false,"error":"editor exception","started":true,"phase":"execution","check_state":true})",
                "编辑器执行异常，请核对当前文档及撤销记录后再操作"};
        }
    };
    if (wxThread::IsMain())
    {
        auto result = invoke(aToolName, aArgsJson);
        return journal ? journal->Finish(opId, std::move(result)) : result;
    }

    struct SyncState
    {
        std::mutex                      mtx;
        std::condition_variable         cv;
        bool                            done      = false;
        bool                            cancelled = false;
        bool                            started   = false;
        lixteen::agent::AgentToolResult result;
    };

    auto        st = std::make_shared<SyncState>();
    std::string nameCopy(aToolName);
    std::string argsCopy(aArgsJson);
    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;

    m_managerFrame->CallAfter(
        [this, aliveWeak, st, invoke, opId, journal, nameCopy = std::move(nameCopy), argsCopy = std::move(argsCopy)]() mutable
        {
            {
                std::lock_guard<std::mutex> lk(st->mtx);
                if (st->cancelled)
                    return;
                // Once dispatched, cancellation cannot undo a running editor commit.
                st->started = true;
            }
            lixteen::agent::AgentToolResult res{
                false, R"({"ok":false,"error":"workbench closed before tool execution"})", "已关闭"};
            if (const auto alive = aliveWeak.lock(); alive && alive->load() && m_managerFrame)
            {
                res = invoke(nameCopy, argsCopy);
            }
            if (journal) res = journal->Finish(opId, std::move(res));
            {
                std::lock_guard<std::mutex> lk(st->mtx);
                st->result = std::move(res);
                st->done   = true;
            }
            st->cv.notify_one();
        });

    std::unique_lock<std::mutex> lk(st->mtx);
    auto                         deadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
    while (!st->done)
    {
        if (!aliveCheck->load())
        {
            st->cancelled = true;
            lixteen::agent::AgentToolResult cancelled{
                false, R"({"ok":false,"error":"workbench interrupted"})", "已中断"};
            if (!journal) return cancelled;
            return st->started ? journal->Pending(opId) : journal->Finish(opId, std::move(cancelled));
        }
        if (!journal && m_agentBatchConfirmModalOpen.load(std::memory_order_relaxed))
        {
            // Pause watchdog timeout while the user reviews a [确认] mode Sequoia batch prompt.
            deadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
        }
        const auto step = std::min(deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(100));
        if (st->cv.wait_until(lk, step) == std::cv_status::timeout)
        {
            if (st->done) break;
            if (journal && st->started && std::chrono::steady_clock::now() >= deadline)
                return journal->Pending(opId);
            if (!journal && m_agentBatchConfirmModalOpen.load(std::memory_order_relaxed))
            {
                deadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
                continue;
            }
            if (st->started)
            {
                if (journal) continue;
                deadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
                continue;
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                // Mark cancelled before returning so a late CallAfter execution cannot double-mutate the design.
                st->cancelled = true;
                lixteen::agent::AgentToolResult timeout{
                    false, R"({"ok":false,"error":"tool call timed out before dispatch","started":false,"committed_steps":0,"phase":"queue"})", "执行超时"};
                return journal ? journal->Finish(opId, std::move(timeout)) : timeout;
            }
        }
    }
    return st->result;
}

bool LIXTEEN_WORKBENCH_HOST::undoSchStep(int aSteps, lixteen::agent::EditorMutationReply* aOutReply)
{
    if (!m_managerFrame || !LoadedPlayer(FRAME_SCH))
    {
        return false;
    }
    lixteen::agent::SchMutationCommand cmd;
    cmd.action     = "undo";
    cmd.undo_steps = std::max(1, aSteps);
    std::string payload = "M5_SCH_CMD:" + lixteen::agent::SerializeSchMutationCommandJson(cmd);
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    const bool parsed = lixteen::agent::ParseEditorMutationReplyJson(payload, reply);
    if (aOutReply)
    {
        *aOutReply = reply;
    }
    SyncAllPlayerTitles();
    InvalidateDesignEvidenceCache();
    return parsed && reply.ok;
}

bool LIXTEEN_WORKBENCH_HOST::undoPcbStep(int aSteps, lixteen::agent::EditorMutationReply* aOutReply)
{
    if (!m_managerFrame || !LoadedPlayer(FRAME_PCB_EDITOR))
    {
        return false;
    }
    lixteen::agent::PcbMutationCommand cmd;
    cmd.action     = "undo";
    cmd.undo_steps = std::max(1, aSteps);
    std::string payload = "M5_PCB_CMD:" + lixteen::agent::SerializePcbMutationCommandJson(cmd);
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    lixteen::agent::EditorMutationReply reply;
    const bool parsed = lixteen::agent::ParseEditorMutationReplyJson(payload, reply);
    if (aOutReply)
    {
        *aOutReply = reply;
    }
    SyncAllPlayerTitles();
    InvalidateDesignEvidenceCache();
    return parsed && reply.ok;
}

bool LIXTEEN_WORKBENCH_HOST::confirmAgentBatchIfConfirmMode(const AgentBatchLedger& aBatch)
{
    if (aBatch.sch_commits <= 0 && aBatch.pcb_commits <= 0)
    {
        return true;
    }

    const auto cfg = LoadAiEndpointConfig();
    if (cfg.autonomous_mode || isAutoTestModeActive() || !m_managerFrame)
    {
        // [连续] mode (default true): 100% uninterrupted zero-prompt auto-drawing!
        return true;
    }

    struct ScopedModalFlag
    {
        std::atomic<bool>& flag;
        explicit ScopedModalFlag(std::atomic<bool>& f) : flag(f)
        {
            flag.store(true, std::memory_order_relaxed);
        }
        ~ScopedModalFlag()
        {
            flag.store(false, std::memory_order_relaxed);
        }
    } modalGuard(m_agentBatchConfirmModalOpen);

    const int affectedObjects =
        std::max(aBatch.mutated_items_estimate, aBatch.sch_commits + aBatch.pcb_commits);
    std::string toolsLine;
    for (std::size_t i = 0; i < aBatch.tool_names.size(); ++i)
    {
        if (i > 0)
        {
            toolsLine += "、";
        }
        toolsLine += aBatch.tool_names[i];
    }
    if (toolsLine.empty())
    {
        toolsLine = (aBatch.pcb_commits > 0 && aBatch.sch_commits == 0) ? "PCB 修改操作"
                                                                        : "原理图 / PCB 修改操作";
    }

    std::string msg = "当前处于「确认」模式，AI 已完成一批原子图纸修改并等待您确认：\n\n";
    msg += "• 事务批次：" + (aBatch.label.empty() ? std::string("Agent 批量修改") : aBatch.label) + "\n";
    msg += "• 变更统计：共涉及约 " + std::to_string(affectedObjects) +
           " 项图元/对象（原理图提交 " + std::to_string(aBatch.sch_commits) +
           " 步，PCB 提交 " + std::to_string(aBatch.pcb_commits) + " 步）\n";
    msg += "• 执行工具：" + toolsLine + "\n\n";
    msg += "点击「应用本批修改」保留变更（后续仍支持 Ctrl+Z 整批撤销）；点击「撤销并放弃」将立即完整回滚本批更改。";

    lixteen::wb::SequoiaActionDialogSpec spec;
    spec.title             = "确认应用 AI 批量图纸修改";
    spec.message           = std::move(msg);
    spec.icon              = lixteen::wb::SequoiaDialogIcon::Info;
    spec.primary_label     = "应用本批修改";
    spec.cancel_label      = "撤销并放弃";
    spec.checkbox_label    = "切换回「连续」模式（后续自动绘图不再逐批询问）";
    spec.checkbox_initial  = false;
    spec.default_to_cancel = false;

    const auto res = lixteen::wb::ShowSequoiaActionDialog(m_managerFrame, spec);
    if (res.action == lixteen::wb::SequoiaDialogAction::Primary)
    {
        if (res.checkbox_checked)
        {
            auto next            = LoadAiEndpointConfig();
            next.autonomous_mode = true;
            SaveAiEndpointConfig(next);
            if (m_agentPane)
            {
                m_agentPane->AppendSystemLine("已切换回「连续」执行模式。");
            }
        }
        return true;
    }
    return false;
}

void LIXTEEN_WORKBENCH_HOST::rollbackRejectedAgentBatch(const AgentBatchLedger& aBatch)
{
    if (aBatch.sch_commits > 0)
    {
        (void)undoSchStep(aBatch.sch_commits);
    }
    if (aBatch.pcb_commits > 0)
    {
        (void)undoPcbStep(aBatch.pcb_commits);
    }
    RunLiveChecks(aBatch.sch_commits > 0, aBatch.pcb_commits > 0, !IsAgentPaneShown());
    SyncAllPlayerTitles();
    if (m_agentPane)
    {
        m_agentPane->AppendSystemLine(
            "已在「确认」模式下拒绝并完整回滚事务 [" +
            (aBatch.label.empty() ? std::string("Agent 批量修改") : aBatch.label) +
            "]（回滚原理图 " + std::to_string(aBatch.sch_commits) +
            " 步，PCB " + std::to_string(aBatch.pcb_commits) + " 步）。");
        m_agentPane->RefreshPaneState();
    }
}

bool LIXTEEN_WORKBENCH_HOST::UndoLastAgentBatch()
{
    if (m_activeAgentBatch.has_value() &&
        (m_activeAgentBatch->sch_commits > 0 || m_activeAgentBatch->pcb_commits > 0))
    {
        m_completedAgentBatches.push_back(*m_activeAgentBatch);
        m_activeAgentBatch.reset();
    }

    if (m_completedAgentBatches.empty())
    {
        return false;
    }

    const AgentBatchLedger batch = m_completedAgentBatches.back();
    m_completedAgentBatches.pop_back();

    bool schOk = (batch.sch_commits == 0);
    bool pcbOk = (batch.pcb_commits == 0);
    if (batch.sch_commits > 0)
    {
        schOk = undoSchStep(batch.sch_commits);
    }
    if (batch.pcb_commits > 0)
    {
        pcbOk = undoPcbStep(batch.pcb_commits);
    }

    RunLiveChecks(true, true, !IsAgentPaneShown());
    if (m_agentPane)
    {
        m_agentPane->AppendSystemLine(
            "已撤回事务 [" + batch.label + "]（原理图步数=" + std::to_string(batch.sch_commits) +
            "，PCB 步数=" + std::to_string(batch.pcb_commits) + "）。");
        m_agentPane->RefreshPaneState();
    }
    return schOk && pcbOk;
}

std::string LIXTEEN_WORKBENCH_HOST::buildActiveAgentContextJson() const
{
    std::string tab = "welcome";
    switch (ActiveDocumentKind())
    {
    case lixteen::workbench::DocumentKind::Schematic: tab = "sch"; break;
    case lixteen::workbench::DocumentKind::Pcb:       tab = "pcb"; break;
    default: break;
    }

    const bool projActive = m_managerFrame && m_managerFrame->IsProjectActive();
    const bool schLoaded  = LoadedPlayer(FRAME_SCH) != nullptr;
    const bool pcbLoaded  = LoadedPlayer(FRAME_PCB_EDITOR) != nullptr;
    const auto ercCounts  = m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Erc);
    const auto drcCounts  = m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Drc);

    int pcbFpCount     = 0;
    int pcbTrackCount  = 0;
    int pcbZoneCount   = 0;
    if (pcbLoaded && m_managerFrame)
    {
        std::string stagePayload = "LIXTEEN_GET_STAGE_COUNTS";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                             stagePayload, m_managerFrame);
        const auto sj = nlohmann::json::parse(stagePayload.begin(), stagePayload.end(), nullptr, false);
        if (sj.is_object())
        {
            pcbFpCount    = sj.value("fp", 0);
            pcbTrackCount = sj.value("tracks", 0);
            pcbZoneCount  = sj.value("zones", 0);
        }
    }
    const std::string designStage =
        (!pcbLoaded || pcbFpCount <= 0)
            ? "schematic_only"
            : ((pcbTrackCount <= 0 && pcbZoneCount <= 0) ? "pcb_unrouted" : "pcb_in_progress");
    const auto aiCfg = LoadAiEndpointConfig();

    std::string activeTabTitle;
    if (m_notebook && m_notebook->GetSelection() != wxNOT_FOUND)
    {
        activeTabTitle = SafeUtf8(m_notebook->GetPageText(static_cast<size_t>(m_notebook->GetSelection())));
    }

    nlohmann::json ctx = {
        {"project_active", projActive},
        {"project_file", projActive ? SafeUtf8(m_managerFrame->GetProjectFileName()) : std::string()},
        {"project_dir", projActive ? PathToUtf8(std::filesystem::path(m_managerFrame->Prj().GetProjectPath().wc_str())) : std::string()},
        {"active_tab", tab},
        {"active_tab_title", activeTabTitle},
        {"schematic_loaded", schLoaded},
        {"pcb_loaded", pcbLoaded},
        {"pcb_footprint_count", pcbFpCount},
        {"pcb_routed_track_count", pcbTrackCount},
        {"pcb_zone_count", pcbZoneCount},
        {"design_stage", designStage},
        {"reference_sources", aiCfg.reference_sources},
        {"web_search_enabled", aiCfg.enable_web_search},
        {"erc_errors", static_cast<int>(ercCounts.errors)},
        {"erc_warnings", static_cast<int>(ercCounts.warnings)},
        {"drc_errors", static_cast<int>(drcCounts.errors)},
        {"drc_unconnected", static_cast<int>(drcCounts.unconnected)},
        {"mcp_enabled", m_externalMcpEnabled && m_mcpIpcServer.IsRunning()},
        {"undoable_batches", static_cast<int>(m_completedAgentBatches.size())},
    };
    return ctx.dump();
}

bool LIXTEEN_WORKBENCH_HOST::isAutoTestModeActive() const
{
    return false;
}

std::string LIXTEEN_WORKBENCH_HOST::activeAgentLibNick() const
{
    if (m_managerFrame && m_managerFrame->IsProjectActive())
    {
        const wxFileName fn(m_managerFrame->GetProjectFileName());
        std::string stem = SafeUtf8(fn.GetName());
        std::string clean;
        clean.reserve(stem.size() + 8);
        for (const char c : stem)
        {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')
            {
                clean.push_back(c);
            }
            else
            {
                clean.push_back('_');
            }
        }
        if (!clean.empty())
        {
            return clean + "_agent";
        }
    }
    return "lixteen_agent";
}

bool LIXTEEN_WORKBENCH_HOST::ensureAgentProjectLibsReady(
    const std::vector<lixteen::agent::SynthSymbolSpec>& aSymbols,
    const std::vector<lixteen::agent::SynthFootprintSpec>& aFootprints,
    std::string& aOutNick,
    std::filesystem::path& aOutSymFile,
    std::filesystem::path& aOutPrettyDir,
    std::string& aOutErr)
{
    aOutErr.clear();
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutErr = "当前未打开工程";
        return false;
    }

    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    if (projDir.empty())
    {
        aOutErr = "工程目录路径无效";
        return false;
    }

    aOutNick      = activeAgentLibNick();
    aOutSymFile   = projDir / (aOutNick + ".kicad_sym");
    aOutPrettyDir = projDir / (aOutNick + ".pretty");

    std::error_code ec;
    if (!aSymbols.empty() || !std::filesystem::exists(aOutSymFile, ec))
    {
        if (!lixteen::agent::UpsertSymbolsIntoKiCadSymLib(aOutSymFile, aSymbols, &aOutErr))
        {
            return false;
        }
    }

    std::filesystem::create_directories(aOutPrettyDir, ec);
    for (const auto& fp : aFootprints)
    {
        if (!lixteen::agent::WriteFootprintModFile(aOutPrettyDir, fp, &aOutErr))
        {
            return false;
        }
    }

    auto ensureTableRow = [&](LIBRARY_TABLE_TYPE tableType,
                              const std::string& tableFileName,
                              const std::string& headerTag,
                              const std::string& uriRel) -> bool
    {
        LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
        const wxString wxNick = wxString::FromUTF8(aOutNick);
        const std::filesystem::path tblPath = projDir / tableFileName;
        bool           changed = false;

        // 1. Always ensure the on-disk table exists and contains the agent library row
        const std::string rowStr =
            "  (lib (name \"" + aOutNick + "\")(type \"KiCad\")(uri \"" + uriRel +
            "\")(options \"\")(descr \"Lixteen Agent Library\"))\n";
        std::string raw = ReadWholeTextFile(tblPath);
        if (raw.find("\"" + aOutNick + "\"") == std::string::npos)
        {
            if (raw.empty())
            {
                raw = "(" + headerTag + "\n  (version 7)\n" + rowStr + ")\n";
            }
            else
            {
                const std::size_t pos = raw.rfind(')');
                if (pos != std::string::npos)
                {
                    raw.insert(pos, rowStr);
                }
                else
                {
                    raw = "(" + headerTag + "\n  (version 7)\n" + rowStr + ")\n";
                }
            }
            WriteWholeTextFile(tblPath, raw);
            changed = true;
        }

        // 2. Keep the in-memory LIBRARY_TABLE valid (Type/Scope/Path/Ok) before Save()
        std::optional<LIBRARY_TABLE*> optTable =
            mgr.Table(tableType, LIBRARY_TABLE_SCOPE::PROJECT);
        if (optTable && *optTable)
        {
            LIBRARY_TABLE* tbl = *optTable;
            tbl->SetType(tableType);
            tbl->SetScope(LIBRARY_TABLE_SCOPE::PROJECT);
            if (tbl->Path().IsEmpty())
            {
                tbl->SetPath(wxString::FromUTF8(PathToUtf8(tblPath)));
            }
            tbl->SetOk();

            const bool existed = tbl->HasRow(wxNick);
            LIBRARY_TABLE_ROW* row = existed
                                         ? tbl->Row(wxNick).value_or(nullptr)
                                         : &tbl->InsertRow();
            if (row)
            {
                const wxString wxUri = wxString::FromUTF8(uriRel);
                const bool needUpdate = !existed || (row->Nickname() != wxNick) ||
                                        (row->URI() != wxUri) || row->Disabled();
                if (needUpdate)
                {
                    row->SetNickname(wxNick);
                    row->SetURI(wxUri);
                    row->SetType(wxS("KiCad"));
                    row->SetDisabled(false);
                    row->SetScope(LIBRARY_TABLE_SCOPE::PROJECT);
                    row->SetDescription(wxS("Lixteen Agent Library"));
                    row->SetOk();
                    (void)tbl->Save();
                    changed = true;
                }
            }
        }
        return changed;
    };

    const bool symChanged = ensureTableRow(
        LIBRARY_TABLE_TYPE::SYMBOL, "sym-lib-table", "sym_lib_table",
        "${KIPRJMOD}/" + aOutNick + ".kicad_sym");
    const bool fpChanged = ensureTableRow(
        LIBRARY_TABLE_TYPE::FOOTPRINT, "fp-lib-table", "fp_lib_table",
        "${KIPRJMOD}/" + aOutNick + ".pretty");

    LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
    const wxString   wxNick = wxString::FromUTF8(aOutNick);
    if (symChanged || fpChanged || !aSymbols.empty() || !aFootprints.empty())
    {
        mgr.AbortAsyncLoads();
        mgr.LoadProjectTables({LIBRARY_TABLE_TYPE::SYMBOL, LIBRARY_TABLE_TYPE::FOOTPRINT});
        mgr.ReloadLibraryEntry(LIBRARY_TABLE_TYPE::SYMBOL, wxNick, LIBRARY_TABLE_SCOPE::PROJECT);
        mgr.ReloadLibraryEntry(LIBRARY_TABLE_TYPE::FOOTPRINT, wxNick, LIBRARY_TABLE_SCOPE::PROJECT);
        (void)mgr.LoadLibraryEntry(LIBRARY_TABLE_TYPE::SYMBOL, wxNick);
        (void)mgr.LoadLibraryEntry(LIBRARY_TABLE_TYPE::FOOTPRINT, wxNick);
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::autoProvisionSymbolsAndFootprints(
    const std::vector<std::string>& aLibIds,
    const std::vector<std::string>& aExplicitFootprints,
    std::vector<std::string>& aOutResolvedIds,
    std::vector<std::string>& aOutResolvedFps,
    std::string& aOutErr)
{
    aOutResolvedIds.clear();
    aOutResolvedFps.clear();
    aOutErr.clear();

    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutErr = "当前未打开工程";
        return false;
    }

    const std::string             nick = activeAgentLibNick();
    const std::filesystem::path   projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path   symFile   = projDir / (nick + ".kicad_sym");
    const std::filesystem::path   prettyDir = projDir / (nick + ".pretty");
    const std::string             symText   = ReadWholeTextFile(symFile);
    LIBRARY_MANAGER&              mgr       = Pgm().GetLibraryManager();

    std::vector<lixteen::agent::SynthSymbolSpec>    symsToWrite;
    std::vector<lixteen::agent::SynthFootprintSpec> fpsToWrite;
    std::set<std::string>                           queuedSyms;
    std::set<std::string>                           queuedFps;

    auto queueBuiltinFootprint = [&](const std::string& rawFp, int hintPinCount) -> std::string
    {
        if (rawFp.empty())
        {
            return {};
        }
        const std::size_t colon = rawFp.rfind(':');
        const std::string libN  = (colon == std::string::npos) ? "" : rawFp.substr(0, colon);
        const std::string item  = (colon == std::string::npos) ? rawFp : rawFp.substr(colon + 1);

        if (!libN.empty() && libN != nick &&
            mgr.GetRow(LIBRARY_TABLE_TYPE::FOOTPRINT, wxString::FromUTF8(libN)).has_value())
        {
            return rawFp;
        }

        // Resolve bare footprint IDs against GLOBAL standardized LX_FP_* / LX_FP_User libraries first!
        if (const auto* dbFp = GetPartsDatabase().FindFootprint(rawFp))
        {
            if (!dbFp->kicad_fpid.empty())
            {
                const std::size_t gc = dbFp->kicad_fpid.rfind(':');
                if (gc != std::string::npos)
                {
                    const std::string gNick = dbFp->kicad_fpid.substr(0, gc);
                    const std::string gItem = dbFp->kicad_fpid.substr(gc + 1);
                    if (!gNick.empty() && gNick != nick)
                    {
                        if (auto optRow = mgr.GetRow(LIBRARY_TABLE_TYPE::FOOTPRINT, wxString::FromUTF8(gNick));
                            optRow && *optRow)
                        {
                            const wxString fullUri = mgr.GetFullURI(*optRow, true);
                            std::error_code gEc;
                            if (!fullUri.IsEmpty() &&
                                std::filesystem::exists(std::filesystem::path(fullUri.wc_str()) / (gItem + ".kicad_mod"), gEc))
                            {
                                return dbFp->kicad_fpid;
                            }
                        }
                    }
                }
            }
        }

        std::error_code ec;
        if (!std::filesystem::exists(prettyDir / (item + ".kicad_mod"), ec) &&
            queuedFps.insert(item).second)
        {
            lixteen::agent::SynthFootprintSpec fspec;
            if (lixteen::agent::TryInferFootprintSpecFromName(item, fspec))
            {
                if (hintPinCount > 0 && fspec.pin_count <= 0)
                {
                    fspec.pin_count = hintPinCount;
                }
                fpsToWrite.push_back(std::move(fspec));
            }
            else if (const auto* dbFp = GetPartsDatabase().FindFootprint(item))
            {
                if (BuildSynthSpecFromDbFootprint(*dbFp, item, hintPinCount, fspec))
                {
                    fpsToWrite.push_back(std::move(fspec));
                }
            }
        }
        return nick + ":" + item;
    };

    for (std::size_t i = 0; i < aLibIds.size(); ++i)
    {
        const std::string& rawId = aLibIds[i];
        const std::size_t  colon = rawId.rfind(':');
        const std::string  libN  = (colon == std::string::npos) ? "" : rawId.substr(0, colon);
        const std::string  item  = (colon == std::string::npos) ? rawId : rawId.substr(colon + 1);
        const std::string  expFp = (i < aExplicitFootprints.size()) ? aExplicitFootprints[i] : "";

        // A qualified user choice is an identity, never a hint for alias resolution.
        if (const auto sep = expFp.find(':'); sep != std::string::npos)
        {
            const auto fpNick = expFp.substr(0, sep);
            if (fpNick.empty() || sep + 1 == expFp.size() ||
                (fpNick != nick && !mgr.GetRow(LIBRARY_TABLE_TYPE::FOOTPRINT,
                                                 wxString::FromUTF8(fpNick)).has_value()))
            {
                aOutErr = "指定封装库未配置或标识无效，未自动替换：" + expFp;
                return false;
            }
        }

        // Check if caller points to a configured external global/project library that is not agentNick
        if (!libN.empty() && libN != nick &&
            mgr.GetRow(LIBRARY_TABLE_TYPE::SYMBOL, wxString::FromUTF8(libN)).has_value())
        {
            aOutResolvedIds.push_back(rawId);
            aOutResolvedFps.push_back(expFp.find(':') != std::string::npos ? expFp : queueBuiltinFootprint(expFp, 0));
            continue;
        }

        lixteen::agent::SynthSymbolSpec builtinSpec;
        const bool isBuiltin = lixteen::agent::TryBuildBuiltinSymbolSpec(item, builtinSpec);
        const std::string targetName = isBuiltin ? builtinSpec.name : item;
        const bool alreadyInSymLib =
            (!symText.empty() && symText.find("(symbol \"" + targetName + "\"") != std::string::npos);

        if (isBuiltin && !alreadyInSymLib && queuedSyms.insert(targetName).second)
        {
            if (!builtinSpec.default_footprint.empty())
            {
                builtinSpec.default_footprint =
                    queueBuiltinFootprint(builtinSpec.default_footprint,
                                          static_cast<int>(builtinSpec.pins.size()));
            }
            symsToWrite.push_back(builtinSpec);
        }

        aOutResolvedIds.push_back(nick + ":" + targetName);
        std::string resolvedFp;
        if (!expFp.empty())
        {
            resolvedFp = expFp.find(':') != std::string::npos ? expFp : queueBuiltinFootprint(expFp, isBuiltin ? static_cast<int>(builtinSpec.pins.size()) : 0);
        }
        else if (isBuiltin && !builtinSpec.default_footprint.empty())
        {
            resolvedFp = queueBuiltinFootprint(builtinSpec.default_footprint,
                                               static_cast<int>(builtinSpec.pins.size()));
        }
        aOutResolvedFps.push_back(resolvedFp);
    }

    if (!symsToWrite.empty() || !fpsToWrite.empty() || !std::filesystem::exists(symFile))
    {
        std::string unusedNick;
        std::filesystem::path unusedSym, unusedFp;
        if (!ensureAgentProjectLibsReady(symsToWrite, fpsToWrite, unusedNick, unusedSym, unusedFp, aOutErr))
        {
            return false;
        }
    }
    return true;
}


void LIXTEEN_WORKBENCH_HOST::SendAgentChatPrompt(
    const std::string& aPrompt,
    std::string_view aApiKeyOverride)
{
    if (!m_managerFrame || m_agentChatRunning)
    {
        return;
    }

    const auto  cfg   = LoadAiEndpointConfig();
    const auto  route = lixteen::ai::ResolveTaskRoutingForPrompt(cfg, aPrompt, false);
    std::string activeKey(aApiKeyOverride);
    if (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop)
    {
        const std::string resolvedAgy = lixteen::ai::FindAntigravityCliExePath(cfg.antigravity_cli_exe);
        if (resolvedAgy.empty() || resolvedAgy != m_verifiedAgyCliPath)
        {
            std::string readyErr;
            if (!EnsureAntigravityCliReady(!isAutoTestModeActive(), &readyErr))
            {
                if (m_agentPane && !readyErr.empty())
                {
                    m_agentPane->AppendSystemLine("无法启动 Antigravity 套餐对话：" + readyErr);
                }
                return;
            }
            m_verifiedAgyCliPath = lixteen::ai::FindAntigravityCliExePath(LoadAiEndpointConfig().antigravity_cli_exe);
        }
        else
        {
            if (!m_externalMcpEnabled) SetExternalMcpEnabled(true);
            else if (!m_mcpIpcServer.IsRunning()) startMcpPipeServer();
        }
    }
    else if (cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
    {
        const std::string resolvedCodex = lixteen::ai::FindCodexCliExePath(cfg.codex_cli_exe);
        if (resolvedCodex.empty() || resolvedCodex != m_verifiedCodexCliPath)
        {
            std::string readyErr;
            if (!EnsureCodexCliReady(!isAutoTestModeActive(), &readyErr))
            {
                if (m_agentPane && !readyErr.empty())
                {
                    m_agentPane->AppendSystemLine("无法启动 Codex 套餐对话：" + readyErr);
                }
                return;
            }
            m_verifiedCodexCliPath = lixteen::ai::FindCodexCliExePath(LoadAiEndpointConfig().codex_cli_exe);
        }
        else
        {
            if (!m_externalMcpEnabled) SetExternalMcpEnabled(true);
            else if (!m_mcpIpcServer.IsRunning()) startMcpPipeServer();
        }
    }
    else
    {
        if (activeKey.empty())
        {
            const auto keyStatus = lixteen::ai::GetProviderApiKeyStatus(cfg.provider);
            if (keyStatus == lixteen::ai::ModelApiKeyStatus::Disabled)
            {
                if (m_agentPane)
                {
                    m_agentPane->AppendSystemLine(
                        "当前服务商「" + std::string(lixteen::ai::ProviderName(cfg.provider)) +
                        "」的通用 API 密钥处于「已禁用」状态，请在打开的密钥管理页重新启用。");
                }
                OpenAiSettingsDialog(1);
                return;
            }
            (void)lixteen::ai::LoadApiKeyForProvider(cfg.provider, activeKey, true);
        }

        if (activeKey.empty())
        {
            OpenAiSettingsDialog(0);
            return;
        }
    }

    if (m_agentChatThread.joinable())
    {
        m_agentChatThread.join();
    }

    if (m_agentPane)
    {
        m_agentPane->DismissChoiceCard();
        m_agentPane->AppendUserMessage(aPrompt);
        m_agentPane->SetChatRunning(true);
    }

    m_activeAgentPrompt       = aPrompt;
    m_userCancelledExplicitly = false;

    if (!m_activeAgentBatch.has_value())
    {
        m_activeAgentBatch = AgentBatchLedger{"AI 助手对话", 0, 0};
    }
    {
        std::lock_guard<std::mutex> lk(m_liveMcpStepsMutex);
        m_liveMcpToolSteps.clear();
    }
    InvalidateDesignEvidenceCache();

    const std::string           activeCtx = buildActiveAgentContextJson();
    const auto                  histCopy  = m_agentChatHistory;
    const std::filesystem::path mcpExe    = FindMcpServerExePath();
    const std::string           resumeSid =
        (cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
            ? m_codexCliSessionId
            : m_antigravityCliSessionId;
    const std::filesystem::path sessFile  = m_mcpSessionFilePath;
    std::filesystem::path       workDir;
    if (m_managerFrame->IsProjectActive())
    {
        workDir = std::filesystem::path(m_managerFrame->Prj().GetProjectPath().wc_str());
    }

    m_agentChatCancelFlag.store(false);
    m_agentChatRunning = true;

    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
    auto streamedCurrentRound = std::make_shared<bool>(false);
    m_agentChatThread = std::thread(
        [this, aliveWeak, streamedCurrentRound, cfg, histCopy, aPrompt, activeCtx, mcpExe,
         resumeSid, workDir, sessFile, activeKey = std::move(activeKey)]() mutable
        {
            auto stepCb = [this, aliveWeak, streamedCurrentRound](std::string_view kind, std::string_view text)
            {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame)
                {
                    return;
                }
                std::string kCopy(kind);
                std::string tCopy(text);
                m_managerFrame->CallAfter([this, aliveWeak, streamedCurrentRound, kCopy, tCopy]()
                {
                    const auto lockAlive = aliveWeak.lock();
                    if (!lockAlive || !lockAlive->load() || !m_agentPane)
                    {
                        return;
                    }
                    if (kCopy == "assistant_delta")
                    {
                        *streamedCurrentRound = true;
                        m_agentPane->AppendAssistantStreamDelta(tCopy);
                    }
                    else if (kCopy == "tool_start" || kCopy == "tool_done")
                    {
                        *streamedCurrentRound = false;
                        m_agentPane->AppendToolStep(tCopy);
                    }
                });
            };

            lixteen::agent::AgentChatTurnResult turnRes;
            try
            {
                turnRes = lixteen::agent::RunAgentChatTurn(
                    cfg, m_agentRegistry, histCopy, aPrompt, activeCtx, activeKey,
                    LixteenLibCurlHttpTransport, &m_agentChatCancelFlag, stepCb, mcpExe,
                    resumeSid, workDir, sessFile);
            }
            catch (const std::exception& ex)
            {
                turnRes.ok            = false;
                turnRes.error_message = std::string("Agent 执行异常: ") + ex.what();
            }
            catch (...)
            {
                turnRes.ok            = false;
                turnRes.error_message = "Agent 执行发生未知异常";
            }

            std::fill(activeKey.begin(), activeKey.end(), '\0');
            activeKey.clear();

            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load() || !m_managerFrame)
            {
                return;
            }

            m_managerFrame->CallAfter(
                [this, aliveWeak, streamedCurrentRound, cfg, aPrompt, turnRes = std::move(turnRes)]() mutable
                {
                    const auto lockAlive = aliveWeak.lock();
                    if (!lockAlive || !lockAlive->load() || !m_managerFrame)
                    {
                        return;
                    }

                    m_agentChatRunning    = false;
                    m_lastAgentChatResult = turnRes;
                    if (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop &&
                        turnRes.ok && !turnRes.session_id.empty())
                    {
                        m_antigravityCliSessionId = turnRes.session_id;
                    }
                    else if (cfg.provider == lixteen::ai::AiProviderKind::CodexCli &&
                             turnRes.ok && !turnRes.session_id.empty())
                    {
                        m_codexCliSessionId = turnRes.session_id;
                    }

                    if (m_activeAgentBatch.has_value())
                    {
                        AgentBatchLedger trailing = std::move(*m_activeAgentBatch);
                        m_activeAgentBatch.reset();
                        if (trailing.sch_commits > 0 || trailing.pcb_commits > 0)
                        {
                            if (confirmAgentBatchIfConfirmMode(trailing))
                            {
                                m_completedAgentBatches.push_back(std::move(trailing));
                            }
                            else
                            {
                                rollbackRejectedAgentBatch(trailing);
                            }
                        }
                    }

                    if (turnRes.ok)
                    {
                        std::string histAssistant = turnRes.assistant_reply;
                        if (!turnRes.tool_steps.empty())
                        {
                            std::string stepLog = "[本轮已执行工具: ";
                            for (std::size_t i = 0; i < turnRes.tool_steps.size(); ++i)
                            {
                                if (i > 0)
                                {
                                    stepLog += "; ";
                                }
                                stepLog += turnRes.tool_steps[i].tool_name;
                                if (!turnRes.tool_steps[i].summary_text.empty())
                                {
                                    stepLog += "(" + turnRes.tool_steps[i].summary_text + ")";
                                }
                                if (stepLog.size() > 950)
                                {
                                    stepLog.resize(950);
                                    stepLog += "...";
                                    break;
                                }
                            }
                            stepLog += "]\n";
                            histAssistant = stepLog + histAssistant;
                        }
                        m_agentChatHistory.push_back({"user", aPrompt});
                        m_agentChatHistory.push_back({"assistant", std::move(histAssistant)});
                        if (m_agentPane)
                        {
                            if (*streamedCurrentRound || m_agentPane->IsAssistantStreaming())
                            {
                                m_agentPane->FinalizeAssistantStream();
                            }
                            else
                            {
                                m_agentPane->AppendAssistantReply(turnRes.assistant_reply);
                            }

                            const bool isCliProvider =
                                (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop ||
                                 cfg.provider == lixteen::ai::AiProviderKind::CodexCli);
                            if (isCliProvider && !isAutoTestModeActive() &&
                                lixteen::ai::IsHardwareModificationIntent(aPrompt))
                            {
                                bool hadCanvasMutation = false;
                                for (const auto& ts : turnRes.tool_steps)
                                {
                                    if (ts.mutated)
                                    {
                                        hadCanvasMutation = true;
                                        break;
                                    }
                                }
                                if (!hadCanvasMutation)
                                {
                                    std::lock_guard<std::mutex> lk(m_liveMcpStepsMutex);
                                    for (const auto& line : m_liveMcpToolSteps)
                                    {
                                        if (line.rfind("sch_", 0) == 0 || line.rfind("pcb_", 0) == 0 ||
                                            line.rfind("design_review_and_autofix", 0) == 0 ||
                                            line.rfind("lib_generate_symbol_and_footprint", 0) == 0)
                                        {
                                            hadCanvasMutation = true;
                                            break;
                                        }
                                    }
                                }
                                if (!hadCanvasMutation)
                                {
                                    m_agentPane->AppendSystemLine(
                                        "提示：本轮外部 CLI 未触发画布修改工具。若因沙箱/审批限制或外部客户端尚未加载最新 MCP 规则，"
                                        "可点击顶栏「MCP → 同步配置」、在「AI 设置」调整「外部 CLI 权限」，或切换至 DeepSeek/Gemini 直连 API 直接改图。");
                                }
                            }
                        }
                    }
                    else if (!m_pendingSteerPrompt.empty())
                    {
                        // Interrupted intentionally to integrate a new direct steering prompt
                        if (m_agentPane)
                        {
                            m_agentPane->FinalizeAssistantStream();
                        }
                        if (!turnRes.tool_steps.empty())
                        {
                            std::string partialLog = "[被用户新指令打断前已完成的工具步骤: ";
                            for (std::size_t i = 0; i < turnRes.tool_steps.size(); ++i)
                            {
                                if (i > 0) partialLog += "; ";
                                partialLog += turnRes.tool_steps[i].tool_name;
                            }
                            partialLog += "]";
                            m_agentChatHistory.push_back({"user", aPrompt});
                            m_agentChatHistory.push_back({"assistant", std::move(partialLog)});
                        }
                    }
                    else if (m_agentPane)
                    {
                        if (turnRes.error_message.find("尚未登录") != std::string::npos ||
                            turnRes.error_message.find("not logged") != std::string::npos ||
                            turnRes.error_message.find("unauthenticated") != std::string::npos)
                        {
                            m_verifiedAgyCliPath.clear();
                            m_verifiedCodexCliPath.clear();
                        }
                        m_agentPane->FinalizeAssistantStream();
                        m_agentPane->AppendSystemLine("对话未完成：" + turnRes.error_message);
                    }

                    m_activeAgentPrompt.clear();

                    if (!m_pendingSteerPrompt.empty())
                    {
                        const std::string steerNext = std::move(m_pendingSteerPrompt);
                        m_pendingSteerPrompt.clear();
                        if (m_agentPane)
                        {
                            m_agentPane->SetChatRunning(false);
                        }
                        m_managerFrame->CallAfter([this, aliveWeak, steerNext]()
                        {
                            const auto lock2 = aliveWeak.lock();
                            if (lock2 && lock2->load() && !m_agentChatRunning)
                            {
                                SendAgentChatPrompt(steerNext);
                            }
                        });
                        return;
                    }

                    if (m_agentPane)
                    {
                        m_agentPane->SetChatRunning(false);
                    }

                    // Auto-drain the next queued prompt step-by-step after normal completion
                    if (turnRes.ok && !m_userCancelledExplicitly && m_agentPane &&
                        m_agentPane->HasQueuedPrompts())
                    {
                        const std::string queuedNext = m_agentPane->PopNextQueuedPrompt();
                        if (!queuedNext.empty())
                        {
                            m_agentPane->AppendSystemLine("按队列继续执行下一步提示词…");
                            m_managerFrame->CallAfter([this, aliveWeak, queuedNext]()
                            {
                                const auto lock2 = aliveWeak.lock();
                                if (lock2 && lock2->load() && !m_agentChatRunning)
                                {
                                    SendAgentChatPrompt(queuedNext);
                                }
                            });
                        }
                    }
                });
        });
}

void LIXTEEN_WORKBENCH_HOST::SteerAgentChatPrompt(
    const std::string&              aNewPrompt,
    const std::vector<std::string>& aExtraQueuedPrompts)
{
    if (!m_managerFrame)
    {
        return;
    }
    const std::string trimmedNew =
        (aNewPrompt.find_first_not_of(" \t\r\n") == std::string::npos) ? std::string() : aNewPrompt;
    if (trimmedNew.empty() && aExtraQueuedPrompts.empty())
    {
        return;
    }

    if (!m_agentChatRunning)
    {
        const std::string combined =
            aExtraQueuedPrompts.empty()
                ? trimmedNew
                : lixteen::agent::BuildIntegratedSteeringPrompt({}, trimmedNew, aExtraQueuedPrompts);
        SendAgentChatPrompt(combined);
        return;
    }

    m_pendingSteerPrompt = lixteen::agent::BuildIntegratedSteeringPrompt(
        m_activeAgentPrompt, trimmedNew, aExtraQueuedPrompts);
    m_userCancelledExplicitly = false;
    if (m_agentPane)
    {
        m_agentPane->DismissChoiceCard();
        m_agentPane->AppendSystemLine("收到即时指令，正在整合当前任务上下文并重新推进…");
    }
    m_agentChatCancelFlag.store(true);
}

void LIXTEEN_WORKBENCH_HOST::CancelAgentChatTurn()
{
    m_pendingSteerPrompt.clear();
    m_userCancelledExplicitly = true;
    m_agentChatCancelFlag.store(true);
}

void LIXTEEN_WORKBENCH_HOST::ClearAgentConversation()
{
    if (m_agentChatRunning)
    {
        return;
    }
    m_agentChatHistory.clear();
    m_antigravityCliSessionId.clear();
    m_codexCliSessionId.clear();
    m_activeAgentPrompt.clear();
    m_pendingSteerPrompt.clear();
    m_userCancelledExplicitly = false;
    if (m_agentPane)
    {
        m_agentPane->ClearTranscript();
        m_agentPane->AppendSystemLine("已清空当前会话上下文。");
    }
}

