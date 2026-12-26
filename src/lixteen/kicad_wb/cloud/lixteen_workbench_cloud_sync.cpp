// Lixteen EDA Workbench Host — Unified Cloud Account & EDA Cloud Sync domain.
// Shares account auth (POST /api/account/client) with Lixteen Browser on the same
// cloud server while syncing EDA settings, hotkeys, editor preferences, and custom
// prompts through an isolated /api/eda-sync slot. Secrets (API keys, sessionToken)
// are strictly excluded from sync payloads and live only in Win32 Credential Manager.

#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/cloud/lixteen_cloud_avatar_widgets.h"
#include "kicad_wb/lixteen_settings_widgets.h"

#include <wx/filedlg.h>
#include <wx/timer.h>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace lixteen::wb::host_detail;
using namespace lixteen::cloud;

namespace
{

constexpr const char* kCloudSchPrefsCacheFile = "lixteen_cloud_sch_prefs_cache.json";
constexpr const char* kCloudPcbPrefsCacheFile = "lixteen_cloud_pcb_prefs_cache.json";

std::filesystem::path UserSettingsRootDir()
{
    return std::filesystem::path(PATHS::GetUserSettingsPath().wc_str());
}

std::string NormalizePromptRelKey(const std::filesystem::path& aRoot,
                                  const std::filesystem::path& aFile)
{
    std::error_code ec;
    const auto      rel = std::filesystem::relative(aFile, aRoot, ec);
    if (ec) return {};
    return rel.generic_string();
}

std::vector<EdaCustomPromptFile> CollectCustomUserPrompts(const std::filesystem::path& aSettingsDir)
{
    std::vector<EdaCustomPromptFile> out;
    const std::filesystem::path      reviewDir = aSettingsDir / "prompts" / "review";
    std::error_code                  ec;
    if (std::filesystem::is_directory(reviewDir, ec))
    {
        for (const auto& entry : std::filesystem::directory_iterator(reviewDir, ec))
        {
            if (!entry.is_regular_file(ec)) continue;
            const std::string fn = entry.path().filename().string();
            if (!IsSafeCustomPromptFilename(fn)) continue;
            const std::string content = ReadWholeTextFile(entry.path());
            if (content.empty()) continue;

            // Compare against built-in baseline if it matches a known module key, else include user file
            std::string stem = entry.path().stem().string();
            if (stem.size() > 3 && std::isdigit(static_cast<unsigned char>(stem[0])) &&
                std::isdigit(static_cast<unsigned char>(stem[1])) && stem[2] == '_')
            {
                stem = stem.substr(3);
            }
            const std::string_view builtin = lixteen::ai::BuiltinReviewPromptContent(stem);
            if (!builtin.empty() && builtin == content)
            {
                continue;  // Identical to compiled-in baseline; no need to bloat sync bundle
            }
            out.push_back(EdaCustomPromptFile{"review", fn, content});
            if (out.size() >= 32) break;
        }
    }

    const std::filesystem::path mcpDir = aSettingsDir / "prompts" / "mcp";
    if (std::filesystem::is_directory(mcpDir, ec) && out.size() < 40)
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(mcpDir, ec))
        {
            if (!entry.is_regular_file(ec)) continue;
            const std::string rel = NormalizePromptRelKey(mcpDir, entry.path());
            if (rel.empty() || rel.find(".base/") == 0 || rel.find("/.base/") != std::string::npos)
            {
                continue;
            }
            const std::string fn = entry.path().filename().string();
            if (!IsSafeCustomPromptFilename(fn)) continue;
            const std::string content = ReadWholeTextFile(entry.path());
            if (content.empty()) continue;
            const std::string_view builtin = lixteen::agent::BuiltinMcpPromptContent(rel);
            if (!builtin.empty() && builtin == content)
            {
                continue;
            }
            // Encode flat safe filename if inside subdir (only top-level safe name for strict validation)
            if (rel.find('/') == std::string::npos)
            {
                out.push_back(EdaCustomPromptFile{"mcp", fn, content});
                if (out.size() >= 40) break;
            }
        }
    }
    return out;
}

bool PromptForE2eePassphraseSequoia(wxWindow*    aParent,
                                    const char*  aTitleUtf8,
                                    const char*  aDescUtf8,
                                    std::string& aOutPassphrase,
                                    bool&        aOutRemember)
{
    aOutPassphrase.clear();
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode());

    wxDialog dlg(aParent, wxID_ANY, wxString::FromUTF8(aTitleUtf8),
                 wxDefaultPosition, wxSize(460, 260),
                 wxDEFAULT_DIALOG_STYLE);
    dlg.SetBackgroundColour(pal.surfaceBg);
    dlg.SetForegroundColour(pal.textPrimary);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, pal.dark);
    LixteenApplyAppWindowIcon(&dlg);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* desc = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8(aDescUtf8));
    LixteenSetWindowFontRole(desc, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    desc->SetForegroundColour(pal.textSecondary);
    desc->Wrap(dlg.FromDIP(410));
    root->Add(desc, 0, wxEXPAND | wxALL, dlg.FromDIP(14));

    auto* card = new lixteen::wb::MacCardPanel(&dlg, 12);
    card->SetCardColours(pal.cardBg, pal.hairline);
    auto* cardSz = new wxBoxSizer(wxVERTICAL);

    auto* pwdCtrl = new lixteen::wb::LixteenPasswordBox(
        card, wxString::FromUTF8("请输入至少 8 位端到端加密口令"), 380);
    cardSz->Add(pwdCtrl, 0, wxEXPAND | wxALL, dlg.FromDIP(12));

    auto* remRow = new wxBoxSizer(wxHORIZONTAL);
    auto* remSw  = new lixteen::wb::SequoiaToggleSwitch(card, aOutRemember);
    auto* remLbl = new wxStaticText(card, wxID_ANY,
#ifdef __WXMSW__
                                    wxString::FromUTF8("加密保存至本机 Windows 凭据库（下次自动解锁）"));
#elif defined(__WXOSX__)
                                    wxString::FromUTF8("加密保存至 macOS 钥匙串（下次自动解锁）"));
#else
                                    wxString::FromUTF8("加密保存至本机凭据库（下次自动解锁）"));
#endif
    LixteenSetWindowFontRole(remLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    remLbl->SetForegroundColour(pal.textPrimary);
    remRow->Add(remLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));
    remRow->Add(remSw, 0, wxALIGN_CENTER_VERTICAL);
    cardSz->Add(remRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(10));
    card->SetSizer(cardSz);
    root->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT, dlg.FromDIP(14));

    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    btnRow->AddStretchSpacer(1);
    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });

    auto* okBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("确认解密"),
        lixteen::wb::MacIconId::CloudSync, lixteen::wb::MacButtonVariant::PrimaryAccent);
    okBtn->SetMinHeightDip(28);
    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        const std::string val = SafeUtf8(pwdCtrl->GetValue());
        if (val.size() < kEdaSyncMinPassphraseLength)
        {
            LixteenShowMessageBox(
                wxString::FromUTF8("端到端同步口令长度至少需要 8 位字符。"),
                wxString::FromUTF8("口令长度不足"),
                wxOK | wxICON_WARNING,
                &dlg);
            return;
        }
        aOutPassphrase = val;
        aOutRemember   = remSw->GetValue();
        dlg.EndModal(wxID_OK);
    });

    btnRow->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(8));
    btnRow->Add(okBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP(14));

    dlg.SetSizerAndFit(root);
    dlg.CentreOnParent();
    if (pwdCtrl && pwdCtrl->Input()) pwdCtrl->Input()->SetFocus();
    return dlg.ShowModal() == wxID_OK;
}

}  // namespace

void LIXTEEN_WORKBENCH_HOST::joinCloudBgThread()
{
    if (m_cloudBgThread.joinable())
    {
        if (m_cloudBgThread.get_id() == std::this_thread::get_id())
        {
            m_cloudBgThread.detach();
        }
        else
        {
            m_cloudBgThread.join();
        }
    }
    if (m_cloudProfileThread.joinable())
    {
        if (m_cloudProfileThread.get_id() == std::this_thread::get_id())
        {
            m_cloudProfileThread.detach();
        }
        else
        {
            m_cloudProfileThread.join();
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::OpenCloudAccountDialog()
{
    OpenWorkbenchCommonPreferencesDialog("Account");
}

void LIXTEEN_WORKBENCH_HOST::InitializeCloudAccountAndSync()
{
    const auto settingsDir = UserSettingsRootDir();
    {
        std::lock_guard<std::mutex> lock(m_cloudMutex);
        m_cloudSyncSettings = LoadCloudSyncSettings(settingsDir);
        CloudAccountSession loaded;
        if (LoadCloudAccountSession(settingsDir, loaded))
        {
            m_cloudSession        = std::move(loaded);
            m_cloudLastStatusText = "已登录：" + m_cloudSession->user.email;
        }
        else
        {
            m_cloudSession.reset();
            m_cloudLastStatusText = "未登录";
        }
    }

    if (!m_cloudAutoPushTimer && m_managerFrame)
    {
        m_cloudAutoPushTimer = new wxTimer();
        m_cloudAutoPushTimer->Bind(wxEVT_TIMER, [this](wxTimerEvent&)
        {
            if (m_cloudHostClosing.load() || !IsCloudAccountSignedIn() || m_cloudSyncBusy.load())
                return;
            const auto cfg = GetCloudSyncSettings();
            if (!cfg.auto_sync_enabled)
                return;
            // Skip redundant network uploads if local content has not changed since the last backup.
            const EdaSyncPayload localPayload = CollectLocalCloudSyncPayload();
            const std::string    contentHash  = ComputeEdaSyncPayloadContentHash(localPayload);
            if (!m_cloudLocalSettingsDirty.load(std::memory_order_relaxed) &&
                !cfg.last_synced_content_hash.empty() &&
                contentHash == cfg.last_synced_content_hash)
            {
                return;
            }
            TriggerCloudPushAsync(false, false, nullptr);
        });
    }

    ConfigureCloudPeriodicPushTimer();
    notifyCloudUiStateChanged();

    // Non-blocking startup profile refresh (avatar & nickname only).
    // Cloud -> local EDA settings pull is strictly manual inside Account so local settings are never overwritten.
    const auto sess = GetCloudAccountSession();
    if (sess.has_value() && !sess->session_token.empty())
    {
        RefreshCloudAccountProfileAsync(nullptr);
    }
}

void LIXTEEN_WORKBENCH_HOST::ConfigureCloudPeriodicPushTimer()
{
    if (!m_cloudAutoPushTimer) return;
    if (m_cloudHostClosing.load() || !IsCloudAccountSignedIn())
    {
        m_cloudAutoPushTimer->Stop();
        return;
    }
    const auto cfg = GetCloudSyncSettings();
    if (!cfg.auto_sync_enabled)
    {
        m_cloudAutoPushTimer->Stop();
        return;
    }
    const int intervalMin = ClampCloudAutoPushIntervalMin(cfg.auto_push_interval_min);
    const int intervalMs  = intervalMin * 60 * 1000;
    if (!m_cloudAutoPushTimer->IsRunning() || m_cloudAutoPushTimer->GetInterval() != intervalMs)
    {
        m_cloudAutoPushTimer->Start(intervalMs, wxTIMER_CONTINUOUS);
    }
}

bool LIXTEEN_WORKBENCH_HOST::IsCloudAccountSignedIn() const
{
    std::lock_guard<std::mutex> lock(m_cloudMutex);
    return m_cloudSession.has_value() && !m_cloudSession->session_token.empty();
}

std::optional<CloudAccountSession> LIXTEEN_WORKBENCH_HOST::GetCloudAccountSession() const
{
    std::lock_guard<std::mutex> lock(m_cloudMutex);
    return m_cloudSession;
}

CloudSyncSettings LIXTEEN_WORKBENCH_HOST::GetCloudSyncSettings() const
{
    std::lock_guard<std::mutex> lock(m_cloudMutex);
    return m_cloudSyncSettings;
}

std::string LIXTEEN_WORKBENCH_HOST::ResolveActiveCloudSyncUrl() const
{
    std::lock_guard<std::mutex> lock(m_cloudMutex);
    if (!m_cloudSyncSettings.custom_sync_url.empty())
    {
        std::string norm;
        if (IsAllowedCloudEndpointUrl(m_cloudSyncSettings.custom_sync_url, norm, nullptr))
        {
            return norm;
        }
    }
    const std::string origin =
        m_cloudSession.has_value() ? m_cloudSession->origin : std::string(kDefaultCloudAccountOrigin);
    return ResolveCloudEdaSyncUrl(origin);
}

void LIXTEEN_WORKBENCH_HOST::SetCloudAccountSession(const std::optional<CloudAccountSession>& aSession,
                                                    bool                                      aPersist)
{
    const auto settingsDir = UserSettingsRootDir();
    lixteen::contracts::CloudAccountChangedEvent ev;
    {
        std::lock_guard<std::mutex> lock(m_cloudMutex);
        m_cloudSession      = aSession;
        m_cloudSyncConflict = false;
        if (m_cloudSession.has_value())
        {
            if (aPersist)
            {
                SaveCloudAccountSession(settingsDir, *m_cloudSession, nullptr);
            }
            m_cloudLastStatusText = "已登录：" + m_cloudSession->user.email;
            ev.signed_in          = true;
            ev.user_id            = m_cloudSession->user.id;
            ev.email              = m_cloudSession->user.email;
            ev.display_name       = m_cloudSession->user.name;
            ev.origin             = m_cloudSession->origin;
        }
        else
        {
            if (aPersist)
            {
                ClearCloudAccountSession(settingsDir);
            }
            m_cloudLastStatusText = "未登录";
            ev.signed_in          = false;
        }
    }

    m_eventBus.Publish(ev);
    ConfigureCloudPeriodicPushTimer();
    notifyCloudUiStateChanged();
}

void LIXTEEN_WORKBENCH_HOST::SetCloudSyncSettings(const CloudSyncSettings& aSettings, bool aPersist)
{
    CloudSyncSettings normalized = aSettings;
    normalized.auto_push_interval_min = ClampCloudAutoPushIntervalMin(normalized.auto_push_interval_min);
    normalized.sync_on_startup        = false;
    normalized.auto_push_on_change    = false;
    {
        std::lock_guard<std::mutex> lock(m_cloudMutex);
        m_cloudSyncSettings = normalized;
    }
    if (aPersist)
    {
        SaveCloudSyncSettings(UserSettingsRootDir(), normalized);
    }
    ConfigureCloudPeriodicPushTimer();
    notifyCloudUiStateChanged();
}

void LIXTEEN_WORKBENCH_HOST::ScheduleDebouncedCloudPush(const char* aReason)
{
    (void)aReason;
    if (m_suppressAutoCloudPush || m_cloudHostClosing.load()) return;
    // Saving local preferences must apply locally only and NEVER immediately trigger cloud sync.
    // Mark local state dirty so the next periodic backup cycle (default 1 hour) or manual upload backs it up.
    m_cloudLocalSettingsDirty.store(true, std::memory_order_relaxed);
}

std::string LIXTEEN_WORKBENCH_HOST::GetCloudSyncStatusSummary() const
{
    std::lock_guard<std::mutex> lock(m_cloudMutex);
    if (!m_cloudSession.has_value())
    {
        return "未登录 ViaLeap 账号";
    }
    if (m_cloudSyncBusy.load())
    {
        return "正在与云端同步...";
    }
    if (m_cloudSyncConflict)
    {
        return "检测到云端冲突 · 请点击处理";
    }
    if (!m_cloudSyncSettings.last_synced_at_iso.empty())
    {
        return "已同步 (rev #" + std::to_string(m_cloudSyncSettings.last_synced_revision) +
               " · " + m_cloudSyncSettings.last_synced_at_iso + ")";
    }
    return m_cloudLastStatusText.empty() ? ("已登录：" + m_cloudSession->user.email) : m_cloudLastStatusText;
}

void LIXTEEN_WORKBENCH_HOST::notifyCloudUiStateChanged()
{
    if (m_cloudHostClosing.load()) return;
    if (m_toolbar)
    {
        m_toolbar->SyncChromeState(false);
    }
    if (m_welcomePanel)
    {
        m_welcomeStateDirty = true;
        RefreshWelcomePanel();
    }
}

EdaSyncPayload LIXTEEN_WORKBENCH_HOST::CollectLocalCloudSyncPayload() const
{
    const auto              settingsDir = UserSettingsRootDir();
    const CloudSyncSettings cfg         = GetCloudSyncSettings();

    EdaSyncPayload payload;
    payload.schema_version  = 1;
    payload.app             = "lixteen-eda";
    payload.exported_at_iso = FormatCurrentUtcIso8601();
    payload.device_label    = cfg.device_label.empty() ? DefaultCloudDeviceLabel() : cfg.device_label;
    payload.scopes          = cfg.scopes;

    // 1. General & UI preferences (sanitized: no local auto_save_custom_dir, no secrets)
    if (cfg.scopes.ui_prefs)
    {
        const std::string rawUi = ReadWholeTextFile(settingsDir / "lixteen_ui_prefs.json");
        payload.ui_prefs_json   = SanitizeUiPrefsJsonForSync(rawUi);
    }

    // 2. Global custom hotkeys
    if (cfg.scopes.hotkeys)
    {
        payload.hotkeys_json = lixteen::workbench::SerializeHotkeyCustomConfigJson(m_customHotkeys);
    }

    // 3. Schematic & PCB editor preferences (live ExpressMail query + persistent cache fallback)
    if (cfg.scopes.editor_prefs)
    {
        std::string schJson;
        if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_SCH, false))
        {
            std::string req = "LIXTEEN_QUERY_SCH_PREFS";
            m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, req, m_managerFrame);
            const nlohmann::json j = nlohmann::json::parse(req, nullptr, false);
            if (j.is_object() && j.value("ok", false))
            {
                schJson = SanitizeEditorPrefsJsonForSync(req);
                WriteWholeTextFile(settingsDir / kCloudSchPrefsCacheFile, schJson + "\n");
            }
        }
        if (schJson.empty())
        {
            schJson = SanitizeEditorPrefsJsonForSync(
                ReadWholeTextFile(settingsDir / kCloudSchPrefsCacheFile));
        }
        payload.sch_prefs_json = std::move(schJson);

        std::string pcbJson;
        if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            std::string req = "LIXTEEN_QUERY_PCB_PREFS";
            m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, req, m_managerFrame);
            const nlohmann::json j = nlohmann::json::parse(req, nullptr, false);
            if (j.is_object() && j.value("ok", false))
            {
                pcbJson = SanitizeEditorPrefsJsonForSync(req);
                WriteWholeTextFile(settingsDir / kCloudPcbPrefsCacheFile, pcbJson + "\n");
            }
        }
        if (pcbJson.empty())
        {
            pcbJson = SanitizeEditorPrefsJsonForSync(
                ReadWholeTextFile(settingsDir / kCloudPcbPrefsCacheFile));
        }
        payload.pcb_prefs_json = std::move(pcbJson);
    }

    // 4. AI non-secret endpoint prefs & user custom .md prompt templates (NEVER API keys)
    if (cfg.scopes.ai_prompts)
    {
        const auto        aiCfg = LoadAiEndpointConfig();
        const std::string rawAi = lixteen::ai::SerializeEndpointConfigJson(aiCfg);
        payload.ai_prefs_json   = SanitizeAiPrefsJsonForSync(rawAi);
        payload.custom_prompts  = CollectCustomUserPrompts(settingsDir);
    }

    return SanitizeEdaSyncPayload(payload);
}

bool LIXTEEN_WORKBENCH_HOST::ApplyCloudSyncPayload(const EdaSyncPayload& aPayload,
                                                   std::string*          aOutSummary)
{
    const auto              settingsDir = UserSettingsRootDir();
    const CloudSyncSettings localCfg    = GetCloudSyncSettings();
    const EdaSyncPayload    clean       = SanitizeEdaSyncPayload(aPayload);

    struct ScopedSuppressPush
    {
        bool& flag;
        bool  prev;
        explicit ScopedSuppressPush(bool& f) : flag(f), prev(f) { flag = true; }
        ~ScopedSuppressPush() { flag = prev; }
    } suppressGuard(m_suppressAutoCloudPush);

    std::vector<std::string> appliedParts;

    // 1. Merge & hot-apply UI preferences (preserving local machine-specific fields)
    if (localCfg.scopes.ui_prefs && !clean.ui_prefs_json.empty())
    {
        const std::filesystem::path prefsPath = settingsDir / "lixteen_ui_prefs.json";
        nlohmann::json              merged    = nlohmann::json::parse(ReadWholeTextFile(prefsPath), nullptr, false);
        if (!merged.is_object()) merged = nlohmann::json::object();

        const nlohmann::json incoming = nlohmann::json::parse(clean.ui_prefs_json, nullptr, false);
        if (incoming.is_object())
        {
            for (auto it = incoming.begin(); it != incoming.end(); ++it)
            {
                if (it.key() == "auto_save_custom_dir" || it.key() == "skipped_update_version")
                {
                    continue;
                }
                merged[it.key()] = it.value();
            }
            WriteWholeTextFile(prefsPath, merged.dump(2) + "\n");
            LoadUiPreferences();
            ApplyUiPreferences(false);
            ConfigureAutoSaveTimer();
            if (m_agentPane)
            {
                m_agentPane->RebuildQuickCommandBar();
            }
            appliedParts.push_back("通用与外观偏好");
        }
    }

    // 2. Hot-apply global custom hotkeys across all editors
    if (localCfg.scopes.hotkeys && !clean.hotkeys_json.empty())
    {
        lixteen::workbench::HotkeyCustomConfig parsedHk;
        if (lixteen::workbench::ParseHotkeyCustomConfigJson(clean.hotkeys_json, parsedHk))
        {
            ResetAllCustomHotkeys(false);
            m_customHotkeys = std::move(parsedHk);
            SyncCustomHotkeysEverywhere(true);
            appliedParts.push_back("全域快捷键");
        }
    }

    // 3. Hot-apply Schematic & PCB editor preferences (and persist local cache)
    if (localCfg.scopes.editor_prefs)
    {
        bool editorApplied = false;
        if (!clean.sch_prefs_json.empty())
        {
            WriteWholeTextFile(settingsDir / kCloudSchPrefsCacheFile, clean.sch_prefs_json + "\n");
            if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_SCH, false))
            {
                std::string mail = "LIXTEEN_APPLY_SCH_PREFS:" + clean.sch_prefs_json;
                m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, mail, m_managerFrame);
            }
            editorApplied = true;
        }
        if (!clean.pcb_prefs_json.empty())
        {
            WriteWholeTextFile(settingsDir / kCloudPcbPrefsCacheFile, clean.pcb_prefs_json + "\n");
            if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
            {
                std::string mail = "LIXTEEN_APPLY_PCB_PREFS:" + clean.pcb_prefs_json;
                m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, mail, m_managerFrame);
            }
            editorApplied = true;
        }
        if (editorApplied)
        {
            appliedParts.push_back("原理图/PCB 偏好");
        }
    }

    // 4. Merge non-secret AI preferences & user custom prompt templates
    if (localCfg.scopes.ai_prompts)
    {
        bool aiApplied = false;
        if (!clean.ai_prefs_json.empty())
        {
            const auto     curAi   = LoadAiEndpointConfig();
            nlohmann::json merged  = nlohmann::json::parse(lixteen::ai::SerializeEndpointConfigJson(curAi), nullptr, false);
            nlohmann::json incAi   = nlohmann::json::parse(clean.ai_prefs_json, nullptr, false);
            if (merged.is_object() && incAi.is_object())
            {
                for (auto it = incAi.begin(); it != incAi.end(); ++it)
                {
                    merged[it.key()] = it.value();
                }
                lixteen::ai::AiEndpointConfig updated = curAi;
                if (lixteen::ai::DeserializeEndpointConfigJson(merged.dump(), updated))
                {
                    SaveAiEndpointConfig(updated);
                    aiApplied = true;
                }
            }
        }
        if (!clean.custom_prompts.empty())
        {
            for (const auto& pf : clean.custom_prompts)
            {
                if (!IsSafeCustomPromptFilename(pf.filename)) continue;
                const std::filesystem::path targetDir =
                    (pf.domain == "mcp") ? (settingsDir / "prompts" / "mcp")
                                         : (settingsDir / "prompts" / "review");
                std::error_code ec;
                std::filesystem::create_directories(targetDir, ec);
                WriteWholeTextFile(targetDir / pf.filename, pf.content);
                aiApplied = true;
            }
        }
        if (aiApplied)
        {
            appliedParts.push_back("AI 偏好与提示词");
        }
    }

    if (aOutSummary)
    {
        if (appliedParts.empty())
        {
            *aOutSummary = "云端配置已校验，未发现需要覆盖的本地项。";
        }
        else
        {
            std::string joined;
            for (size_t i = 0; i < appliedParts.size(); ++i)
            {
                if (i > 0) joined += "、";
                joined += appliedParts[i];
            }
            *aOutSummary = "已热应用：" + joined;
        }
    }

    notifyCloudUiStateChanged();
    return true;
}

void LIXTEEN_WORKBENCH_HOST::showCloudSyncConflictDialog(const CloudSyncOpResult& aConflict)
{
    if (!m_managerFrame) return;
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode());
    wxDialog dlg(m_managerFrame, wxID_ANY, wxString::FromUTF8("云同步版本冲突处理"),
                 wxDefaultPosition, wxSize(500, 270), wxDEFAULT_DIALOG_STYLE);
    dlg.SetBackgroundColour(pal.surfaceBg);
    dlg.SetForegroundColour(pal.textPrimary);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, pal.dark);
    LixteenApplyAppWindowIcon(&dlg);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* hdr  = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8("检测到另一台设备已更新云端配置"));
    hdr->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 1.0));
    hdr->SetForegroundColour(pal.textPrimary);
    root->Add(hdr, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(16));

    const auto localCfg = GetCloudSyncSettings();
    const std::string detailText =
        "本地基线版本：rev #" + std::to_string(localCfg.last_synced_revision) +
        "\n云端最新版本：rev #" + std::to_string(aConflict.remote_revision) +
        (aConflict.remote_device_label.empty() ? "" : ("（来自设备 " + aConflict.remote_device_label + "）")) +
        (aConflict.remote_exported_at_iso.empty() ? "" : ("\n云端更新时间：" + aConflict.remote_exported_at_iso)) +
        "\n\n为防止误覆盖重要改键或设置，请选择保留哪一端：";

    auto* card = new lixteen::wb::MacCardPanel(&dlg, 10);
    card->SetCardColours(pal.cardBg, pal.hairline);
    auto* cSz = new wxBoxSizer(wxVERTICAL);
    auto* txt = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(detailText));
    txt->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
    txt->SetForegroundColour(pal.textSecondary);
    txt->Wrap(dlg.FromDIP(440));
    cSz->Add(txt, 0, wxEXPAND | wxALL, dlg.FromDIP(12));
    card->SetSizer(cSz);
    root->Add(card, 1, wxEXPAND | wxALL, dlg.FromDIP(14));

    int choice = 0;  // 0=cancel, 1=pull remote, 2=force push local
    auto* row  = new wxBoxSizer(wxHORIZONTAL);
    auto* bCancel = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("暂不处理"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    bCancel->SetMinHeightDip(28);
    bCancel->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { choice = 0; dlg.EndModal(wxID_CANCEL); });

    auto* bPush = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_ANY, wxString::FromUTF8("以本机覆盖云端"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    bPush->SetMinHeightDip(28);
    bPush->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { choice = 2; dlg.EndModal(wxID_OK); });

    auto* bPull = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("拉取云端覆盖本机（推荐）"),
        lixteen::wb::MacIconId::CloudSync, lixteen::wb::MacButtonVariant::PrimaryAccent);
    bPull->SetMinHeightDip(28);
    bPull->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { choice = 1; dlg.EndModal(wxID_OK); });

    row->Add(bCancel, 0);
    row->AddStretchSpacer(1);
    row->Add(bPush, 0, wxRIGHT, dlg.FromDIP(8));
    row->Add(bPull, 0);
    root->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(14));

    dlg.SetSizerAndFit(root);
    dlg.CentreOnParent();
    dlg.ShowModal();

    if (choice == 1)
    {
        TriggerCloudPullAsync(true, nullptr);
    }
    else if (choice == 2)
    {
        TriggerCloudPushAsync(true, true, nullptr);
    }
}

void LIXTEEN_WORKBENCH_HOST::TriggerCloudPushAsync(
    bool                                              aForceOverwrite,
    bool                                              aInteractive,
    std::function<void(const CloudSyncOpResult&)>     aOnDone)
{
    const auto sess = GetCloudAccountSession();
    if (!sess.has_value() || sess->session_token.empty())
    {
        CloudSyncOpResult r;
        r.status  = CloudSyncStatusKind::NotLoggedIn;
        r.message = "请先登录 ViaLeap 账号后再上传云同步。";
        if (aInteractive && m_managerFrame)
        {
            LixteenShowMessageBox(
                wxString::FromUTF8(r.message),
                wxString::FromUTF8("Lixteen 云同步"),
                wxOK | wxICON_INFORMATION,
                m_managerFrame);
        }
        if (aOnDone) aOnDone(r);
        return;
    }

    if (m_cloudSyncBusy.exchange(true))
    {
        CloudSyncOpResult r;
        r.status  = CloudSyncStatusKind::NetworkError;
        r.message = "已有云同步任务正在进行，请稍候。";
        if (aOnDone) aOnDone(r);
        return;
    }

    const CloudSyncSettings cfg         = GetCloudSyncSettings();
    const std::string       syncUrl     = ResolveActiveCloudSyncUrl();
    const EdaSyncPayload    payload     = CollectLocalCloudSyncPayload();
    const std::string       contentHash = ComputeEdaSyncPayloadContentHash(payload);
    std::string             passphrase;
    if (cfg.encryption_mode == CloudSyncEncryptionMode::E2eePassphrase)
    {
        LoadCloudSyncPassphraseFromVault(passphrase);
        if (passphrase.size() < kEdaSyncMinPassphraseLength)
        {
            m_cloudSyncBusy.store(false);
            if (aInteractive && m_managerFrame)
            {
                bool remember = cfg.remember_passphrase_in_vault;
                if (!PromptForE2eePassphraseSequoia(
                        m_managerFrame,
                        "输入端到端同步加密口令",
                        "您已启用高级端到端加密（E2EE）模式，请输入至少 8 位口令以加密本地设置与快捷键：",
                        passphrase, remember))
                {
                    return;
                }
                if (remember)
                {
                    SaveCloudSyncPassphraseToVault(passphrase, nullptr);
                }
                m_cloudSyncBusy.store(true);
            }
            else
            {
                CloudSyncOpResult r;
                r.status  = CloudSyncStatusKind::PassphraseRequired;
                r.message = "已启用 E2EE 加密模式，请在账号设置中输入同步口令。";
                if (aOnDone) aOnDone(r);
                return;
            }
        }
    }

    const int64_t expectedRev = aForceOverwrite ? -1 : cfg.last_synced_revision;
    const std::string token   = sess->session_token;

    notifyCloudUiStateChanged();
    joinCloudBgThread();
    m_cloudBgThread = std::thread(
        [this, syncUrl, token, payload, contentHash, encMode = cfg.encryption_mode, passphrase, expectedRev,
         aForceOverwrite, aInteractive, aOnDone = std::move(aOnDone)]() mutable
        {
            const CloudSyncOpResult res = PushEdaSyncOnline(
                syncUrl, token, payload, encMode, passphrase, expectedRev, aForceOverwrite);
            if (m_cloudHostClosing.load() || !m_managerFrame)
            {
                m_cloudSyncBusy.store(false);
                return;
            }
            m_managerFrame->CallAfter(
                [this, res, contentHash, aInteractive, aOnDone = std::move(aOnDone)]()
                {
                    m_cloudSyncBusy.store(false);
                    if (m_cloudHostClosing.load()) return;

                    if (res.ok)
                    {
                        auto updated                       = GetCloudSyncSettings();
                        updated.last_synced_revision       = res.remote_revision;
                        updated.last_synced_at_iso         = res.remote_exported_at_iso.empty()
                                                                 ? FormatCurrentUtcIso8601()
                                                                 : res.remote_exported_at_iso;
                        updated.last_synced_fingerprint    = res.fingerprint;
                        updated.last_synced_payload_sha256 = res.payload_sha256_hex;
                        updated.last_synced_content_hash   = contentHash;
                        m_cloudLocalSettingsDirty.store(false, std::memory_order_relaxed);
                        m_cloudSyncConflict                = false;
                        m_cloudLastStatusText              = res.message;
                        SetCloudSyncSettings(updated, true);
                    }
                    else if (res.status == CloudSyncStatusKind::Unauthorized)
                    {
                        SetCloudAccountSession(std::nullopt, true);
                        m_cloudLastStatusText = res.message;
                    }
                    else if (res.status == CloudSyncStatusKind::Conflict)
                    {
                        m_cloudSyncConflict   = true;
                        m_cloudLastStatusText = res.message;
                        if (aInteractive)
                        {
                            showCloudSyncConflictDialog(res);
                        }
                    }
                    else
                    {
                        m_cloudLastStatusText = res.message;
                    }

                    lixteen::contracts::CloudSyncCompletedEvent ev;
                    ev.ok            = res.ok;
                    ev.was_push      = true;
                    ev.conflict      = (res.status == CloudSyncStatusKind::Conflict);
                    ev.revision      = res.remote_revision;
                    ev.synced_at_iso = res.remote_exported_at_iso;
                    ev.message       = res.message;
                    m_eventBus.Publish(ev);

                    notifyCloudUiStateChanged();
                    if (aInteractive && res.status != CloudSyncStatusKind::Conflict && m_managerFrame)
                    {
                        LixteenShowMessageBox(
                            wxString::FromUTF8(res.message),
                            wxString::FromUTF8("Lixteen 云同步"),
                            wxOK | (res.ok ? wxICON_INFORMATION : wxICON_WARNING),
                            m_managerFrame);
                    }
                    if (aOnDone) aOnDone(res);
                });
        });
}

void LIXTEEN_WORKBENCH_HOST::TriggerCloudPullAsync(
    bool                                              aInteractive,
    std::function<void(const CloudSyncOpResult&)>     aOnDone)
{
    const auto sess = GetCloudAccountSession();
    if (!sess.has_value() || sess->session_token.empty())
    {
        CloudSyncOpResult r;
        r.status  = CloudSyncStatusKind::NotLoggedIn;
        r.message = "请先登录 ViaLeap 账号后再拉取云端配置。";
        if (aInteractive && m_managerFrame)
        {
            LixteenShowMessageBox(
                wxString::FromUTF8(r.message),
                wxString::FromUTF8("Lixteen 云同步"),
                wxOK | wxICON_INFORMATION,
                m_managerFrame);
        }
        if (aOnDone) aOnDone(r);
        return;
    }

    if (m_cloudSyncBusy.exchange(true))
    {
        CloudSyncOpResult r;
        r.status  = CloudSyncStatusKind::NetworkError;
        r.message = "已有云同步任务正在进行，请稍候。";
        if (aOnDone) aOnDone(r);
        return;
    }

    const std::string origin  = sess->origin;
    const std::string syncUrl = ResolveActiveCloudSyncUrl();
    const std::string token   = sess->session_token;
    std::string       passphrase;
    LoadCloudSyncPassphraseFromVault(passphrase);

    notifyCloudUiStateChanged();
    joinCloudBgThread();
    m_cloudBgThread = std::thread(
        [this, origin, syncUrl, token, passphrase, aInteractive, aOnDone = std::move(aOnDone)]() mutable
        {
            // Keep avatar & custom display name in sync with Lixteen Browser / Lixteen Web on every pull
            const CloudAccountRpcResponse profileResp =
                InvokeCloudAccountRpc(origin, token, BuildCloudSessionCheckPayloadJson());
            CloudSyncOpResult res = PullEdaSyncOnline(syncUrl, token, passphrase);
            if (m_cloudHostClosing.load() || !m_managerFrame)
            {
                m_cloudSyncBusy.store(false);
                return;
            }
            m_managerFrame->CallAfter(
                [this, profileResp, res = std::move(res), aInteractive, aOnDone = std::move(aOnDone)]() mutable
                {
                    m_cloudSyncBusy.store(false);
                    if (m_cloudHostClosing.load()) return;

                    if (profileResp.ok && profileResp.user.has_value())
                    {
                        auto curSess = GetCloudAccountSession();
                        if (curSess.has_value())
                        {
                            const bool profChanged =
                                curSess->user.name != profileResp.user->name ||
                                curSess->user.image != profileResp.user->image ||
                                curSess->user.email_verified != profileResp.user->email_verified ||
                                curSess->user.two_factor_enabled != profileResp.user->two_factor_enabled;
                            if (profChanged)
                            {
                                curSess->user           = *profileResp.user;
                                curSess->updated_at_iso = FormatCurrentUtcIso8601();
                                SetCloudAccountSession(curSess, true);
                            }
                        }
                    }

                    // If cloud envelope is E2EE-encrypted and passphrase is missing/wrong, prompt interactively
                    if (!res.ok &&
                        (res.status == CloudSyncStatusKind::PassphraseRequired ||
                         res.status == CloudSyncStatusKind::DecryptFailed) &&
                        aInteractive && !res.envelope_json.empty() && m_managerFrame)
                    {
                        std::string enteredPwd;
                        bool        remember = GetCloudSyncSettings().remember_passphrase_in_vault;
                        if (PromptForE2eePassphraseSequoia(
                                m_managerFrame,
                                "解锁云端加密配置包",
                                "云端配置已开启端到端加密（E2EE），请输入您的同步加密口令以解密并应用：",
                                enteredPwd, remember))
                        {
                            EdaSyncEnvelope env;
                            EdaSyncPayload  unpacked;
                            CloudSyncStatusKind st = CloudSyncStatusKind::Ok;
                            std::string     err;
                            if (ParseEdaSyncEnvelopeJson(res.envelope_json, env, &err) &&
                                UnpackEdaSyncEnvelope(env, enteredPwd, unpacked, &st, &err))
                            {
                                if (remember)
                                {
                                    SaveCloudSyncPassphraseToVault(enteredPwd, nullptr);
                                }
                                res.ok      = true;
                                res.status  = CloudSyncStatusKind::Ok;
                                res.payload = std::move(unpacked);
                                res.message = "已解密并拉取云端同步包（指纹 " + res.fingerprint + "）";
                            }
                            else
                            {
                                res.status  = st;
                                res.message = err.empty() ? "解密失败，请确认同步口令是否正确。" : err;
                            }
                        }
                    }

                    if (res.ok && res.payload.has_value())
                    {
                        const auto localCfg = GetCloudSyncSettings();
                        const bool needApply =
                            aInteractive ||
                            res.remote_revision > localCfg.last_synced_revision ||
                            (!res.payload_sha256_hex.empty() &&
                             res.payload_sha256_hex != localCfg.last_synced_payload_sha256);
                        std::string applySummary;
                        if (needApply)
                        {
                            ApplyCloudSyncPayload(*res.payload, &applySummary);
                        }
                        auto updated                       = GetCloudSyncSettings();
                        updated.last_synced_revision       = std::max(updated.last_synced_revision, res.remote_revision);
                        updated.last_synced_at_iso         = res.remote_exported_at_iso.empty()
                                                                 ? FormatCurrentUtcIso8601()
                                                                 : res.remote_exported_at_iso;
                        updated.last_synced_fingerprint    = res.fingerprint;
                        updated.last_synced_payload_sha256 = res.payload_sha256_hex;
                        updated.last_synced_content_hash   = ComputeEdaSyncPayloadContentHash(*res.payload);
                        m_cloudLocalSettingsDirty.store(false, std::memory_order_relaxed);
                        m_cloudSyncConflict                = false;
                        m_cloudLastStatusText              = applySummary.empty() ? res.message : applySummary;
                        SetCloudSyncSettings(updated, true);
                        if (!applySummary.empty())
                        {
                            res.message = res.message + "\n" + applySummary;
                        }
                    }
                    else if (res.status == CloudSyncStatusKind::Unauthorized)
                    {
                        SetCloudAccountSession(std::nullopt, true);
                        m_cloudLastStatusText = res.message;
                    }
                    else
                    {
                        m_cloudLastStatusText = res.message;
                    }

                    lixteen::contracts::CloudSyncCompletedEvent ev;
                    ev.ok            = res.ok;
                    ev.was_push      = false;
                    ev.conflict      = false;
                    ev.revision      = res.remote_revision;
                    ev.synced_at_iso = res.remote_exported_at_iso;
                    ev.message       = res.message;
                    m_eventBus.Publish(ev);

                    notifyCloudUiStateChanged();
                    if (aInteractive && m_managerFrame)
                    {
                        LixteenShowMessageBox(
                            wxString::FromUTF8(res.message),
                            wxString::FromUTF8("Lixteen 云同步"),
                            wxOK | (res.ok ? wxICON_INFORMATION : wxICON_WARNING),
                            m_managerFrame);
                    }
                    if (aOnDone) aOnDone(res);
                });
        });
}

void LIXTEEN_WORKBENCH_HOST::RefreshCloudAccountProfileAsync(
    std::function<void(bool aOk, const std::string& aMsg)> aOnDone)
{
    const auto sess = GetCloudAccountSession();
    if (!sess.has_value() || sess->session_token.empty())
    {
        if (aOnDone) aOnDone(false, "未登录 ViaLeap 账号。");
        return;
    }
    if (m_cloudProfileBusy.exchange(true))
    {
        if (aOnDone) aOnDone(false, "正在同步云端账号资料...");
        return;
    }

    const std::string origin = sess->origin;
    const std::string token  = sess->session_token;
    if (m_cloudProfileThread.joinable())
    {
        if (m_cloudProfileThread.get_id() == std::this_thread::get_id())
            m_cloudProfileThread.detach();
        else
            m_cloudProfileThread.join();
    }

    m_cloudProfileThread = std::thread(
        [this, origin, token, aOnDone = std::move(aOnDone)]() mutable
        {
            const CloudAccountRpcResponse resp =
                InvokeCloudAccountRpc(origin, token, BuildCloudSessionCheckPayloadJson());
            if (m_cloudHostClosing.load() || !m_managerFrame)
            {
                m_cloudProfileBusy.store(false);
                return;
            }
            m_managerFrame->CallAfter(
                [this, resp, aOnDone = std::move(aOnDone)]()
                {
                    m_cloudProfileBusy.store(false);
                    if (m_cloudHostClosing.load()) return;
                    if (resp.ok && resp.user.has_value())
                    {
                        auto cur = GetCloudAccountSession();
                        if (cur.has_value())
                        {
                            cur->user           = *resp.user;
                            cur->updated_at_iso = FormatCurrentUtcIso8601();
                            SetCloudAccountSession(cur, true);
                        }
                        if (aOnDone) aOnDone(true, "已从云端同步头像与昵称。");
                        return;
                    }
                    if (resp.status == 401 || resp.code == "UNAUTHORIZED")
                    {
                        SetCloudAccountSession(std::nullopt, true);
                    }
                    if (aOnDone) aOnDone(false, resp.message);
                });
        });
}

void LIXTEEN_WORKBENCH_HOST::SignOutCloudAccountAsync(std::function<void()> aOnDone)
{
    const auto sess = GetCloudAccountSession();
    SetCloudAccountSession(std::nullopt, true);
    if (!sess.has_value() || sess->session_token.empty())
    {
        if (aOnDone) aOnDone();
        return;
    }

    const std::string origin = sess->origin;
    const std::string token  = sess->session_token;
    joinCloudBgThread();
    m_cloudBgThread = std::thread(
        [this, origin, token, aOnDone = std::move(aOnDone)]() mutable
        {
            InvokeCloudAccountRpc(origin, token, BuildCloudSignOutPayloadJson());
            if (!m_cloudHostClosing.load() && m_managerFrame && aOnDone)
            {
                m_managerFrame->CallAfter(std::move(aOnDone));
            }
        });
}

bool LIXTEEN_WORKBENCH_HOST::ExportOfflineCloudSyncFile(wxWindow* aParent)
{
    wxWindow* parent = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    const auto cfg   = GetCloudSyncSettings();
    const auto payload = CollectLocalCloudSyncPayload();

    std::string passphrase;
    if (cfg.encryption_mode == CloudSyncEncryptionMode::E2eePassphrase)
    {
        LoadCloudSyncPassphraseFromVault(passphrase);
        if (passphrase.size() < kEdaSyncMinPassphraseLength)
        {
            bool remember = cfg.remember_passphrase_in_vault;
            if (!PromptForE2eePassphraseSequoia(
                    parent,
                    "导出端到端加密同步包",
                    "请输入至少 8 位同步口令，使用 AES-256-GCM 加密导出设置与快捷键：",
                    passphrase, remember))
            {
                return false;
            }
            if (remember) SaveCloudSyncPassphraseToVault(passphrase, nullptr);
        }
    }

    EdaSyncEnvelope env;
    std::string     err;
    const bool      ok = (cfg.encryption_mode == CloudSyncEncryptionMode::E2eePassphrase)
                             ? EncryptEdaSyncEnvelope(payload, passphrase, env, cfg.last_synced_revision,
                                                      kEdaSyncDefaultPbkdf2Iters, &err)
                             : BuildPlainEdaSyncEnvelope(payload, env, cfg.last_synced_revision, &err);
    if (!ok)
    {
        LixteenShowMessageBox(wxString::FromUTF8(err),
                              wxString::FromUTF8("导出同步包失败"), wxOK | wxICON_WARNING, parent);
        return false;
    }

    const std::string defName = "lixteen-eda-" + payload.device_label + ".lixteen-eda-sync.json";
    wxFileDialog      fd(parent,
                         wxString::FromUTF8("导出 ViaLeap 同步包"),
                         wxEmptyString,
                         wxString::FromUTF8(defName),
                         wxString::FromUTF8("ViaLeap 同步包 (*.lixteen-eda-sync.json;*.json)|*.lixteen-eda-sync.json;*.json"),
                         wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (fd.ShowModal() != wxID_OK) return false;

    const std::filesystem::path outPath(fd.GetPath().wc_str());
    WriteWholeTextFile(outPath, SerializeEdaSyncEnvelopeJson(env) + "\n");
    const std::string fp = ComputeEnvelopeFingerprint(env);
    LixteenShowMessageBox(
        wxString::FromUTF8("已成功导出同步包（指纹 " + fp + "，绝不含 API Key 与账号令牌）。"),
        wxString::FromUTF8("导出成功"),
        wxOK | wxICON_INFORMATION,
        parent);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ImportOfflineCloudSyncFile(wxWindow* aParent)
{
    wxWindow*    parent = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    wxFileDialog fd(parent,
                    wxString::FromUTF8("导入 ViaLeap 同步包"),
                    wxEmptyString,
                    wxEmptyString,
                    wxString::FromUTF8("ViaLeap 同步包 (*.lixteen-eda-sync.json;*.json)|*.lixteen-eda-sync.json;*.json"),
                    wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (fd.ShowModal() != wxID_OK) return false;

    const std::string raw = ReadWholeTextFile(std::filesystem::path(fd.GetPath().wc_str()));
    EdaSyncEnvelope   env;
    std::string       err;
    if (!ParseEdaSyncEnvelopeJson(raw, env, &err))
    {
        LixteenShowMessageBox(wxString::FromUTF8(err),
                              wxString::FromUTF8("导入同步包失败"), wxOK | wxICON_WARNING, parent);
        return false;
    }

    std::string passphrase;
    if (env.encrypted)
    {
        LoadCloudSyncPassphraseFromVault(passphrase);
        EdaSyncPayload      probe;
        CloudSyncStatusKind st = CloudSyncStatusKind::Ok;
        if (passphrase.size() < kEdaSyncMinPassphraseLength ||
            !UnpackEdaSyncEnvelope(env, passphrase, probe, &st, nullptr))
        {
            bool remember = GetCloudSyncSettings().remember_passphrase_in_vault;
            if (!PromptForE2eePassphraseSequoia(
                    parent,
                    "输入加密同步包口令",
                    "该文件采用 AES-256-GCM 端到端加密，请输入口令解密并导入设置与快捷键：",
                    passphrase, remember))
            {
                return false;
            }
            if (remember) SaveCloudSyncPassphraseToVault(passphrase, nullptr);
        }
    }

    EdaSyncPayload      payload;
    CloudSyncStatusKind st = CloudSyncStatusKind::Ok;
    if (!UnpackEdaSyncEnvelope(env, passphrase, payload, &st, &err))
    {
        LixteenShowMessageBox(wxString::FromUTF8(err),
                              wxString::FromUTF8("解密或解析失败"), wxOK | wxICON_WARNING, parent);
        return false;
    }

    std::string summary;
    ApplyCloudSyncPayload(payload, &summary);
    LixteenShowMessageBox(
        wxString::FromUTF8("导入成功（指纹 " + ComputeEnvelopeFingerprint(env) + "）。\n" + summary),
        wxString::FromUTF8("导入同步包成功"),
        wxOK | wxICON_INFORMATION,
        parent);
    return true;
}
