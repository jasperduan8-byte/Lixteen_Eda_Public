#include "kicad_wb/ai_settings/ai_settings_internal.h"

using namespace lixteen::wb::ai_settings_detail;

void LIXTEEN_AI_SETTINGS_DIALOG::switchTopTab(int aPageIndex)
{
    m_activePage = (aPageIndex == 1) ? 1 : 0;
    if (m_topTabSeg && m_topTabSeg->GetSelectedIndex() != m_activePage)
    {
        m_topTabSeg->SetSelectedIndex(m_activePage);
    }
    if (m_configPage)
    {
        m_configPage->Show(m_activePage == 0);
    }
    if (m_vaultPage)
    {
        m_vaultPage->Show(m_activePage == 1);
    }
    if (m_activePage == 1)
    {
        rebuildVaultList();
    }
    else
    {
        updateKeyStatusLabel();
        refreshAutoRoutePanels();
    }
    refreshScrollLayout();
}

void LIXTEEN_AI_SETTINGS_DIALOG::switchAccessMode(int aModeIndex)
{
    const int clamped = std::clamp(aModeIndex, 0, 2);
    m_accessMode      = static_cast<AccessMode>(clamped);
    if (m_accessModeSeg && m_accessModeSeg->GetSelectedIndex() != clamped)
    {
        m_accessModeSeg->SetSelectedIndex(clamped);
    }
    if (m_desktopPanel)
    {
        m_desktopPanel->Show(m_accessMode == AccessMode::Antigravity);
    }
    if (m_codexPanel)
    {
        m_codexPanel->Show(m_accessMode == AccessMode::Codex);
    }
    if (m_directPanel)
    {
        m_directPanel->Show(m_accessMode == AccessMode::DirectApi);
    }
    if (m_saveOnlyBtn)
    {
        m_saveOnlyBtn->Show(m_accessMode == AccessMode::DirectApi);
    }
    if (m_saveRunBtn)
    {
        m_saveRunBtn->SetLabel(wxString::FromUTF8(
            m_accessMode == AccessMode::DirectApi ? "保存并立即审查" : "保存并应用"));
    }
    syncAgyAndRoutingUi();
    if (m_accessMode == AccessMode::Antigravity)
    {
        refreshDesktopExeStatus();
        startAsyncAgyAuthProbe(false);
    }
    else if (m_accessMode == AccessMode::Codex)
    {
        refreshCodexCliStatus();
        startAsyncCodexAuthProbe(false);
    }
    else
    {
        updateKeyStatusLabel();
    }
    refreshAutoRoutePanels();
    refreshScrollLayout();
}

void LIXTEEN_AI_SETTINGS_DIALOG::applyDirectProviderSelection(
    lixteen::ai::AiProviderKind aProvider,
    bool aResetUrlAndModel)
{
    if (aProvider == lixteen::ai::AiProviderKind::AntigravityDesktop ||
        aProvider == lixteen::ai::AiProviderKind::CodexCli)
    {
        return;
    }
    m_directProvider = aProvider;
    if (m_providerBtn)
    {
        m_providerBtn->SetLabel(wxString::FromUTF8(std::string(lixteen::ai::ProviderName(m_directProvider))));
    }
    if (aResetUrlAndModel)
    {
        if (m_baseUrlCtrl)
        {
            m_baseUrlCtrl->SetValue(wxString::FromUTF8(DefaultBaseUrlForDirectProvider(m_directProvider)));
        }
        if (m_modelCtrl)
        {
            m_suppressModelTextEvt = true;
            m_modelCtrl->SetValue(wxString::FromUTF8(DefaultModelForDirectProvider(m_directProvider)));
            m_suppressModelTextEvt = false;
        }
        if (m_apiKeyCtrl)
        {
            m_apiKeyCtrl->Clear();
        }
        m_config.direct_complex_model = DefaultDirectComplexModelForProvider(m_directProvider);
        m_config.direct_simple_model  = DefaultDirectSimpleModelForProvider(m_directProvider);
        syncAgyAndRoutingUi();
    }
    updateKeyStatusLabel();
    refreshAutoRoutePanels();
}

void LIXTEEN_AI_SETTINGS_DIALOG::applyDirectModelSelection(
    lixteen::ai::AiProviderKind aProvider,
    const std::string& aModel,
    bool aUpdateBaseUrlIfEmptyOrProviderChanged)
{
    if (aProvider == lixteen::ai::AiProviderKind::AntigravityDesktop ||
        aProvider == lixteen::ai::AiProviderKind::CodexCli)
    {
        return;
    }
    const bool providerChanged = (m_directProvider != aProvider);
    m_directProvider           = aProvider;
    if (m_providerBtn)
    {
        m_providerBtn->SetLabel(wxString::FromUTF8(std::string(lixteen::ai::ProviderName(m_directProvider))));
    }
    if (m_baseUrlCtrl && aUpdateBaseUrlIfEmptyOrProviderChanged &&
        (providerChanged || SafeUtf8(m_baseUrlCtrl->GetValue()).empty()))
    {
        m_baseUrlCtrl->SetValue(wxString::FromUTF8(DefaultBaseUrlForDirectProvider(m_directProvider)));
    }
    if (m_modelCtrl)
    {
        m_suppressModelTextEvt = true;
        m_modelCtrl->SetValue(wxString::FromUTF8(aModel));
        m_suppressModelTextEvt = false;
    }
    if (m_apiKeyCtrl)
    {
        m_apiKeyCtrl->Clear();
    }
    updateKeyStatusLabel();
}

void LIXTEEN_AI_SETTINGS_DIALOG::showProviderMenu()
{
    if (!m_providerBtn)
    {
        return;
    }
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addProv = [&](const char* label, lixteen::ai::AiProviderKind p)
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(label);
        e.shortcutHint = wxString::FromUTF8(ProviderKeyStatusShortTag(p));
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (m_directProvider == p);
        e.action       = [this, p]() { applyDirectProviderSelection(p, true); };
        entries.push_back(std::move(e));
    };
    addProv("Google Gemini 4 (官方 API 直连)", lixteen::ai::AiProviderKind::GoogleGemini);
    addProv("DeepSeek (官方 V4.1 / V4 / R1)", lixteen::ai::AiProviderKind::DeepSeek);
    addProv("OpenAI 兼容接口 (OpenAI / Ollama / vLLM)", lixteen::ai::AiProviderKind::OpenAiCompatible);
    addProv("Anthropic Claude (/v1/messages)", lixteen::ai::AiProviderKind::AnthropicClaude);
    lixteen::wb::ShowLixteenPopupMenu(m_providerBtn, entries);
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::promptCustomModelSlugDialog(
    const std::string& aInitialValue,
    const std::string& aTitleZh)
{
    wxDialog dlg(this, wxID_ANY, wxString::FromUTF8(aTitleZh),
                 wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, m_darkTheme);
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_darkTheme);
    dlg.SetBackgroundColour(pal.chromeBg);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* hint = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8(aTitleZh));
    hint->SetBackgroundColour(pal.chromeBg);
    hint->SetForegroundColour(pal.textPrimary);
    root->Add(hint, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    auto* wrap = new lixteen::wb::MacCardPanel(&dlg, 7);
    wrap->SetCardColours(pal.inputBg, pal.accent);
    auto* wrapSz = new wxBoxSizer(wxHORIZONTAL);
    auto* input  = new wxTextCtrl(wrap, wxID_ANY, wxString::FromUTF8(aInitialValue),
                                  wxDefaultPosition, FromDIP(wxSize(360, -1)),
                                  wxBORDER_NONE | wxTE_PROCESS_ENTER);
    input->SetBackgroundColour(pal.inputBg);
    input->SetForegroundColour(pal.textPrimary);
    wrapSz->Add(input, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
    wrap->SetSizer(wrapSz);
    wrap->SetMinSize(FromDIP(wxSize(380, 30)));
    root->Add(wrap, 0, wxEXPAND | wxALL, FromDIP(12));

    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    btnRow->AddStretchSpacer(1);
    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->ApplyTheme(m_darkTheme);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    btnRow->Add(cancelBtn, 0, wxRIGHT, FromDIP(6));

    auto* okBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("确定"),
        lixteen::wb::MacIconId::Save, lixteen::wb::MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(28);
    okBtn->ApplyTheme(m_darkTheme);
    okBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    input->Bind(wxEVT_TEXT_ENTER, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    btnRow->Add(okBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    dlg.SetSizerAndFit(root);
    dlg.CentreOnParent();
    input->SetFocus();
    input->SetSelection(-1, -1);
    if (dlg.ShowModal() == wxID_OK)
    {
        return TrimAsciiStr(SafeUtf8(input->GetValue()));
    }
    return {};
}

void LIXTEEN_AI_SETTINGS_DIALOG::refreshModelsOnlineClicked()
{
    if (m_modelsRefreshing)
    {
        return;
    }
    const std::string modelNow = currentDirectModel();
    std::string key;
    if (m_apiKeyCtrl)
    {
        key = TrimAsciiStr(SafeUtf8(m_apiKeyCtrl->GetValue()));
    }
    if (key.empty())
    {
        (void)lixteen::ai::LoadApiKeyForProvider(m_directProvider, key, true);
    }
    if (key.empty())
    {
        if (m_keyStatusLabel)
        {
            m_keyStatusLabel->SetLabel(wxString::FromUTF8("请先填入或保存当前接口的 API Key，再点“刷新列表”。"));
        }
        return;
    }

    lixteen::ai::AiEndpointConfig qCfg = m_config;
    qCfg.provider = m_directProvider;
    qCfg.base_url = m_baseUrlCtrl ? TrimAsciiStr(SafeUtf8(m_baseUrlCtrl->GetValue()))
                                  : DefaultBaseUrlForDirectProvider(m_directProvider);
    qCfg.model    = modelNow;

    m_modelsRefreshing = true;
    if (m_refreshModelsBtn)
    {
        m_refreshModelsBtn->SetLabel(wxString::FromUTF8("刷新中..."));
        m_refreshModelsBtn->Enable(false);
    }
    if (m_keyStatusLabel)
    {
        m_keyStatusLabel->SetLabel(wxString::FromUTF8("正在从服务商 /models 接口获取可用模型..."));
    }

    std::weak_ptr<std::atomic<bool>> aliveWeak = m_dialogAlive;
    std::thread([this, aliveWeak, qCfg, key = std::move(key)]() mutable
    {
        const auto res = lixteen::ai::FetchProviderModels(
            qCfg, key, LixteenLibCurlHttpTransport, nullptr, 15);
        std::fill(key.begin(), key.end(), '\0');
        if (res.ok && !res.models.empty())
        {
            (void)lixteen::ai::SaveCachedProviderModels(qCfg.provider, qCfg.base_url, res.models);
        }
        wxTheApp->CallAfter([this, aliveWeak, res]()
        {
            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load())
            {
                return;
            }
            m_modelsRefreshing = false;
            if (m_refreshModelsBtn)
            {
                m_refreshModelsBtn->SetLabel(wxString::FromUTF8("刷新列表"));
                m_refreshModelsBtn->Enable(true);
            }
            if (res.ok)
            {
                if (m_keyStatusLabel)
                {
                    m_keyStatusLabel->SetLabel(wxString::FromUTF8(
                        "已实时获取 " + std::to_string(res.models.size()) + " 个可用模型，请点击“选模型”选用。"));
                }
                showModelPresetsMenu();
            }
            else if (m_keyStatusLabel)
            {
                m_keyStatusLabel->SetLabel(wxString::FromUTF8(
                    "在线拉取失败: " + (res.error_message.empty() ? std::string("请检查网络或密钥") : res.error_message)));
            }
        });
    }).detach();
}

void LIXTEEN_AI_SETTINGS_DIALOG::showModelPresetsMenu()
{
    if (!m_modelPresetsBtn)
    {
        return;
    }
    const std::string curModel = currentDirectModel();
    std::vector<lixteen::wb::LixteenMenuEntry> entries;

    auto addHeader = [&](const char* title)
    {
        lixteen::wb::LixteenMenuEntry hdr;
        hdr.kind  = lixteen::wb::LixteenMenuEntry::Kind::SectionHeader;
        hdr.label = wxString::FromUTF8(title);
        entries.push_back(std::move(hdr));
    };
    auto addSep = [&]()
    {
        lixteen::wb::LixteenMenuEntry sep;
        sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));
    };

    {
        lixteen::wb::LixteenMenuEntry refE;
        refE.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        refE.label  = wxString::FromUTF8("↻ 联网刷新当前接口可用模型 (/models)...");
        refE.action = [this]() { refreshModelsOnlineClicked(); };
        entries.push_back(std::move(refE));

        lixteen::wb::LixteenMenuEntry customE;
        customE.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        customE.label  = wxString::FromUTF8("✎ 输入自定义模型 ID...");
        customE.action = [this, curModel]() {
            const std::string slug = promptCustomModelSlugDialog(
                curModel, "输入模型 ID（如 deepseek-chat / gpt-6.3 / claude-sonnet-4）");
            if (!slug.empty())
            {
                applyDirectModelSelection(m_directProvider, slug, false);
                refreshAutoRoutePanels();
                refreshScrollLayout();
            }
        };
        entries.push_back(std::move(customE));
        addSep();
    }

    const std::string curUrl = m_baseUrlCtrl
                                   ? TrimAsciiStr(SafeUtf8(m_baseUrlCtrl->GetValue()))
                                   : DefaultBaseUrlForDirectProvider(m_directProvider);
    const auto liveCached = lixteen::ai::LoadCachedProviderModels(m_directProvider, curUrl);
    if (!liveCached.empty())
    {
        addHeader("当前 API Key 实时模型列表");
        const std::size_t maxLive = std::min<std::size_t>(liveCached.size(), 18);
        for (std::size_t i = 0; i < maxLive; ++i)
        {
            const auto& dm = liveCached[i];
            lixteen::wb::LixteenMenuEntry e;
            e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
            e.label        = wxString::FromUTF8(dm.display_name.empty() ? dm.id : dm.display_name);
            e.shortcutHint = wxString::FromUTF8("在线");
            e.radio        = true;
            e.checkable    = true;
            e.checked      = (curModel == dm.id);
            e.action       = [this, prov = m_directProvider, m = dm.id]() {
                applyDirectModelSelection(prov, m, false);
                refreshAutoRoutePanels();
                refreshScrollLayout();
            };
            entries.push_back(std::move(e));
        }
        addSep();
    }

    auto addPreset = [&](const CuratedModelPreset& p)
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(p.display_name);
        e.shortcutHint = wxString::FromUTF8((p.hint && *p.hint) ? p.hint : "");
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (m_directProvider == p.provider && curModel == p.model_id);
        e.action       = [this, prov = p.provider, m = std::string(p.model_id)]()
        {
            applyDirectModelSelection(prov, m, false);
            refreshAutoRoutePanels();
            refreshScrollLayout();
        };
        entries.push_back(std::move(e));
    };

    const std::string provName = std::string(lixteen::ai::ProviderName(m_directProvider));
    addHeader((provName + " · 可用模型（" + ProviderKeyStatusShortTag(m_directProvider) + "）").c_str());
    {
        lixteen::wb::LixteenMenuEntry autoE;
        autoE.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        autoE.label        = wxString::FromUTF8("智能自动（仅在 " + provName + " 内切换）");
        autoE.shortcutHint = wxString::FromUTF8("自动");
        autoE.radio        = true;
        autoE.checkable    = true;
        autoE.checked      = (curModel == "auto" || curModel.empty());
        autoE.action       = [this]()
        {
            m_config.direct_complex_model = DefaultDirectComplexModelForProvider(m_directProvider);
            m_config.direct_simple_model  = DefaultDirectSimpleModelForProvider(m_directProvider);
            applyDirectModelSelection(m_directProvider, "auto", false);
            syncAgyAndRoutingUi();
            refreshAutoRoutePanels();
            refreshScrollLayout();
        };
        entries.push_back(std::move(autoE));
    }
    for (const auto& cm : kCuratedModels)
    {
        if (cm.provider != m_directProvider)
        {
            continue;
        }
        addPreset(cm);
    }

    lixteen::wb::ShowLixteenPopupMenu(m_modelPresetsBtn, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showEffortMenu()
{
    if (!m_effortBtn)
    {
        return;
    }
    const std::string curModel  = currentDirectModel();
    const bool        isOpenAi  = lixteen::ai::IsOpenAiOrCodexModel(m_directProvider, curModel);
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addEff = [&](const std::string& lbl, const std::string& val, const std::string& hint = {})
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(lbl);
        e.shortcutHint = wxString::FromUTF8(hint);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (m_config.reasoning_effort == val);
        e.action       = [this, val]()
        {
            m_config.reasoning_effort = val;
            syncOptionButtonLabels();
        };
        entries.push_back(std::move(e));
    };
    if (isOpenAi)
    {
        for (const auto& eff : lixteen::ai::SupportedCodexReasoningEfforts(curModel))
        {
            addEff(lixteen::ai::FormatOpenAiEffortLabel(eff, false), eff, eff);
        }
    }
    else
    {
        addEff("轻量 · 极速响应 (low)", "low", "low");
        addEff("均衡 · 日常工程 (medium)", "medium", "medium");
        addEff("深度 · 推荐默认 (high)", "high", "high");
        addEff("超深 · 极限推理 (xhigh · Auto/Neon/Hydrogen)", "xhigh", "xhigh");
    }
    lixteen::wb::ShowLixteenPopupMenu(m_effortBtn, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showAgyPlanMenu()
{
    if (!m_agyPlanBtn)
    {
        return;
    }
    const std::string curSlug = selectedAgyTierSlug();
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addItem = [&](const char* lbl, const char* slug, const char* hint) {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(lbl);
        e.shortcutHint = wxString::FromUTF8(hint);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (curSlug == slug);
        const std::string slugCopy(slug);
        e.action       = [this, slugCopy]() {
            m_selectedAgyTier = slugCopy;
            syncAgyAndRoutingUi();
            refreshAutoRoutePanels();
            refreshScrollLayout();
        };
        entries.push_back(std::move(e));
    };
    addItem("智能自动推荐 (按复杂度与深度分流)", "auto", "自动");
    addItem("免费/Plus · 极速秒回 (Gemini 4 Hydrogen)", "gemini-4-hydrogen", "Free/Plus");
    addItem("Pro/Ultra · 均衡高速 (Gemini 4 Neon)", "gemini-4-neon", "Pro/Ultra");
    addItem("Pro/Ultra · 旗舰深度 (Gemini 4 Carbon)", "gemini-4-carbon", "Pro/Ultra");
    addItem("Pro/Ultra · 双模协同 (Orchestrator (Neon))", "orchestrator-neon", "双模协同");
    addItem("Pro/Ultra · Claude 推理 (claude-sonnet-5-5)", "claude-sonnet-5-5", "Pro/Ultra");
    addItem("Enterprise · 前沿专享 (Gemini 4 Argon)", "gemini-4-argon", "Enterprise");
    {
        lixteen::wb::LixteenMenuEntry customE;
        customE.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        customE.label  = wxString::FromUTF8("✎ 输入自定义 Antigravity 模型 ID...");
        customE.action = [this, curSlug]() {
            const std::string slug = promptCustomModelSlugDialog(curSlug, "输入 Antigravity 模型 ID");
            if (!slug.empty())
            {
                m_selectedAgyTier = slug;
                syncAgyAndRoutingUi();
                refreshAutoRoutePanels();
                refreshScrollLayout();
            }
        };
        entries.push_back(std::move(customE));
    }
    lixteen::wb::ShowLixteenPopupMenu(m_agyPlanBtn, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showAgyModelMenuForTarget(bool aComplexRow)
{
    lixteen::wb::MacToolbarButton* anchor = aComplexRow ? m_agyComplexModelBtn : m_agySimpleModelBtn;
    if (!anchor)
    {
        return;
    }
    std::string& targetModel = aComplexRow ? m_config.agy_complex_model : m_config.agy_simple_model;
    const std::string curSlug = lixteen::ai::NormalizeAntigravityModelSlug(targetModel);
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addItem = [&](const char* lbl, const char* slug, const char* hint) {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(lbl);
        e.shortcutHint = wxString::FromUTF8(hint);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (curSlug == slug);
        const std::string slugCopy(slug);
        e.action       = [this, aComplexRow, slugCopy]() {
            if (aComplexRow)
            {
                m_config.agy_complex_model = slugCopy;
            }
            else
            {
                m_config.agy_simple_model = slugCopy;
            }
            syncAgyAndRoutingUi();
        };
        entries.push_back(std::move(e));
    };
    addItem("免费/Plus · 极速秒回 (Gemini 4 Hydrogen)", "gemini-4-hydrogen", "Free/Plus");
    addItem("Pro/Ultra · 均衡高速 (Gemini 4 Neon)", "gemini-4-neon", "Pro/Ultra");
    addItem("Pro/Ultra · 旗舰深度 (Gemini 4 Carbon)", "gemini-4-carbon", "Pro/Ultra");
    addItem("Pro/Ultra · 双模协同 (Orchestrator (Neon))", "orchestrator-neon", "双模");
    addItem("Pro/Ultra · Claude 推理 (claude-sonnet-5-5)", "claude-sonnet-5-5", "Claude");
    addItem("Enterprise · 前沿专享 (Gemini 4 Argon)", "gemini-4-argon", "Enterprise");
    lixteen::wb::ShowLixteenPopupMenu(anchor, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showAgyEffortMenuForTarget(bool aComplexRow)
{
    lixteen::wb::MacToolbarButton* anchor = aComplexRow ? m_agyComplexEffortBtn : m_agySimpleEffortBtn;
    if (!anchor)
    {
        return;
    }
    const std::string& targetModel  = aComplexRow ? m_config.agy_complex_model : m_config.agy_simple_model;
    const std::string& targetEffort = aComplexRow ? m_config.agy_complex_effort : m_config.agy_simple_effort;
    const std::string  effNorm      = lixteen::ai::NormalizeAntigravityCliEffort(targetEffort, targetModel);
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addEff = [&](const char* lbl, const char* val) {
        lixteen::wb::LixteenMenuEntry e;
        e.kind      = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label     = wxString::FromUTF8(lbl);
        e.radio     = true;
        e.checkable = true;
        e.checked   = (effNorm == val);
        const std::string v(val);
        e.action    = [this, aComplexRow, v]() {
            if (aComplexRow)
            {
                m_config.agy_complex_effort = v;
            }
            else
            {
                m_config.agy_simple_effort = v;
            }
            syncAgyAndRoutingUi();
        };
        entries.push_back(std::move(e));
    };
    addEff("轻量 (low)", "low");
    addEff("均衡 (medium)", "medium");
    addEff("深度 (high)", "high");
    addEff("超深 (xhigh · Neon/Hydrogen)", "xhigh");
    lixteen::wb::ShowLixteenPopupMenu(anchor, entries);
}

namespace
{
std::string CodexModelHintTag(const lixteen::ai::DiscoveredModelInfo& aDm, std::size_t aIdx)
{
    const std::string low = lixteen::util::ToLowerAscii(aDm.id);
    if (aIdx == 0 || low == "gpt-6.3-astra")
    {
        return "最新旗舰";
    }
    if (low.find("sol") != std::string::npos)
    {
        return "高速均衡";
    }
    if (low.find("luna") != std::string::npos)
    {
        return "轻量极速";
    }
    return "本地CLI";
}

std::string CodexModelDisplayLabel(const lixteen::ai::DiscoveredModelInfo& aDm)
{
    if (!aDm.display_name.empty() && aDm.display_name != aDm.id)
    {
        if (aDm.display_name.find(aDm.id) != std::string::npos)
        {
            return aDm.display_name;
        }
        return aDm.display_name + " (" + aDm.id + ")";
    }
    return lixteen::ai::FormatCodexPlanAndSpeedLabel(aDm.id, false);
}
}  // namespace

void LIXTEEN_AI_SETTINGS_DIALOG::showCodexPlanMenu()
{
    if (!m_codexPlanBtn)
    {
        return;
    }
    const std::string curSlug = selectedCodexTierSlug();
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addItem = [&](const std::string& lbl, const std::string& slug, const std::string& hint) {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(lbl);
        e.shortcutHint = wxString::FromUTF8(hint);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (curSlug == slug);
        e.action       = [this, slug]() {
            m_selectedCodexTier = slug;
            syncAgyAndRoutingUi();
            refreshAutoRoutePanels();
            refreshScrollLayout();
        };
        entries.push_back(std::move(e));
    };
    addItem("智能自动推荐 (按复杂度与深度分流)", "auto", "自动");

    const auto localModels = lixteen::ai::DiscoverLocalCliModels(lixteen::ai::AiProviderKind::CodexCli);
    for (std::size_t i = 0; i < localModels.size(); ++i)
    {
        const auto& dm = localModels[i];
        if (dm.id == "auto")
        {
            continue;
        }
        addItem(CodexModelDisplayLabel(dm), dm.id, CodexModelHintTag(dm, i));
    }

    {
        lixteen::wb::LixteenMenuEntry sep;
        sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));

        lixteen::wb::LixteenMenuEntry customE;
        customE.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        customE.label        = wxString::FromUTF8("✎ 输入自定义 Codex / GPT 模型 ID...");
        customE.shortcutHint = wxString::FromUTF8("自定义");
        customE.action       = [this, curSlug]() {
            const std::string slug = promptCustomModelSlugDialog(curSlug, "输入 Codex 模型 ID（如 gpt-6.3-astra）");
            if (!slug.empty())
            {
                m_selectedCodexTier = slug;
                syncAgyAndRoutingUi();
                refreshAutoRoutePanels();
                refreshScrollLayout();
            }
        };
        entries.push_back(std::move(customE));
    }
    lixteen::wb::ShowLixteenPopupMenu(m_codexPlanBtn, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showCodexModelMenuForTarget(bool aComplexRow)
{
    lixteen::wb::MacToolbarButton* anchor = aComplexRow ? m_codexComplexModelBtn : m_codexSimpleModelBtn;
    if (!anchor)
    {
        return;
    }
    const std::string& targetModel = aComplexRow ? m_config.codex_complex_model : m_config.codex_simple_model;
    const std::string  curSlug     = lixteen::ai::NormalizeCodexModelSlug(targetModel);
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addItem = [&](const std::string& lbl, const std::string& slug, const std::string& hint) {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(lbl);
        e.shortcutHint = wxString::FromUTF8(hint);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (curSlug == slug);
        e.action       = [this, aComplexRow, slug]() {
            if (aComplexRow)
            {
                m_config.codex_complex_model = slug;
                m_config.codex_complex_effort =
                    lixteen::ai::NormalizeCodexCliEffort(m_config.codex_complex_effort, slug);
            }
            else
            {
                m_config.codex_simple_model = slug;
                m_config.codex_simple_effort =
                    lixteen::ai::NormalizeCodexCliEffort(m_config.codex_simple_effort, slug);
            }
            syncAgyAndRoutingUi();
        };
        entries.push_back(std::move(e));
    };

    const auto localModels = lixteen::ai::DiscoverLocalCliModels(lixteen::ai::AiProviderKind::CodexCli);
    for (std::size_t i = 0; i < localModels.size(); ++i)
    {
        const auto& dm = localModels[i];
        if (dm.id == "auto")
        {
            continue;
        }
        addItem(CodexModelDisplayLabel(dm), dm.id, CodexModelHintTag(dm, i));
    }

    {
        lixteen::wb::LixteenMenuEntry sep;
        sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));

        lixteen::wb::LixteenMenuEntry customE;
        customE.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        customE.label        = wxString::FromUTF8("✎ 输入自定义 Codex / GPT 模型 ID...");
        customE.shortcutHint = wxString::FromUTF8("自定义");
        customE.action       = [this, aComplexRow, curSlug]() {
            const std::string slug = promptCustomModelSlugDialog(curSlug, "输入目标分流 Codex 模型 ID（如 gpt-6.3-astra）");
            if (!slug.empty())
            {
                if (aComplexRow)
                {
                    m_config.codex_complex_model = slug;
                    m_config.codex_complex_effort =
                        lixteen::ai::NormalizeCodexCliEffort(m_config.codex_complex_effort, slug);
                }
                else
                {
                    m_config.codex_simple_model = slug;
                    m_config.codex_simple_effort =
                        lixteen::ai::NormalizeCodexCliEffort(m_config.codex_simple_effort, slug);
                }
                syncAgyAndRoutingUi();
            }
        };
        entries.push_back(std::move(customE));
    }
    lixteen::wb::ShowLixteenPopupMenu(anchor, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showCodexEffortMenuForTarget(bool aComplexRow)
{
    lixteen::wb::MacToolbarButton* anchor = aComplexRow ? m_codexComplexEffortBtn : m_codexSimpleEffortBtn;
    if (!anchor)
    {
        return;
    }
    const std::string& targetModel  = aComplexRow ? m_config.codex_complex_model : m_config.codex_simple_model;
    const std::string& targetEffort = aComplexRow ? m_config.codex_complex_effort : m_config.codex_simple_effort;
    const std::string  effNorm      = lixteen::ai::NormalizeCodexCliEffort(targetEffort, targetModel);
    const auto         supported    = lixteen::ai::SupportedCodexReasoningEfforts(targetModel);
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    for (const auto& val : supported)
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(lixteen::ai::FormatOpenAiEffortLabel(val, false));
        e.shortcutHint = wxString::FromUTF8(val == "persistent" ? "6.3 专属" : val);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (effNorm == val);
        e.action       = [this, aComplexRow, val]() {
            if (aComplexRow)
            {
                m_config.codex_complex_effort = val;
            }
            else
            {
                m_config.codex_simple_effort = val;
            }
            syncAgyAndRoutingUi();
        };
        entries.push_back(std::move(e));
    }
    lixteen::wb::ShowLixteenPopupMenu(anchor, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showDirectModelMenuForTarget(bool aComplexRow)
{
    lixteen::wb::MacToolbarButton* anchor = aComplexRow ? m_directComplexModelBtn : m_directSimpleModelBtn;
    if (!anchor)
    {
        return;
    }
    const std::string curModel = aComplexRow ? m_config.direct_complex_model : m_config.direct_simple_model;
    std::vector<lixteen::wb::LixteenMenuEntry> entries;

    {
        lixteen::wb::LixteenMenuEntry customE;
        customE.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        customE.label  = wxString::FromUTF8("✎ 输入自定义模型 ID...");
        customE.action = [this, aComplexRow, curModel]() {
            const std::string slug = promptCustomModelSlugDialog(curModel, "输入目标分流模型 ID");
            if (!slug.empty())
            {
                if (aComplexRow) m_config.direct_complex_model = slug;
                else m_config.direct_simple_model = slug;
                syncAgyAndRoutingUi();
            }
        };
        entries.push_back(std::move(customE));
    }

    const std::string curUrl = m_baseUrlCtrl
                                   ? TrimAsciiStr(SafeUtf8(m_baseUrlCtrl->GetValue()))
                                   : DefaultBaseUrlForDirectProvider(m_directProvider);
    for (const auto& dm : lixteen::ai::LoadCachedProviderModels(m_directProvider, curUrl))
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(dm.id);
        e.shortcutHint = wxString::FromUTF8("在线");
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (curModel == dm.id);
        e.action       = [this, aComplexRow, mCopy = dm.id]() {
            if (aComplexRow) m_config.direct_complex_model = mCopy;
            else m_config.direct_simple_model = mCopy;
            syncAgyAndRoutingUi();
        };
        entries.push_back(std::move(e));
    }

    for (const auto& cm : kCuratedModels)
    {
        if (cm.provider != m_directProvider || std::string_view(cm.model_id) == "auto")
        {
            continue;
        }
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(cm.display_name);
        e.shortcutHint = wxString::FromUTF8((cm.hint && *cm.hint) ? cm.hint : "");
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (curModel == cm.model_id);
        const std::string mCopy(cm.model_id);
        e.action       = [this, aComplexRow, mCopy]() {
            if (aComplexRow)
            {
                m_config.direct_complex_model = mCopy;
            }
            else
            {
                m_config.direct_simple_model = mCopy;
            }
            syncAgyAndRoutingUi();
        };
        entries.push_back(std::move(e));
    }
    lixteen::wb::ShowLixteenPopupMenu(anchor, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showDirectEffortMenuForTarget(bool aComplexRow)
{
    lixteen::wb::MacToolbarButton* anchor = aComplexRow ? m_directComplexEffortBtn : m_directSimpleEffortBtn;
    if (!anchor)
    {
        return;
    }
    const std::string& targetModel = aComplexRow ? m_config.direct_complex_model : m_config.direct_simple_model;
    const std::string& curEff      = aComplexRow ? m_config.direct_complex_effort : m_config.direct_simple_effort;
    const bool         isOpenAi    = lixteen::ai::IsOpenAiOrCodexModel(m_directProvider, targetModel);
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addEff = [&](const std::string& lbl, const std::string& val, const std::string& hint = {}) {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(lbl);
        e.shortcutHint = wxString::FromUTF8(hint);
        e.radio        = true;
        e.checkable    = true;
        e.checked      = (curEff == val);
        e.action       = [this, aComplexRow, val]() {
            if (aComplexRow)
            {
                m_config.direct_complex_effort = val;
            }
            else
            {
                m_config.direct_simple_effort = val;
            }
            syncAgyAndRoutingUi();
        };
        entries.push_back(std::move(e));
    };
    if (isOpenAi)
    {
        for (const auto& eff : lixteen::ai::SupportedCodexReasoningEfforts(targetModel))
        {
            addEff(lixteen::ai::FormatOpenAiEffortLabel(eff, false), eff, eff);
        }
    }
    else
    {
        addEff("轻量 (low)", "low", "low");
        addEff("均衡 (medium)", "medium", "medium");
        addEff("深度 (high)", "high", "high");
        addEff("超深 (xhigh · Neon/Hydrogen)", "xhigh", "xhigh");
    }
    lixteen::wb::ShowLixteenPopupMenu(anchor, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showExecModeMenu()
{
    if (!m_execModeBtn)
    {
        return;
    }
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    auto addMode = [&](const char* lbl, bool autonomous)
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind      = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label     = wxString::FromUTF8(lbl);
        e.radio     = true;
        e.checkable = true;
        e.checked   = (m_config.autonomous_mode == autonomous);
        e.action    = [this, autonomous]()
        {
            m_config.autonomous_mode = autonomous;
            syncOptionButtonLabels();
        };
        entries.push_back(std::move(e));
    };
    addMode("连续执行 (推荐)", true);
    addMode("关键操作前分步确认", false);
    lixteen::wb::ShowLixteenPopupMenu(m_execModeBtn, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::showRoundsMenu()
{
    if (!m_roundsBtn)
    {
        return;
    }
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    for (const int n : {0, 16, 32, 64, 128})
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind      = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label     = wxString::FromUTF8(n <= 0 ? "不限步数 (推荐)" : (std::to_string(n) + " 步"));
        e.radio     = true;
        e.checkable = true;
        e.checked   = (n <= 0) ? (m_config.max_tool_rounds <= 0) : (m_config.max_tool_rounds == n);
        e.action    = [this, n]()
        {
            m_config.max_tool_rounds = n;
            syncOptionButtonLabels();
        };
        entries.push_back(std::move(e));
    }
    lixteen::wb::ShowLixteenPopupMenu(m_roundsBtn, entries);
}

void LIXTEEN_AI_SETTINGS_DIALOG::syncOptionButtonLabels()
{
    if (m_effortBtn)
    {
        const std::string curModel = currentDirectModel();
        m_effortBtn->SetLabel(wxString::FromUTF8(
            "思考: " + EffortLabelForProvider(m_directProvider, curModel, m_config.reasoning_effort)));
    }
    if (m_execModeBtn)
    {
        m_execModeBtn->SetLabel(wxString::FromUTF8(m_config.autonomous_mode ? "连续执行" : "分步确认"));
    }
    if (m_roundsBtn)
    {
        m_roundsBtn->SetLabel(wxString::FromUTF8(
            m_config.max_tool_rounds <= 0
                ? "不限步数"
                : (std::to_string(std::clamp(m_config.max_tool_rounds, 1, 999)) + " 步")));
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::syncRefWebCardUi()
{
    if (m_webSearchToggleBtn)
    {
        m_webSearchToggleBtn->SetVariant(m_config.enable_web_search
                                             ? lixteen::wb::MacButtonVariant::TintedAccent
                                             : lixteen::wb::MacButtonVariant::QuickChip);
        m_webSearchToggleBtn->SetLabel(wxString::FromUTF8(
            m_config.enable_web_search ? "联网搜索: 开启" : "联网搜索: 关闭"));
        m_webSearchToggleBtn->ApplyTheme(m_darkTheme);
    }
    if (m_fileReadTrustToggleBtn)
    {
        m_fileReadTrustToggleBtn->SetVariant(m_config.ai_file_read_trust_all
                                                 ? lixteen::wb::MacButtonVariant::TintedAccent
                                                 : lixteen::wb::MacButtonVariant::QuickChip);
        m_fileReadTrustToggleBtn->SetLabel(wxString::FromUTF8(
            m_config.ai_file_read_trust_all ? "AI 读取本地文件: 完全信任" : "AI 读取本地文件: 需审批"));
        m_fileReadTrustToggleBtn->ApplyTheme(m_darkTheme);
    }
    if (m_cliAutonomyToggleBtn)
    {
        m_cliAutonomyToggleBtn->SetVariant(m_config.allow_unrestricted_cli_autonomy
                                               ? lixteen::wb::MacButtonVariant::TintedAccent
                                               : lixteen::wb::MacButtonVariant::QuickChip);
        m_cliAutonomyToggleBtn->SetLabel(wxString::FromUTF8(
            m_config.allow_unrestricted_cli_autonomy ? "外部 CLI: 免审批（危险）" : "外部 CLI: 沙箱模式"));
        m_cliAutonomyToggleBtn->ApplyTheme(m_darkTheme);
    }
    if (m_refListLabel)
    {
        const auto trustedRoots = lixteen::workspace::ListAiReadableTrustedRoots();
        std::string srvNote;
        if (!trustedRoots.empty())
        {
            srvNote = " | 已授权可信服务器/Git 目录: " + std::to_string(trustedRoots.size()) + " 项";
        }
        if (m_config.reference_sources.empty())
        {
            m_refListLabel->SetLabel(wxString::FromUTF8(
                "未添加参考资料（支持参考文件夹[递归子目录] / 原厂PDF / .kicad_sch / 网址）" + srvNote));
        }
        else
        {
            std::string txt = "已引用 " + std::to_string(m_config.reference_sources.size()) + " 项: ";
            const std::size_t showN = std::min<std::size_t>(m_config.reference_sources.size(), 4);
            for (std::size_t i = 0; i < showN; ++i)
            {
                if (i > 0) txt += " | ";
                txt += m_config.reference_sources[i];
            }
            if (m_config.reference_sources.size() > showN)
            {
                txt += " ...";
            }
            txt += srvNote;
            m_refListLabel->SetLabel(wxString::FromUTF8(txt));
        }
    }
    if (m_promptPackLabel)
    {
        const auto pack = lixteen::ai::LoadReviewPromptBundle();
        std::string srcZh = "内置基线";
        if (pack.source_label == "user_override")
        {
            srcZh = "用户定制目录 (全量覆盖)";
        }
        else if (pack.source_label == "user_override(partial)")
        {
            srcZh = "用户定制目录 (部分覆盖)";
        }
        else if (pack.source_label == "bundled_assets")
        {
            srcZh = "软件内置 .md 知识库";
        }
        m_promptPackLabel->SetLabel(wxString::FromUTF8(
            "审查提示词库 v" + pack.version + " · 当前生效: " + srcZh + "（修改 .md 即时生效）"));
    }
    if (m_mcpPromptPackLabel)
    {
        const auto mcpPack = lixteen::agent::LoadMcpPromptBundle();
        std::string srcZh  = "内置基线";
        if (mcpPack.source_label == "user_override")
        {
            srcZh = "用户定制目录 (全量覆盖)";
        }
        else if (mcpPack.source_label == "user_override(partial)")
        {
            srcZh = "用户定制目录 (部分覆盖)";
        }
        else if (mcpPack.source_label == "bundled_assets")
        {
            srcZh = "软件内置 .md 模板";
        }
        m_mcpPromptPackLabel->SetLabel(wxString::FromUTF8(
            "MCP 规范模板 v" + mcpPack.version + " · " + srcZh + " · " +
            std::to_string(mcpPack.skill_references.size()) + " 个参考模块"));
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::syncAgyAndRoutingUi()
{
    const std::string slug = selectedAgyTierSlug();
    if (m_agyPlanBtn)
    {
        m_agyPlanBtn->SetLabel(
            wxString::FromUTF8(lixteen::ai::FormatAntigravityPlanAndSpeedLabel(slug, false)));
    }
    if (m_agyEffortSeg)
    {
        const bool isOrch = (slug.find("orchestrator") != std::string::npos);
        m_agyEffortSeg->Enable(!isOrch);
        m_agyEffortSeg->SetSelectedIndex(EffortSegmentIndex(m_config.reasoning_effort));
        if (m_agyEffortNoteLbl)
        {
            if (isOrch)
            {
                m_agyEffortNoteLbl->SetLabel(wxString::FromUTF8("双模自动调节"));
            }
            else if (slug == "gemini-4-carbon" && m_config.reasoning_effort == "xhigh")
            {
                m_agyEffortNoteLbl->SetLabel(wxString::FromUTF8("Carbon 上限高(high)"));
            }
            else
            {
                m_agyEffortNoteLbl->SetLabel(wxEmptyString);
            }
        }
    }
    if (m_agyAutoRouteBtn)
    {
        m_agyAutoRouteBtn->SetVariant(m_config.auto_route_by_complexity
                                          ? lixteen::wb::MacButtonVariant::TintedAccent
                                          : lixteen::wb::MacButtonVariant::QuickChip);
        m_agyAutoRouteBtn->SetLabel(wxString::FromUTF8(m_config.auto_route_by_complexity ? "已开启" : "已关闭"));
        m_agyAutoRouteBtn->ApplyTheme(m_darkTheme);
    }
    if (m_directAutoRouteBtn)
    {
        m_directAutoRouteBtn->SetVariant(m_config.auto_route_by_complexity
                                             ? lixteen::wb::MacButtonVariant::TintedAccent
                                             : lixteen::wb::MacButtonVariant::QuickChip);
        m_directAutoRouteBtn->SetLabel(wxString::FromUTF8(m_config.auto_route_by_complexity ? "已开启" : "已关闭"));
        m_directAutoRouteBtn->ApplyTheme(m_darkTheme);
    }
    if (m_agyComplexModelBtn)
    {
        m_agyComplexModelBtn->SetLabel(wxString::FromUTF8(
            lixteen::ai::FormatAntigravityPlanAndSpeedLabel(m_config.agy_complex_model, true)));
    }
    if (m_agyComplexEffortBtn)
    {
        const std::string eff = lixteen::ai::NormalizeAntigravityCliEffort(
            m_config.agy_complex_effort, m_config.agy_complex_model);
        m_agyComplexEffortBtn->SetLabel(wxString::FromUTF8(
            eff.empty() ? "自动" : (EffortShortLabelZh(eff) + " · " + eff)));
        m_agyComplexEffortBtn->Enable(!eff.empty());
    }
    if (m_agySimpleModelBtn)
    {
        m_agySimpleModelBtn->SetLabel(wxString::FromUTF8(
            lixteen::ai::FormatAntigravityPlanAndSpeedLabel(m_config.agy_simple_model, true)));
    }
    if (m_agySimpleEffortBtn)
    {
        const std::string eff = lixteen::ai::NormalizeAntigravityCliEffort(
            m_config.agy_simple_effort, m_config.agy_simple_model);
        m_agySimpleEffortBtn->SetLabel(wxString::FromUTF8(
            eff.empty() ? "自动" : (EffortShortLabelZh(eff) + " · " + eff)));
        m_agySimpleEffortBtn->Enable(!eff.empty());
    }
    auto matchesDirectProvider = [this](const std::string& aModelId) -> bool {
        if (aModelId.empty() || aModelId == "auto")
            return false;
        std::string low = aModelId;
        std::transform(low.begin(), low.end(), low.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (m_directProvider == lixteen::ai::AiProviderKind::DeepSeek)
            return low.rfind("deepseek", 0) == 0;
        if (m_directProvider == lixteen::ai::AiProviderKind::GoogleGemini)
            return low.rfind("gemini", 0) == 0 || low.rfind("models/gemini", 0) == 0;
        if (m_directProvider == lixteen::ai::AiProviderKind::AnthropicClaude)
            return low.rfind("claude", 0) == 0;
        return true;
    };
    if (!matchesDirectProvider(m_config.direct_complex_model))
    {
        m_config.direct_complex_model = DefaultDirectComplexModelForProvider(m_directProvider);
    }
    if (!matchesDirectProvider(m_config.direct_simple_model))
    {
        m_config.direct_simple_model = DefaultDirectSimpleModelForProvider(m_directProvider);
    }

    if (m_directComplexModelBtn)
    {
        m_directComplexModelBtn->SetLabel(wxString::FromUTF8(m_config.direct_complex_model));
    }
    if (m_directComplexEffortBtn)
    {
        const std::string eff = lixteen::ai::NormalizeReasoningEffort(
            m_config.direct_complex_effort, m_config.direct_complex_model);
        const std::string lbl = lixteen::ai::IsOpenAiOrCodexModel(m_directProvider, m_config.direct_complex_model)
                                    ? lixteen::ai::FormatOpenAiEffortLabel(eff, true)
                                    : (EffortShortLabelZh(eff) + " · " + eff);
        m_directComplexEffortBtn->SetLabel(wxString::FromUTF8(lbl));
    }
    if (m_directSimpleModelBtn)
    {
        m_directSimpleModelBtn->SetLabel(wxString::FromUTF8(m_config.direct_simple_model));
    }
    if (m_directSimpleEffortBtn)
    {
        const std::string eff = lixteen::ai::NormalizeReasoningEffort(
            m_config.direct_simple_effort, m_config.direct_simple_model);
        const std::string lbl = lixteen::ai::IsOpenAiOrCodexModel(m_directProvider, m_config.direct_simple_model)
                                    ? lixteen::ai::FormatOpenAiEffortLabel(eff, true)
                                    : (EffortShortLabelZh(eff) + " · " + eff);
        m_directSimpleEffortBtn->SetLabel(wxString::FromUTF8(lbl));
    }

    const std::string codexSlug = selectedCodexTierSlug();
    if (m_codexPlanBtn)
    {
        m_codexPlanBtn->SetLabel(
            wxString::FromUTF8(lixteen::ai::FormatCodexPlanAndSpeedLabel(codexSlug, false)));
    }
    syncCodexEffortSegmentsForModel(codexSlug);
    if (m_codexAutoRouteBtn)
    {
        m_codexAutoRouteBtn->SetVariant(m_config.auto_route_by_complexity
                                            ? lixteen::wb::MacButtonVariant::TintedAccent
                                            : lixteen::wb::MacButtonVariant::QuickChip);
        m_codexAutoRouteBtn->SetLabel(wxString::FromUTF8(m_config.auto_route_by_complexity ? "已开启" : "已关闭"));
        m_codexAutoRouteBtn->ApplyTheme(m_darkTheme);
    }
    if (m_codexComplexModelBtn)
    {
        m_codexComplexModelBtn->SetLabel(wxString::FromUTF8(
            lixteen::ai::FormatCodexPlanAndSpeedLabel(m_config.codex_complex_model, true)));
    }
    if (m_codexComplexEffortBtn)
    {
        const std::string eff = lixteen::ai::NormalizeCodexCliEffort(
            m_config.codex_complex_effort, m_config.codex_complex_model);
        m_codexComplexEffortBtn->SetLabel(wxString::FromUTF8(lixteen::ai::FormatOpenAiEffortLabel(eff, true)));
    }
    if (m_codexSimpleModelBtn)
    {
        m_codexSimpleModelBtn->SetLabel(wxString::FromUTF8(
            lixteen::ai::FormatCodexPlanAndSpeedLabel(m_config.codex_simple_model, true)));
    }
    if (m_codexSimpleEffortBtn)
    {
        const std::string eff = lixteen::ai::NormalizeCodexCliEffort(
            m_config.codex_simple_effort, m_config.codex_simple_model);
        m_codexSimpleEffortBtn->SetLabel(wxString::FromUTF8(lixteen::ai::FormatOpenAiEffortLabel(eff, true)));
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::syncCodexEffortSegmentsForModel(const std::string& aModelSlug)
{
    if (!m_codexEffortSeg)
    {
        return;
    }
    const auto        supported = lixteen::ai::SupportedCodexReasoningEfforts(aModelSlug);
    const std::string effNorm   = lixteen::ai::NormalizeCodexCliEffort(m_config.reasoning_effort, aModelSlug);
    int               selIdx    = 0;
    for (std::size_t i = 0; i < supported.size(); ++i)
    {
        if (supported[i] == effNorm)
        {
            selIdx = static_cast<int>(i);
            break;
        }
    }

    if (supported != m_codexEffortSlugs)
    {
        m_codexEffortSlugs = supported;
        std::vector<lixteen::wb::MacSegmentedControl::SegmentItem> items;
        items.reserve(supported.size());
        for (const auto& s : supported)
        {
            items.push_back({lixteen::wb::MacIconId::None,
                             wxString::FromUTF8(lixteen::ai::FormatOpenAiEffortLabel(s, true)),
                             wxString::FromUTF8(lixteen::ai::FormatOpenAiEffortLabel(s, false))});
        }
        m_codexEffortSeg->SetSegments(std::move(items), selIdx);
        if (m_codexCard)
        {
            m_codexCard->Layout();
        }
    }
    else
    {
        m_codexEffortSeg->SetSelectedIndex(selIdx);
    }
    m_codexEffortSeg->Enable(true);

    if (m_codexEffortNoteLbl)
    {
        if (effNorm != m_config.reasoning_effort && !m_config.reasoning_effort.empty())
        {
            m_codexEffortNoteLbl->SetLabel(wxString::FromUTF8(
                "当前模型上限 " + lixteen::ai::FormatOpenAiEffortLabel(effNorm, true)));
        }
        else
        {
            m_codexEffortNoteLbl->SetLabel(wxEmptyString);
        }
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::refreshAutoRoutePanels()
{
    const bool showAgyRoute = (selectedAgyTierSlug() == "auto");
    if (m_agyRouteCard)
    {
        m_agyRouteCard->Show(showAgyRoute);
    }
    if (m_agyRouteBody)
    {
        m_agyRouteBody->Show(showAgyRoute && m_config.auto_route_by_complexity);
    }

    const bool showCodexRoute = (selectedCodexTierSlug() == "auto");
    if (m_codexRouteCard)
    {
        m_codexRouteCard->Show(showCodexRoute);
    }
    if (m_codexRouteBody)
    {
        m_codexRouteBody->Show(showCodexRoute && m_config.auto_route_by_complexity);
    }

    const std::string dirModel = currentDirectModel();
    const bool showDirectRoute = (dirModel.empty() || dirModel == "auto" || dirModel == "AUTO");
    if (m_directRouteCard)
    {
        m_directRouteCard->Show(showDirectRoute);
    }
    if (m_directRouteBody)
    {
        m_directRouteBody->Show(showDirectRoute && m_config.auto_route_by_complexity);
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::toggleAgyAdvanced()
{
    m_agyAdvancedExpanded = !m_agyAdvancedExpanded;
    if (m_agyAdvPanel)
    {
        m_agyAdvPanel->Show(m_agyAdvancedExpanded);
    }
    if (m_agyAdvToggleBtn)
    {
        m_agyAdvToggleBtn->SetLabel(wxString::FromUTF8(m_agyAdvancedExpanded ? "▾ 高级路径" : "▸ 高级路径"));
    }
    refreshScrollLayout();
}

void LIXTEEN_AI_SETTINGS_DIALOG::toggleCodexAdvanced()
{
    m_codexAdvancedExpanded = !m_codexAdvancedExpanded;
    if (m_codexAdvPanel)
    {
        m_codexAdvPanel->Show(m_codexAdvancedExpanded);
    }
    if (m_codexAdvToggleBtn)
    {
        m_codexAdvToggleBtn->SetLabel(wxString::FromUTF8(m_codexAdvancedExpanded ? "▾ 高级路径" : "▸ 高级路径"));
    }
    refreshScrollLayout();
}

void LIXTEEN_AI_SETTINGS_DIALOG::toggleDirectAdvanced()
{
    m_directAdvancedExpanded = !m_directAdvancedExpanded;
    if (m_directAdvPanel)
    {
        m_directAdvPanel->Show(m_directAdvancedExpanded);
    }
    if (m_directAdvToggleBtn)
    {
        m_directAdvToggleBtn->SetLabel(wxString::FromUTF8(m_directAdvancedExpanded ? "▾ 高级" : "▸ 高级"));
    }
    refreshScrollLayout();
}

void LIXTEEN_AI_SETTINGS_DIALOG::refreshScrollLayout()
{
    if (m_desktopLinkStatus && m_desktopCard)
    {
        const int wrapW = std::max(FromDIP(260), m_desktopCard->GetClientSize().x - FromDIP(28));
        m_desktopLinkStatus->Wrap(wrapW);
    }
    if (m_codexStatusLbl && m_codexCard)
    {
        const int wrapW = std::max(FromDIP(260), m_codexCard->GetClientSize().x - FromDIP(28));
        m_codexStatusLbl->Wrap(wrapW);
    }
    if (m_desktopCard) m_desktopCard->Layout();
    if (m_agyRouteCard) m_agyRouteCard->Layout();
    if (m_desktopPanel) m_desktopPanel->Layout();
    if (m_codexCard) m_codexCard->Layout();
    if (m_codexRouteCard) m_codexRouteCard->Layout();
    if (m_codexPanel) m_codexPanel->Layout();
    if (m_directFormCard) m_directFormCard->Layout();
    if (m_directRouteCard) m_directRouteCard->Layout();
    if (m_directPanel) m_directPanel->Layout();
    if (m_refListLabel && m_refWebCard)
    {
        const int wrapW = std::max(FromDIP(260), m_refWebCard->GetClientSize().x - FromDIP(28));
        m_refListLabel->Wrap(wrapW);
    }
    if (m_refWebCard) m_refWebCard->Layout();
    if (m_configScroll)
    {
        m_configScroll->Layout();
        m_configScroll->FitInside();
    }
    if (m_configPage) m_configPage->Layout();
    Layout();
    Refresh();
}
