#include "kicad_wb/ai_settings/ai_settings_internal.h"

using namespace lixteen::wb::ai_settings_detail;

void LIXTEEN_AI_SETTINGS_DIALOG::updateKeyStatusLabel()
{
    const auto        storedAll = lixteen::ai::ListStoredProviderApiKeys();
    const std::string provName  = std::string(lixteen::ai::ProviderName(m_directProvider));
    const auto        st        = lixteen::ai::GetProviderApiKeyStatus(m_directProvider);

    if (m_vaultCountBadge)
    {
        m_vaultCountBadge->SetBadge(
            wxString::FromUTF8("已存 " + std::to_string(storedAll.size()) + " 个密钥"),
            storedAll.empty() ? lixteen::wb::MacBadgeTone::Neutral : lixteen::wb::MacBadgeTone::Accent,
            false);
    }

    if (m_accessMode == AccessMode::Antigravity)
    {
        refreshDesktopExeStatus();
        return;
    }
    if (m_accessMode == AccessMode::Codex)
    {
        refreshCodexCliStatus();
        return;
    }

    if (m_keyTargetLabel)
    {
        m_keyTargetLabel->SetLabel(wxString::FromUTF8(
            "服务商 API 密钥：" + provName + "（全部模型通用）"));
    }

    lixteen::wb::MacBadgeTone tone     = lixteen::wb::MacBadgeTone::Warning;
    std::string               badgeTxt = "未配置密钥";
    std::string               statusTxt;

    if (st == lixteen::ai::ModelApiKeyStatus::Enabled)
    {
        tone      = lixteen::wb::MacBadgeTone::Success;
        badgeTxt  = "已启用";
        statusTxt = "「" + provName +
                    "」已有已启用的通用 API 密钥（加密存系统凭据库），切换该服务商下任意模型均自动复用，无需重设。输入新内容点击「保存新密钥」可覆盖更新。";
    }
    else if (st == lixteen::ai::ModelApiKeyStatus::Disabled)
    {
        tone      = lixteen::wb::MacBadgeTone::Warning;
        badgeTxt  = "已禁用";
        statusTxt = "「" + provName +
                    "」的通用密钥处于「已禁用」状态：该服务商下全部模型请求将被拦截，可点击「启用」或输入新密钥覆盖。";
    }
    else
    {
        tone      = lixteen::wb::MacBadgeTone::Danger;
        badgeTxt  = "未配置密钥";
        statusTxt = "「" + provName +
                    "」尚未保存 API 密钥，保存一次即可通用于该服务商下全部模型。";
    }

    if (m_modelKeyBadge)
    {
        m_modelKeyBadge->SetBadge(wxString::FromUTF8(badgeTxt), tone, true);
    }
    if (m_topKeyStatusBadge)
    {
        m_topKeyStatusBadge->SetBadge(wxString::FromUTF8(badgeTxt), tone, true);
    }
    if (m_keyStatusLabel)
    {
        m_keyStatusLabel->SetLabel(wxString::FromUTF8(statusTxt));
    }
    if (m_saveModelKeyBtn)
    {
        m_saveModelKeyBtn->SetLabel(wxString::FromUTF8("保存新密钥"));
        m_saveModelKeyBtn->SetToolTip(wxString::FromUTF8(
            "为「" + provName + "」保存通用 API 密钥（一次保存，通用于该服务商下全部模型）"));
        m_saveModelKeyBtn->Enable(true);
    }
    if (m_toggleEnableBtn)
    {
        const bool hasKey = (st != lixteen::ai::ModelApiKeyStatus::NotStored);
        m_toggleEnableBtn->Enable(hasKey);
        m_toggleEnableBtn->SetLabel(wxString::FromUTF8(
            st == lixteen::ai::ModelApiKeyStatus::Disabled ? "启用" : "禁用"));
    }
    if (m_deleteModelKeyBtn)
    {
        m_deleteModelKeyBtn->Enable(st != lixteen::ai::ModelApiKeyStatus::NotStored);
    }
    if (m_keyCard)
    {
        m_keyCard->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::rebuildVaultList()
{
    if (!m_vaultScroll)
    {
        return;
    }

    const auto items = lixteen::ai::ListStoredProviderApiKeys();
    int        enabledCnt  = 0;
    int        disabledCnt = 0;
    for (const auto& it : items)
    {
        if (it.enabled) ++enabledCnt;
        else ++disabledCnt;
    }

    if (m_vaultCountBadge)
    {
        m_vaultCountBadge->SetBadge(
            wxString::FromUTF8("已存 " + std::to_string(items.size()) + " 个密钥"),
            items.empty() ? lixteen::wb::MacBadgeTone::Neutral : lixteen::wb::MacBadgeTone::Accent,
            false);
    }
    if (m_vaultSummaryLabel)
    {
        m_vaultSummaryLabel->SetLabel(wxString::FromUTF8(
#ifdef __WXMSW__
            "Windows 系统凭据库共管理 "
#elif defined(__WXOSX__)
            "macOS 钥匙串凭据库共管理 "
#else
            "本机安全凭据库共管理 "
#endif
            + std::to_string(items.size()) +
            " 个服务商通用密钥（已启用 " + std::to_string(enabledCnt) +
            " 个 · 已禁用 " + std::to_string(disabledCnt) + " 个）"));
    }

    m_vaultRows.clear();
    m_vaultEmptyLabel = nullptr;
    lixteen::wb::SafeDestroyChildren(m_vaultScroll);
    auto* listSizer = new wxBoxSizer(wxVERTICAL);

    const lixteen::wb::MacThemePalette pal       = lixteen::wb::GetMacPalette(m_darkTheme);
    const wxColour                     rowCardBg = m_darkTheme ? pal.subBarBg : pal.surfaceBg;

    if (items.empty())
    {
        auto* emptyCard = new lixteen::wb::MacCardPanel(m_vaultScroll, 10);
        emptyCard->SetCardColours(rowCardBg, pal.hairline);
        auto* es = new wxBoxSizer(wxVERTICAL);
        m_vaultEmptyLabel = new wxStaticText(
            emptyCard, wxID_ANY,
            wxString::FromUTF8("当前尚未在系统凭据管理器保存任何服务商的 API 密钥。\n"
                               "请点击右上角「+ 新增服务商密钥」，在「接入与模型配置」中选择服务商并输入后点击「保存新密钥」即可通用其全部模型。"));
        m_vaultEmptyLabel->SetBackgroundColour(rowCardBg);
        m_vaultEmptyLabel->SetForegroundColour(pal.textSecondary);
        es->Add(m_vaultEmptyLabel, 0, wxEXPAND | wxALL, FromDIP(16));
        emptyCard->SetSizer(es);
        listSizer->Add(emptyCard, 0, wxEXPAND | wxBOTTOM | wxRIGHT, FromDIP(6));
    }
    else
    {
        for (const auto& info : items)
        {
            const bool isCurrent =
                (m_accessMode == AccessMode::DirectApi && info.provider == m_directProvider);

            auto* rowCard = new lixteen::wb::MacCardPanel(m_vaultScroll, 10);
            rowCard->SetCardColours(rowCardBg, isCurrent ? pal.accent : pal.hairline);
            auto* rowSizer = new wxBoxSizer(wxHORIZONTAL);

            auto* infoCol  = new wxBoxSizer(wxVERTICAL);
            std::string titleTxt = std::string(lixteen::ai::ProviderName(info.provider)) + " · 全部模型通用";
            if (isCurrent)
            {
                titleTxt += "  [当前服务商]";
            }
            auto* titleLbl = new wxStaticText(rowCard, wxID_ANY, wxString::FromUTF8(titleTxt));
            wxFont tf      = titleLbl->GetFont();
            tf.SetWeight(wxFONTWEIGHT_BOLD);
            titleLbl->SetFont(tf);
            titleLbl->SetBackgroundColour(rowCardBg);
            titleLbl->SetForegroundColour(pal.textPrimary);
            infoCol->Add(titleLbl, 0, wxBOTTOM, FromDIP(2));

#ifdef __WXMSW__
            std::string metaTxt = "共享覆盖该服务商下全部内置 / 在线 / 自定义模型 · Win32 系统凭据加密";
#elif defined(__WXOSX__)
            std::string metaTxt = "共享覆盖该服务商下全部内置 / 在线 / 自定义模型 · macOS 钥匙串加密";
#else
            std::string metaTxt = "共享覆盖该服务商下全部内置 / 在线 / 自定义模型 · 本机安全凭据加密";
#endif
            if (!info.updated_at_local.empty())
            {
                metaTxt += " · 更新于 " + info.updated_at_local;
            }
            auto* metaLbl = new wxStaticText(rowCard, wxID_ANY, wxString::FromUTF8(metaTxt));
            wxFont mf     = metaLbl->GetFont();
            mf.SetPointSize(std::max(8, mf.GetPointSize() - 1));
            metaLbl->SetFont(mf);
            metaLbl->SetBackgroundColour(rowCardBg);
            metaLbl->SetForegroundColour(pal.textSecondary);
            infoCol->Add(metaLbl, 0);
            rowSizer->Add(infoCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

            auto* statusBadge = new lixteen::wb::MacStatusBadge(
                rowCard, wxString::FromUTF8(info.enabled ? "已启用" : "已禁用"),
                info.enabled ? lixteen::wb::MacBadgeTone::Success : lixteen::wb::MacBadgeTone::Warning,
                true);
            statusBadge->ApplyTheme(m_darkTheme);
            rowSizer->Add(statusBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

            auto* useBtn = new lixteen::wb::MacToolbarButton(
                rowCard, wxID_ANY, wxString::FromUTF8(isCurrent ? "当前选用" : "选用"),
                lixteen::wb::MacIconId::None,
                isCurrent ? lixteen::wb::MacButtonVariant::TintedAccent
                          : lixteen::wb::MacButtonVariant::QuickChip);
            useBtn->SetUseParentBg(true);
            useBtn->SetMinHeightDip(26);
            useBtn->ApplyTheme(m_darkTheme);
            useBtn->Bind(wxEVT_BUTTON, [this, prov = info.provider](wxCommandEvent&)
            {
                m_accessMode = AccessMode::DirectApi;
                if (m_accessModeSeg) m_accessModeSeg->SetSelectedIndex(0);
                if (m_directProvider != prov)
                {
                    applyDirectProviderSelection(prov, true);
                }
                switchAccessMode(0);
                switchTopTab(0);
            });
            rowSizer->Add(useBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

            auto* toggleBtn = new lixteen::wb::MacToolbarButton(
                rowCard, wxID_ANY, wxString::FromUTF8(info.enabled ? "禁用" : "启用"),
                lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
            toggleBtn->SetUseParentBg(true);
            toggleBtn->SetMinHeightDip(26);
            toggleBtn->ApplyTheme(m_darkTheme);
            toggleBtn->Bind(wxEVT_BUTTON,
                            [this, prov = info.provider, nextEn = !info.enabled](wxCommandEvent&)
                            {
                                if (IsBeingDeleted()) return;
                                (void)lixteen::ai::SetProviderApiKeyEnabled(prov, nextEn);
                                updateKeyStatusLabel();
                                wxWeakRef<LIXTEEN_AI_SETTINGS_DIALOG> self(this);
                                CallAfter([self]()
                                {
                                    if (self && !self->IsBeingDeleted()) self->rebuildVaultList();
                                });
                            });
            rowSizer->Add(toggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

            auto* editBtn = new lixteen::wb::MacToolbarButton(
                rowCard, wxID_ANY, wxString::FromUTF8("更改"),
                lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
            editBtn->SetUseParentBg(true);
            editBtn->SetMinHeightDip(26);
            editBtn->ApplyTheme(m_darkTheme);
            editBtn->Bind(wxEVT_BUTTON,
                          [this, prov = info.provider](wxCommandEvent&)
                          {
                              beginInlineVaultEdit(prov, "*");
                          });
            rowSizer->Add(editBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

            auto* delBtn = new lixteen::wb::MacToolbarButton(
                rowCard, wxID_ANY, wxString::FromUTF8("删除"),
                lixteen::wb::MacIconId::DeleteEraser, lixteen::wb::MacButtonVariant::DangerSoft);
            delBtn->SetUseParentBg(true);
            delBtn->SetMinHeightDip(26);
            delBtn->ApplyTheme(m_darkTheme);
            delBtn->Bind(wxEVT_BUTTON,
                         [this, prov = info.provider](wxCommandEvent&)
                         {
                             if (IsBeingDeleted()) return;
                             if (m_vaultEditCard && m_vaultEditCard->IsShown() &&
                                 m_vaultEditProvider == prov)
                             {
                                 cancelInlineVaultEdit();
                             }
                             (void)lixteen::ai::DeleteApiKeyForProvider(prov);
                             updateKeyStatusLabel();
                             wxWeakRef<LIXTEEN_AI_SETTINGS_DIALOG> self(this);
                             CallAfter([self]()
                             {
                                 if (self && !self->IsBeingDeleted()) self->rebuildVaultList();
                             });
                         });
            rowSizer->Add(delBtn, 0, wxALIGN_CENTER_VERTICAL);

            auto* rowOuter = new wxBoxSizer(wxVERTICAL);
            rowOuter->Add(rowSizer, 1, wxEXPAND | wxALL, FromDIP(10));
            rowCard->SetSizer(rowOuter);
            listSizer->Add(rowCard, 0, wxEXPAND | wxBOTTOM | wxRIGHT, FromDIP(6));

            m_vaultRows.push_back(VaultRowUi{
                info, rowCard, titleLbl, metaLbl, statusBadge, useBtn, toggleBtn, editBtn, delBtn
            });
        }
    }

    m_vaultScroll->SetSizer(listSizer);
    m_vaultScroll->Layout();
    m_vaultScroll->FitInside();
    if (m_vaultPage)
    {
        m_vaultPage->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::beginInlineVaultEdit(
    lixteen::ai::AiProviderKind aProvider,
    const std::string& aModel)
{
    m_vaultEditProvider = aProvider;
    m_vaultEditModel    = aModel.empty() ? std::string("*") : aModel;
    if (m_vaultEditTitle)
    {
        m_vaultEditTitle->SetLabel(wxString::FromUTF8(
            "为服务商「" + std::string(lixteen::ai::ProviderName(aProvider)) +
            "」更改通用 API 密钥（覆盖该服务商下全部模型）："));
    }
    if (m_vaultEditCtrl)
    {
        m_vaultEditCtrl->Clear();
    }
    if (m_vaultEditCard)
    {
        m_vaultEditCard->Show(true);
    }
    if (m_vaultPage)
    {
        m_vaultPage->Layout();
    }
    if (m_vaultEditCtrl)
    {
        m_vaultEditCtrl->SetFocus();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::commitInlineVaultEdit()
{
    if (!m_vaultEditCtrl)
    {
        return;
    }
    const std::string newKey = SafeUtf8(m_vaultEditCtrl->GetValue());
    if (newKey.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        LixteenShowMessageBox(wxString::FromUTF8("请输入新的有效 API Key。"),
                     wxString::FromUTF8("服务商密钥管理"), wxOK | wxICON_WARNING, this);
        return;
    }
    if (!lixteen::ai::SaveApiKeyForProvider(m_vaultEditProvider, newKey, true))
    {
#ifdef __WXMSW__
        LixteenShowMessageBox(wxString::FromUTF8("写入 Windows 凭据管理器失败，请检查系统凭据服务权限。"),
#elif defined(__WXOSX__)
        LixteenShowMessageBox(wxString::FromUTF8("写入 macOS 钥匙串失败，请检查钥匙串访问权限。"),
#else
        LixteenShowMessageBox(wxString::FromUTF8("写入本机安全凭据库失败，请检查目录访问权限。"),
#endif
                     wxString::FromUTF8("服务商密钥管理"), wxOK | wxICON_ERROR, this);
        return;
    }
    m_vaultEditCtrl->Clear();
    if (m_vaultEditCard)
    {
        m_vaultEditCard->Hide();
    }
    updateKeyStatusLabel();
    rebuildVaultList();
}

void LIXTEEN_AI_SETTINGS_DIALOG::cancelInlineVaultEdit()
{
    if (m_vaultEditCtrl)
    {
        m_vaultEditCtrl->Clear();
    }
    if (m_vaultEditCard)
    {
        m_vaultEditCard->Hide();
    }
    if (m_vaultPage)
    {
        m_vaultPage->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onSaveModelKeyClicked(wxCommandEvent&)
{
    const std::string entered = m_apiKeyCtrl ? SafeUtf8(m_apiKeyCtrl->GetValue()) : std::string();
    if (entered.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先在输入框中填入新的 API Key，然后点击「保存新密钥」。"),
                     wxString::FromUTF8("服务商密钥设置"), wxOK | wxICON_WARNING, this);
        if (m_apiKeyCtrl)
        {
            m_apiKeyCtrl->SetFocus();
        }
        return;
    }
    if (!lixteen::ai::SaveApiKeyForProvider(m_directProvider, entered, true))
    {
#ifdef __WXMSW__
        LixteenShowMessageBox(wxString::FromUTF8("写入 Windows 凭据管理器失败，请检查系统凭据服务权限。"),
#elif defined(__WXOSX__)
        LixteenShowMessageBox(wxString::FromUTF8("写入 macOS 钥匙串失败，请检查钥匙串访问权限。"),
#else
        LixteenShowMessageBox(wxString::FromUTF8("写入本机安全凭据库失败，请检查目录访问权限。"),
#endif
                     wxString::FromUTF8("服务商密钥设置"), wxOK | wxICON_ERROR, this);
        return;
    }
    if (m_apiKeyCtrl)
    {
        m_apiKeyCtrl->Clear();
    }
    updateKeyStatusLabel();
    rebuildVaultList();
}

void LIXTEEN_AI_SETTINGS_DIALOG::onToggleModelKeyEnabledClicked(wxCommandEvent&)
{
    const auto st = lixteen::ai::GetProviderApiKeyStatus(m_directProvider);
    if (st == lixteen::ai::ModelApiKeyStatus::NotStored)
    {
        return;
    }
    const bool nextEn = (st == lixteen::ai::ModelApiKeyStatus::Disabled);
    (void)lixteen::ai::SetProviderApiKeyEnabled(m_directProvider, nextEn);
    updateKeyStatusLabel();
    rebuildVaultList();
}

void LIXTEEN_AI_SETTINGS_DIALOG::onDeleteModelKeyClicked(wxCommandEvent&)
{
    if (lixteen::ai::DeleteApiKeyForProvider(m_directProvider))
    {
        if (m_apiKeyCtrl)
        {
            m_apiKeyCtrl->Clear();
        }
        updateKeyStatusLabel();
        rebuildVaultList();
    }
}

bool LIXTEEN_AI_SETTINGS_DIALOG::persistSettings(bool aIncludePendingKey)
{
    m_config.antigravity_cli_exe     = m_agyCliCtrl ? SafeUtf8(m_agyCliCtrl->GetValue()) : std::string();
    m_config.antigravity_desktop_exe = m_desktopExeCtrl ? SafeUtf8(m_desktopExeCtrl->GetValue()) : std::string();
    m_config.codex_cli_exe           = m_codexCliCtrl ? SafeUtf8(m_codexCliCtrl->GetValue()) : std::string();
    m_config.custom_prompt           = m_customPrompt ? SafeUtf8(m_customPrompt->GetValue()) : std::string();
    m_config.max_tool_rounds         = (m_config.max_tool_rounds <= 0)
                                           ? 0
                                           : std::clamp(m_config.max_tool_rounds, 1, 999);

    if (m_accessMode == AccessMode::Antigravity)
    {
        m_config.provider            = lixteen::ai::AiProviderKind::AntigravityDesktop;
        m_config.base_url            = "antigravity://desktop";
        m_config.model               = selectedAgyTierSlug();
        m_config.enable_external_mcp = true;
        const std::string eff = lixteen::ai::NormalizeAntigravityCliEffort(
            m_config.reasoning_effort, m_config.model);
        if (!eff.empty())
        {
            m_config.reasoning_effort = eff;
        }
        refreshDesktopExeStatus();
        return true;
    }

    if (m_accessMode == AccessMode::Codex)
    {
        m_config.provider            = lixteen::ai::AiProviderKind::CodexCli;
        m_config.base_url            = "codex://cli";
        m_config.model               = selectedCodexTierSlug();
        m_config.enable_external_mcp = true;
        m_config.reasoning_effort    = lixteen::ai::NormalizeCodexCliEffort(
            m_config.reasoning_effort, m_config.model);
        refreshCodexCliStatus();
        return true;
    }

    m_config.provider = m_directProvider;
    m_config.base_url = m_baseUrlCtrl ? SafeUtf8(m_baseUrlCtrl->GetValue()) : std::string();
    m_config.model    = currentDirectModel();
    m_config.reasoning_effort =
        lixteen::ai::NormalizeReasoningEffort(m_config.reasoning_effort, m_config.model);

    if (m_config.base_url.empty() || m_config.model.empty())
    {
        LixteenShowMessageBox(wxString::FromUTF8("Base URL 与目标模型均不能为空。"),
                     wxString::FromUTF8("ViaLeap"), wxOK | wxICON_WARNING, this);
        return false;
    }

    if (aIncludePendingKey && m_apiKeyCtrl)
    {
        const std::string enteredKey = SafeUtf8(m_apiKeyCtrl->GetValue());
        if (enteredKey.find_first_not_of(" \t\r\n") != std::string::npos)
        {
            if (!lixteen::ai::SaveApiKeyForProvider(m_config.provider, enteredKey, true))
            {
#ifdef __WXMSW__
                LixteenShowMessageBox(wxString::FromUTF8("写入 Windows 凭据管理器失败，请检查系统凭据服务权限。"),
#elif defined(__WXOSX__)
                LixteenShowMessageBox(wxString::FromUTF8("写入 macOS 钥匙串失败，请检查钥匙串访问权限。"),
#else
                LixteenShowMessageBox(wxString::FromUTF8("写入本机安全凭据库失败，请检查目录访问权限。"),
#endif
                                      wxString::FromUTF8("ViaLeap"), wxOK | wxICON_ERROR, this);
                return false;
            }
            m_apiKeyCtrl->Clear();
        }
    }

    updateKeyStatusLabel();
    return true;
}

void LIXTEEN_AI_SETTINGS_DIALOG::onSaveOnly(wxCommandEvent&)
{
    if (persistSettings(true))
    {
        m_runImmediately = false;
        invalidateDialogAndCancelWorkers();
        EndModal(wxID_OK);
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onSaveAndRun(wxCommandEvent&)
{
    if (!persistSettings(true))
    {
        return;
    }
    if (m_accessMode == AccessMode::Antigravity)
    {
        if (m_host)
        {
            m_host->SaveAiEndpointConfig(m_config);
            (void)m_host->SyncAntigravityPluginAndMcpSilent();
        }
        m_runImmediately = false;
        invalidateDialogAndCancelWorkers();
        EndModal(wxID_OK);
        return;
    }
    if (m_accessMode == AccessMode::Codex)
    {
        if (m_host)
        {
            m_host->SaveAiEndpointConfig(m_config);
            (void)m_host->SyncCodexMcpConfigSilent();
        }
        m_runImmediately = false;
        invalidateDialogAndCancelWorkers();
        EndModal(wxID_OK);
        return;
    }

    const auto st = lixteen::ai::GetProviderApiKeyStatus(m_config.provider);
    if (st == lixteen::ai::ModelApiKeyStatus::Disabled)
    {
        LixteenShowMessageBox(wxString::FromUTF8("当前服务商的通用 API 密钥处于「已禁用」状态，请先在「密钥库」页启用后再执行检查。"),
                     wxString::FromUTF8("ViaLeap"), wxOK | wxICON_WARNING, this);
        switchTopTab(1);
        return;
    }
    if (st == lixteen::ai::ModelApiKeyStatus::NotStored)
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先输入当前服务商的 API Key 并保存（一次保存通用于该服务商全部模型），然后再继续。"),
                     wxString::FromUTF8("ViaLeap"), wxOK | wxICON_WARNING, this);
        return;
    }
    m_runImmediately = true;
    invalidateDialogAndCancelWorkers();
    EndModal(wxID_OK);
}

void LIXTEEN_AI_SETTINGS_DIALOG::SelectTopTabForTest(int aPageIndex)
{
    switchTopTab(aPageIndex);
}

void LIXTEEN_AI_SETTINGS_DIALOG::SelectAccessModeForTest(bool aDesktopMode)
{
    switchAccessMode(aDesktopMode ? 1 : 0);
}

void LIXTEEN_AI_SETTINGS_DIALOG::SelectCodexModeForTest()
{
    switchAccessMode(static_cast<int>(AccessMode::Codex));
}

void LIXTEEN_AI_SETTINGS_DIALOG::SelectDirectModelForTest(
    lixteen::ai::AiProviderKind aProvider,
    const std::string& aModel)
{
    switchAccessMode(static_cast<int>(AccessMode::DirectApi));
    applyDirectModelSelection(aProvider, aModel, true);
    refreshAutoRoutePanels();
    refreshScrollLayout();
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::GetSaveKeyButtonLabelUtf8ForTest() const
{
    return m_saveModelKeyBtn ? SafeUtf8(m_saveModelKeyBtn->GetLabel()) : std::string();
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::GetModelKeyStatusTextUtf8ForTest() const
{
    return m_keyStatusLabel ? SafeUtf8(m_keyStatusLabel->GetLabel()) : std::string();
}

bool LIXTEEN_AI_SETTINGS_DIALOG::SaveNewKeyForCurrentModelForTest(const std::string& aApiKey)
{
    if (m_accessMode != AccessMode::DirectApi || !m_apiKeyCtrl)
    {
        return false;
    }
    m_apiKeyCtrl->SetValue(wxString::FromUTF8(aApiKey));
    wxCommandEvent dummy;
    onSaveModelKeyClicked(dummy);
    return lixteen::ai::HasStoredApiKeyForProvider(m_directProvider);
}

int LIXTEEN_AI_SETTINGS_DIALOG::GetVaultRowCountForTest() const
{
    return static_cast<int>(m_vaultRows.size());
}

bool LIXTEEN_AI_SETTINGS_DIALOG::IsVaultRowEnabledForTest(int aRowIdx) const
{
    if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_vaultRows.size()))
    {
        return false;
    }
    return m_vaultRows[static_cast<std::size_t>(aRowIdx)].info.enabled;
}

bool LIXTEEN_AI_SETTINGS_DIALOG::ToggleVaultRowEnabledForTest(int aRowIdx)
{
    if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_vaultRows.size()))
    {
        return false;
    }
    const auto& info = m_vaultRows[static_cast<std::size_t>(aRowIdx)].info;
    const bool  ok   = lixteen::ai::SetProviderApiKeyEnabled(info.provider, !info.enabled);
    updateKeyStatusLabel();
    rebuildVaultList();
    return ok;
}

bool LIXTEEN_AI_SETTINGS_DIALOG::UpdateVaultRowKeyForTest(int aRowIdx, const std::string& aNewKey)
{
    if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_vaultRows.size()))
    {
        return false;
    }
    const auto info = m_vaultRows[static_cast<std::size_t>(aRowIdx)].info;
    beginInlineVaultEdit(info.provider, "*");
    if (!m_vaultEditCtrl)
    {
        return false;
    }
    m_vaultEditCtrl->SetValue(wxString::FromUTF8(aNewKey));
    commitInlineVaultEdit();
    return lixteen::ai::HasStoredApiKeyForProvider(info.provider);
}

bool LIXTEEN_AI_SETTINGS_DIALOG::DeleteVaultRowForTest(int aRowIdx)
{
    if (aRowIdx < 0 || aRowIdx >= static_cast<int>(m_vaultRows.size()))
    {
        return false;
    }
    const auto info = m_vaultRows[static_cast<std::size_t>(aRowIdx)].info;
    if (m_vaultEditCard && m_vaultEditCard->IsShown() &&
        m_vaultEditProvider == info.provider)
    {
        cancelInlineVaultEdit();
    }
    const bool ok = lixteen::ai::DeleteApiKeyForProvider(info.provider);
    updateKeyStatusLabel();
    rebuildVaultList();
    return ok;
}

void LIXTEEN_AI_SETTINGS_DIALOG::SelectAgyTierForTest(const std::string& aTier)
{
    m_selectedAgyTier = lixteen::ai::NormalizeAntigravityModelSlug(aTier);
    syncAgyAndRoutingUi();
    refreshAutoRoutePanels();
    refreshScrollLayout();
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::GetAgyTierForTest() const
{
    return selectedAgyTierSlug();
}

void LIXTEEN_AI_SETTINGS_DIALOG::SetAgyAutoRouteForTest(
    bool aEnable,
    const std::string& aComplexModel,
    const std::string& aComplexEffort,
    const std::string& aSimpleModel,
    const std::string& aSimpleEffort)
{
    m_config.auto_route_by_complexity = aEnable;
    if (!aComplexModel.empty()) m_config.agy_complex_model = aComplexModel;
    if (!aComplexEffort.empty()) m_config.agy_complex_effort = aComplexEffort;
    if (!aSimpleModel.empty()) m_config.agy_simple_model = aSimpleModel;
    if (!aSimpleEffort.empty()) m_config.agy_simple_effort = aSimpleEffort;
    syncAgyAndRoutingUi();
    refreshAutoRoutePanels();
    refreshScrollLayout();
}

void LIXTEEN_AI_SETTINGS_DIALOG::SelectCodexTierForTest(const std::string& aTier)
{
    m_selectedCodexTier = lixteen::ai::NormalizeCodexModelSlug(aTier);
    syncAgyAndRoutingUi();
    refreshAutoRoutePanels();
    refreshScrollLayout();
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::GetCodexTierForTest() const
{
    return selectedCodexTierSlug();
}

void LIXTEEN_AI_SETTINGS_DIALOG::SetCodexAutoRouteForTest(
    bool aEnable,
    const std::string& aComplexModel,
    const std::string& aComplexEffort,
    const std::string& aSimpleModel,
    const std::string& aSimpleEffort)
{
    m_config.auto_route_by_complexity = aEnable;
    if (!aComplexModel.empty()) m_config.codex_complex_model = aComplexModel;
    if (!aComplexEffort.empty()) m_config.codex_complex_effort = aComplexEffort;
    if (!aSimpleModel.empty()) m_config.codex_simple_model = aSimpleModel;
    if (!aSimpleEffort.empty()) m_config.codex_simple_effort = aSimpleEffort;
    syncAgyAndRoutingUi();
    refreshAutoRoutePanels();
    refreshScrollLayout();
}

bool LIXTEEN_AI_SETTINGS_DIALOG::IsAutoRoutePanelShownForTest() const
{
    if (m_accessMode == AccessMode::Antigravity)
    {
        return m_agyRouteCard && m_agyRouteCard->IsShownOnScreen();
    }
    if (m_accessMode == AccessMode::Codex)
    {
        return m_codexRouteCard && m_codexRouteCard->IsShownOnScreen();
    }
    return m_directRouteCard && m_directRouteCard->IsShownOnScreen();
}

bool LIXTEEN_AI_SETTINGS_DIALOG::VerifyNoClippedVisibleControlsForTest()
{
    refreshScrollLayout();
    const wxSize dlgSz = GetSize();
    if (dlgSz.x <= 0 || dlgSz.y <= 0)
    {
        return false;
    }

    const int dispIdx = wxDisplay::GetFromWindow(this);
    const wxRect workArea =
        wxDisplay(dispIdx != wxNOT_FOUND ? static_cast<unsigned>(dispIdx) : 0U).GetClientArea();
    if (workArea.GetWidth() > 0 && workArea.GetHeight() > 0 &&
        (dlgSz.x > workArea.GetWidth() || dlgSz.y > workArea.GetHeight()))
    {
        return false;
    }

    auto checkControls = [](wxWindow* w, auto& self) -> bool {
        if (!w || !w->IsShown())
        {
            return true;
        }
        if (const auto* st = dynamic_cast<const wxStaticText*>(w))
        {
            if (st->GetLabel().IsEmpty())
            {
                return true;
            }
        }
        const wxSize sz = w->GetSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return false;
        }
        for (wxWindow* child : w->GetChildren())
        {
            if (!self(child, self))
            {
                return false;
            }
        }
        return true;
    };

    wxWindow* activeRoot = nullptr;
    if (m_activePage == 1)
    {
        activeRoot = m_vaultPage;
    }
    else if (m_accessMode == AccessMode::Antigravity)
    {
        activeRoot = m_desktopPanel;
    }
    else if (m_accessMode == AccessMode::Codex)
    {
        activeRoot = m_codexPanel;
    }
    else
    {
        activeRoot = m_directPanel;
    }
    if (!checkControls(activeRoot, checkControls))
    {
        return false;
    }
    if (m_cancelBtn && (!m_cancelBtn->IsShown() || m_cancelBtn->GetSize().y <= 0))
    {
        return false;
    }
    if (m_saveRunBtn && (!m_saveRunBtn->IsShown() || m_saveRunBtn->GetSize().y <= 0))
    {
        return false;
    }
    return true;
}

