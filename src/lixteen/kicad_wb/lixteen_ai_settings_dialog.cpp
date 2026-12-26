#include "kicad_wb/ai_settings/ai_settings_internal.h"
#include "kicad_wb/lixteen_prompt_studio_dialog.h"

using namespace lixteen::wb::ai_settings_detail;

LIXTEEN_AI_SETTINGS_DIALOG::LIXTEEN_AI_SETTINGS_DIALOG(
    wxWindow* aParent,
    const lixteen::ai::AiEndpointConfig& aConfig,
    bool aDarkTheme,
    LIXTEEN_WORKBENCH_HOST* aHost,
    int aInitialPage) :
        wxDialog(aParent, wxID_ANY, wxString::FromUTF8("设计助手与模型设置"),
                 wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN),
        m_host(aHost),
        m_config(aConfig),
        m_darkTheme(aDarkTheme)
{
    m_accessMode =
        (m_config.provider == lixteen::ai::AiProviderKind::AntigravityDesktop)
            ? AccessMode::Antigravity
            : (m_config.provider == lixteen::ai::AiProviderKind::CodexCli
                   ? AccessMode::Codex
                   : AccessMode::DirectApi);
    m_directProvider = (m_accessMode != AccessMode::DirectApi)
                           ? lixteen::ai::AiProviderKind::GoogleGemini
                           : m_config.provider;
    const std::string initDirectUrl =
        (m_accessMode != AccessMode::DirectApi) ||
                m_config.base_url.rfind("antigravity://", 0) == 0 ||
                m_config.base_url.rfind("codex://", 0) == 0 ||
                m_config.base_url.empty()
            ? std::string(DefaultBaseUrlForDirectProvider(m_directProvider))
            : m_config.base_url;
    const std::string initDirectModel =
        (m_accessMode != AccessMode::DirectApi) || m_config.model.empty() ||
                m_config.model == "antigravity-desktop" || m_config.model == "codex-cli"
            ? std::string(DefaultModelForDirectProvider(m_directProvider))
            : m_config.model;

    std::string detectedExe = m_config.antigravity_desktop_exe;
    if (detectedExe.empty())
    {
        detectedExe = lixteen::ai::FindAntigravityDesktopExePath();
    }

    auto* root = new wxBoxSizer(wxVERTICAL);

    auto makeOuterLbl = [&](const char* text, int deltaPt = 0, bool bold = false)
    {
        auto* lbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(text));
        LixteenSetWindowFontDelta(lbl, static_cast<double>(deltaPt) - 0.5,
                                  bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
        m_outerLabels.push_back(lbl);
        return lbl;
    };

    auto makeCardLbl = [&](wxWindow* parent, const char* text, int deltaPt = 0, bool bold = false,
                           bool isSubCard = false, bool muted = false)
    {
        auto* lbl = new wxStaticText(parent, wxID_ANY, wxString::FromUTF8(text));
        LixteenSetWindowFontDelta(lbl, static_cast<double>(deltaPt) - (muted ? 1.2 : 0.5),
                                  bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
        if (isSubCard)
        {
            m_subCardLabels.push_back(lbl);
        }
        else if (muted)
        {
            m_mutedSurfaceLabels.push_back(lbl);
        }
        else
        {
            m_surfaceLabels.push_back(lbl);
        }
        return lbl;
    };

    auto makeRoundedInput = [&](wxWindow* parent,
                                const wxString& initialVal,
                                long style,
                                lixteen::wb::MacCardPanel** outWrap,
                                wxTextCtrl** outCtrl,
                                int minHeightDip = 28)
    {
        auto* wrap = new lixteen::wb::MacCardPanel(parent, 7);
        auto* s    = new wxBoxSizer(wxHORIZONTAL);
        auto* ctrl = new wxTextCtrl(wrap, wxID_ANY, initialVal, wxDefaultPosition, wxDefaultSize,
                                    style | wxBORDER_NONE);
        s->Add(ctrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
        wrap->SetSizer(s);
        wrap->SetMinSize(FromDIP(wxSize(120, minHeightDip)));
        m_inputWraps.push_back(wrap);
        *outWrap = wrap;
        *outCtrl = ctrl;
    };

    // 1. Minimal single-row header
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    hdrRow->Add(makeOuterLbl("设计助手与模型设置", 2, true), 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_topKeyStatusBadge = new lixteen::wb::MacStatusBadge(
        this, wxString::FromUTF8("未配密钥"), lixteen::wb::MacBadgeTone::Warning, true);
    m_badges.push_back(m_topKeyStatusBadge);
    hdrRow->Add(m_topKeyStatusBadge, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(11));

    // 2. Top Page Switcher Row
    auto* tabRow = new wxBoxSizer(wxHORIZONTAL);
    m_topTabSeg  = new lixteen::wb::MacSegmentedControl(
        this, wxID_ANY,
        {
            {lixteen::wb::MacIconId::SettingsGear, wxString::FromUTF8("接入与路由"),
             wxString::FromUTF8("配置模型接口、客户端联动与推理深度")},
            {lixteen::wb::MacIconId::CommandKey, wxString::FromUTF8("密钥库"),
#ifdef __WXMSW__
             wxString::FromUTF8("按模型管理 Windows 系统凭据（启用、禁用、更改、删除）")},
#elif defined(__WXOSX__)
             wxString::FromUTF8("按模型管理 macOS 钥匙串凭据（启用、禁用、更改、删除）")},
#else
             wxString::FromUTF8("按模型管理本机安全凭据库（启用、禁用、更改、删除）")},
#endif
        });
    m_topTabSeg->SetUseParentBg(true);
    m_topTabSeg->SetSegmentMetricsDip(124, 28);
    m_topTabSeg->SetOnChanged([this](int aIdx) { switchTopTab(aIdx); });
    tabRow->Add(m_topTabSeg, 0, wxALIGN_CENTER_VERTICAL);
    tabRow->AddStretchSpacer(1);

    m_vaultCountBadge = new lixteen::wb::MacStatusBadge(
        this, wxString::FromUTF8("已存 0 个密钥"), lixteen::wb::MacBadgeTone::Neutral, false);
    m_badges.push_back(m_vaultCountBadge);
    tabRow->Add(m_vaultCountBadge, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(tabRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(9));

    // 3. Page 0: Minimal Scrollable Connection & Routing Setup
    m_configPage    = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER | wxCLIP_CHILDREN);
    auto* cfgPageSz = new wxBoxSizer(wxVERTICAL);
    m_configScroll  = new wxScrolledWindow(
        m_configPage, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
    m_configScroll->SetScrollRate(0, FromDIP(18));
    m_configScroll->EnableScrolling(false, true);
    auto* cfgSizer = new wxBoxSizer(wxVERTICAL);

    // 3a. Access mode selector card
    m_accessCard      = new lixteen::wb::MacCardPanel(m_configScroll, 10);
    m_cards.push_back(m_accessCard);
    auto* accessSizer = new wxBoxSizer(wxHORIZONTAL);
    accessSizer->Add(makeCardLbl(m_accessCard, "接入方式:", 0, true), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    m_accessModeSeg   = new lixteen::wb::MacSegmentedControl(
        m_accessCard, wxID_ANY,
        {
            {lixteen::wb::MacIconId::AiSparkles, wxString::FromUTF8("直连 API (密钥)"),
             wxString::FromUTF8("Google Gemini 4 / DeepSeek / OpenAI / Claude 接口")},
            {lixteen::wb::MacIconId::OpenFolder, wxString::FromUTF8("Antigravity 客户端"),
             wxString::FromUTF8("使用本机已登录的 Antigravity 账号")},
            {lixteen::wb::MacIconId::CommandKey, wxString::FromUTF8("Codex 客户端"),
             wxString::FromUTF8("使用本机已登录的 OpenAI Codex 账号")},
        });
    m_accessModeSeg->SetUseParentBg(true);
    m_accessModeSeg->SetSegmentMetricsDip(142, 28);
    m_accessModeSeg->SetSelectedIndex(static_cast<int>(m_accessMode));
    m_accessModeSeg->SetOnChanged([this](int aIdx) { switchAccessMode(aIdx); });
    accessSizer->Add(m_accessModeSeg, 1, wxALIGN_CENTER_VERTICAL);
    auto* accessOuter = new wxBoxSizer(wxVERTICAL);
    accessOuter->Add(accessSizer, 1, wxEXPAND | wxALL, FromDIP(8));
    m_accessCard->SetSizer(accessOuter);
    cfgSizer->Add(m_accessCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // 3b. Antigravity Account Subscription Panel
    m_selectedAgyTier = (m_accessMode == AccessMode::Antigravity)
                            ? lixteen::ai::NormalizeAntigravityModelSlug(m_config.model)
                            : std::string("auto");
    std::string detectedCli = m_config.antigravity_cli_exe;
    if (detectedCli.empty())
    {
        detectedCli = lixteen::ai::FindAntigravityCliExePath();
    }

    m_desktopPanel   = new wxPanel(m_configScroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER | wxCLIP_CHILDREN);
    auto* deskPSizer = new wxBoxSizer(wxVERTICAL);
    m_desktopCard    = new lixteen::wb::MacCardPanel(m_desktopPanel, 10);
    m_cards.push_back(m_desktopCard);
    auto* deskInner  = new wxBoxSizer(wxVERTICAL);

    auto* deskHdr = new wxBoxSizer(wxHORIZONTAL);
    deskHdr->Add(makeCardLbl(m_desktopCard, "Antigravity 客户端配置 (免密钥)", 0, true),
                 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_desktopExeBadge = new lixteen::wb::MacStatusBadge(
        m_desktopCard, wxString::FromUTF8("检测中"), lixteen::wb::MacBadgeTone::Neutral, true);
    m_badges.push_back(m_desktopExeBadge);
    deskHdr->Add(m_desktopExeBadge, 0, wxALIGN_CENTER_VERTICAL);
    deskInner->Add(deskHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    auto* planGrid = new wxFlexGridSizer(2, FromDIP(8), FromDIP(10));
    planGrid->AddGrowableCol(1, 1);

    planGrid->Add(makeCardLbl(m_desktopCard, "模型等级:", 0, false), 0, wxALIGN_CENTER_VERTICAL);
    m_agyPlanBtn = new lixteen::wb::MacToolbarButton(
        m_desktopCard, wxID_ANY,
        wxString::FromUTF8(lixteen::ai::FormatAntigravityPlanAndSpeedLabel(m_selectedAgyTier, false)),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::Capsule);
    m_agyPlanBtn->SetUseParentBg(true);
    m_agyPlanBtn->SetHasDropdown(true);
    m_agyPlanBtn->SetMinHeightDip(28);
    m_agyPlanBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showAgyPlanMenu(); });
    m_buttons.push_back(m_agyPlanBtn);
    planGrid->Add(m_agyPlanBtn, 1, wxEXPAND);

    planGrid->Add(makeCardLbl(m_desktopCard, "思考深度:", 0, false), 0, wxALIGN_CENTER_VERTICAL);
    auto* effortRow = new wxBoxSizer(wxHORIZONTAL);
    m_agyEffortSeg  = new lixteen::wb::MacSegmentedControl(
        m_desktopCard, wxID_ANY,
        {
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("轻量"), wxString::FromUTF8("low · 快速直出")},
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("均衡"), wxString::FromUTF8("medium · 日常工程")},
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("深度"), wxString::FromUTF8("high · 推荐默认")},
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("超深"), wxString::FromUTF8("xhigh · Auto/Neon/Hydrogen")},
        });
    m_agyEffortSeg->SetUseParentBg(true);
    m_agyEffortSeg->SetSegmentMetricsDip(68, 26);
    m_agyEffortSeg->SetSelectedIndex(EffortSegmentIndex(m_config.reasoning_effort));
    m_agyEffortSeg->SetOnChanged([this](int aIdx) {
        m_config.reasoning_effort = EffortSlugAtIndex(aIdx);
        syncAgyAndRoutingUi();
    });
    effortRow->Add(m_agyEffortSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_agyEffortNoteLbl = makeCardLbl(m_desktopCard, "", -1, false, false, true);
    effortRow->Add(m_agyEffortNoteLbl, 1, wxALIGN_CENTER_VERTICAL);
    planGrid->Add(effortRow, 1, wxEXPAND);
    deskInner->Add(planGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto* cliActRow = new wxBoxSizer(wxHORIZONTAL);
    m_installAgyBtn = new lixteen::wb::MacToolbarButton(
        m_desktopCard, wxID_ANY, wxString::FromUTF8("一键安装 Antigravity CLI"),
        lixteen::wb::MacIconId::FabPackage, lixteen::wb::MacButtonVariant::TintedAccent);
    m_installAgyBtn->SetUseParentBg(true);
    m_installAgyBtn->SetMinHeightDip(28);
    m_installAgyBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onInstallAgyCliClicked, this);
    m_buttons.push_back(m_installAgyBtn);
    cliActRow->Add(m_installAgyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_loginAgyBtn = new lixteen::wb::MacToolbarButton(
        m_desktopCard, wxID_ANY, wxString::FromUTF8("登录 Antigravity 账号"),
        lixteen::wb::MacIconId::CommandKey, lixteen::wb::MacButtonVariant::PrimaryAccent);
    m_loginAgyBtn->SetUseParentBg(true);
    m_loginAgyBtn->SetMinHeightDip(28);
    m_loginAgyBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onLoginAgyCliClicked, this);
    m_buttons.push_back(m_loginAgyBtn);
    cliActRow->Add(m_loginAgyBtn, 0, wxALIGN_CENTER_VERTICAL);
    cliActRow->AddStretchSpacer(1);

    m_agyAdvToggleBtn = new lixteen::wb::MacToolbarButton(
        m_desktopCard, wxID_ANY, wxString::FromUTF8("▸ 高级路径"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    m_agyAdvToggleBtn->SetUseParentBg(true);
    m_agyAdvToggleBtn->SetMinHeightDip(26);
    m_agyAdvToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleAgyAdvanced(); });
    m_buttons.push_back(m_agyAdvToggleBtn);
    cliActRow->Add(m_agyAdvToggleBtn, 0, wxALIGN_CENTER_VERTICAL);
    deskInner->Add(cliActRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_agyProgressPanel = new wxPanel(
        m_desktopCard, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 20)), wxNO_BORDER);
    m_agyProgressPanel->SetName(wxS("LixteenSkipTheme"));
    m_agyProgressPanel->SetBackgroundStyle(wxBG_STYLE_PAINT);
    m_agyProgressPanel->SetMinSize(FromDIP(wxSize(-1, 20)));
    m_agyProgressPanel->Bind(wxEVT_PAINT, &LIXTEEN_AI_SETTINGS_DIALOG::paintAgyProgressBar, this);
    m_agyProgressPanel->Hide();
    deskInner->Add(m_agyProgressPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_desktopLinkStatus = makeCardLbl(
        m_desktopCard, "安装并登录 agy CLI 后即可直接复用套餐对话与改图。", -1, false, false, true);
    m_desktopLinkStatus->Wrap(FromDIP(560));
    deskInner->Add(m_desktopLinkStatus, 0, wxEXPAND);

    // Collapsible CLI / Desktop exe paths disclosure
    m_agyAdvPanel  = new wxPanel(m_desktopCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER);
    auto* advSizer = new wxBoxSizer(wxVERTICAL);

    auto* cliRow = new wxBoxSizer(wxHORIZONTAL);
    cliRow->Add(makeCardLbl(m_agyAdvPanel, "agy CLI:", 0, false, false, true), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    makeRoundedInput(m_agyAdvPanel, wxString::FromUTF8(detectedCli), 0, &m_agyCliWrap, &m_agyCliCtrl, 26);
    if (m_agyCliCtrl)
    {
        m_agyCliCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { refreshDesktopExeStatus(); });
    }
    cliRow->Add(m_agyCliWrap, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_detectAgyBtn = new lixteen::wb::MacToolbarButton(
        m_agyAdvPanel, wxID_ANY, wxString::FromUTF8("探测"),
        lixteen::wb::MacIconId::SearchSpotlight, lixteen::wb::MacButtonVariant::QuickChip);
    m_detectAgyBtn->SetUseParentBg(true);
    m_detectAgyBtn->SetMinHeightDip(26);
    m_detectAgyBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onDetectAgyCliClicked, this);
    m_buttons.push_back(m_detectAgyBtn);
    cliRow->Add(m_detectAgyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_browseAgyBtn = new lixteen::wb::MacToolbarButton(
        m_agyAdvPanel, wxID_ANY, wxString::FromUTF8("浏览..."),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::QuickChip);
    m_browseAgyBtn->SetUseParentBg(true);
    m_browseAgyBtn->SetMinHeightDip(26);
    m_browseAgyBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onBrowseAgyCliClicked, this);
    m_buttons.push_back(m_browseAgyBtn);
    cliRow->Add(m_browseAgyBtn, 0, wxALIGN_CENTER_VERTICAL);
    advSizer->Add(cliRow, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto* exeRow = new wxBoxSizer(wxHORIZONTAL);
    exeRow->Add(makeCardLbl(m_agyAdvPanel, "桌面端:", 0, false, false, true), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    makeRoundedInput(m_agyAdvPanel, wxString::FromUTF8(detectedExe), 0, &m_desktopExeWrap, &m_desktopExeCtrl, 26);
    m_desktopExeCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { refreshDesktopExeStatus(); });
    exeRow->Add(m_desktopExeWrap, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_detectDesktopBtn = new lixteen::wb::MacToolbarButton(
        m_agyAdvPanel, wxID_ANY, wxString::FromUTF8("探测"),
        lixteen::wb::MacIconId::SearchSpotlight, lixteen::wb::MacButtonVariant::QuickChip);
    m_detectDesktopBtn->SetUseParentBg(true);
    m_detectDesktopBtn->SetMinHeightDip(26);
    m_detectDesktopBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onDetectDesktopClicked, this);
    m_buttons.push_back(m_detectDesktopBtn);
    exeRow->Add(m_detectDesktopBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_browseDesktopBtn = new lixteen::wb::MacToolbarButton(
        m_agyAdvPanel, wxID_ANY, wxString::FromUTF8("浏览..."),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::QuickChip);
    m_browseDesktopBtn->SetUseParentBg(true);
    m_browseDesktopBtn->SetMinHeightDip(26);
    m_browseDesktopBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onBrowseDesktopClicked, this);
    m_buttons.push_back(m_browseDesktopBtn);
    exeRow->Add(m_browseDesktopBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_launchDesktopBtn = new lixteen::wb::MacToolbarButton(
        m_agyAdvPanel, wxID_ANY, wxString::FromUTF8("打开桌面端"),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::QuickChip);
    m_launchDesktopBtn->SetUseParentBg(true);
    m_launchDesktopBtn->SetMinHeightDip(26);
    m_launchDesktopBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onLaunchDesktopClicked, this);
    m_buttons.push_back(m_launchDesktopBtn);
    exeRow->Add(m_launchDesktopBtn, 0, wxALIGN_CENTER_VERTICAL);
    advSizer->Add(exeRow, 0, wxEXPAND);

    m_agyAdvPanel->SetSizer(advSizer);
    m_agyAdvPanel->Hide();
    deskInner->Add(m_agyAdvPanel, 0, wxEXPAND);

    auto* deskCardOuter = new wxBoxSizer(wxVERTICAL);
    deskCardOuter->Add(deskInner, 1, wxEXPAND | wxALL, FromDIP(10));
    m_desktopCard->SetSizer(deskCardOuter);
    deskPSizer->Add(m_desktopCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Antigravity Auto-Mode Complexity Routing Card
    m_agyRouteCard   = new lixteen::wb::MacCardPanel(m_desktopPanel, 10);
    m_cards.push_back(m_agyRouteCard);
    auto* agyRtInner = new wxBoxSizer(wxVERTICAL);

    auto* agyRtHdr = new wxBoxSizer(wxHORIZONTAL);
    agyRtHdr->Add(makeCardLbl(m_agyRouteCard, "自动分流规则（按问题复杂度匹配模型与强度）", 0, true),
                  1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_agyAutoRouteBtn = new lixteen::wb::MacToolbarButton(
        m_agyRouteCard, wxID_ANY, wxString::FromUTF8("已开启"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::TintedAccent);
    m_agyAutoRouteBtn->SetUseParentBg(true);
    m_agyAutoRouteBtn->SetMinHeightDip(25);
    m_agyAutoRouteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_config.auto_route_by_complexity = !m_config.auto_route_by_complexity;
        syncAgyAndRoutingUi();
        refreshAutoRoutePanels();
        refreshScrollLayout();
    });
    m_buttons.push_back(m_agyAutoRouteBtn);
    agyRtHdr->Add(m_agyAutoRouteBtn, 0, wxALIGN_CENTER_VERTICAL);
    agyRtInner->Add(agyRtHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_agyRouteBody     = new wxPanel(m_agyRouteCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER);
    auto* agyRtBodySz  = new wxBoxSizer(wxVERTICAL);

    auto* agyCplxRow = new wxBoxSizer(wxHORIZONTAL);
    auto* agyCplxLbl = makeCardLbl(m_agyRouteBody, "复杂问题:", 0, false, false, false);
    agyCplxLbl->SetToolTip(wxString::FromUTF8("原理图/PCB审查、自动布线、多步改图与报错排查"));
    agyCplxRow->Add(agyCplxLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_agyComplexModelBtn = new lixteen::wb::MacToolbarButton(
        m_agyRouteBody, wxID_ANY,
        wxString::FromUTF8(lixteen::ai::FormatAntigravityPlanAndSpeedLabel(m_config.agy_complex_model, true)),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    m_agyComplexModelBtn->SetUseParentBg(true);
    m_agyComplexModelBtn->SetHasDropdown(true);
    m_agyComplexModelBtn->SetMinHeightDip(27);
    m_agyComplexModelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showAgyModelMenuForTarget(true); });
    m_buttons.push_back(m_agyComplexModelBtn);
    agyCplxRow->Add(m_agyComplexModelBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_agyComplexEffortBtn = new lixteen::wb::MacToolbarButton(
        m_agyRouteBody, wxID_ANY, wxString::FromUTF8("深度"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_agyComplexEffortBtn->SetUseParentBg(true);
    m_agyComplexEffortBtn->SetHasDropdown(true);
    m_agyComplexEffortBtn->SetMinHeightDip(27);
    m_agyComplexEffortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showAgyEffortMenuForTarget(true); });
    m_buttons.push_back(m_agyComplexEffortBtn);
    agyCplxRow->Add(m_agyComplexEffortBtn, 0, wxALIGN_CENTER_VERTICAL);
    agyRtBodySz->Add(agyCplxRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* agySimpleRow = new wxBoxSizer(wxHORIZONTAL);
    auto* agySimpleLbl = makeCardLbl(m_agyRouteBody, "简单问题:", 0, false, false, false);
    agySimpleLbl->SetToolTip(wxString::FromUTF8("参数换算、封装查表与轻量概念问答"));
    agySimpleRow->Add(agySimpleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_agySimpleModelBtn = new lixteen::wb::MacToolbarButton(
        m_agyRouteBody, wxID_ANY,
        wxString::FromUTF8(lixteen::ai::FormatAntigravityPlanAndSpeedLabel(m_config.agy_simple_model, true)),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    m_agySimpleModelBtn->SetUseParentBg(true);
    m_agySimpleModelBtn->SetHasDropdown(true);
    m_agySimpleModelBtn->SetMinHeightDip(27);
    m_agySimpleModelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showAgyModelMenuForTarget(false); });
    m_buttons.push_back(m_agySimpleModelBtn);
    agySimpleRow->Add(m_agySimpleModelBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_agySimpleEffortBtn = new lixteen::wb::MacToolbarButton(
        m_agyRouteBody, wxID_ANY, wxString::FromUTF8("轻量"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_agySimpleEffortBtn->SetUseParentBg(true);
    m_agySimpleEffortBtn->SetHasDropdown(true);
    m_agySimpleEffortBtn->SetMinHeightDip(27);
    m_agySimpleEffortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showAgyEffortMenuForTarget(false); });
    m_buttons.push_back(m_agySimpleEffortBtn);
    agySimpleRow->Add(m_agySimpleEffortBtn, 0, wxALIGN_CENTER_VERTICAL);
    agyRtBodySz->Add(agySimpleRow, 0, wxEXPAND);

    m_agyRouteBody->SetSizer(agyRtBodySz);
    agyRtInner->Add(m_agyRouteBody, 0, wxEXPAND);

    auto* agyRtOuter = new wxBoxSizer(wxVERTICAL);
    agyRtOuter->Add(agyRtInner, 1, wxEXPAND | wxALL, FromDIP(11));
    m_agyRouteCard->SetSizer(agyRtOuter);
    deskPSizer->Add(m_agyRouteCard, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
    m_desktopPanel->SetSizer(deskPSizer);
    cfgSizer->Add(m_desktopPanel, 0, wxEXPAND);

    // 3b-2. OpenAI Codex Account Subscription Panel
    m_selectedCodexTier = (m_accessMode == AccessMode::Codex)
                              ? lixteen::ai::NormalizeCodexModelSlug(m_config.model)
                              : std::string("auto");
    {
        const auto liveCodexModels = lixteen::ai::DiscoverLocalCliModels(lixteen::ai::AiProviderKind::CodexCli);
        auto hasLiveSlug = [&](std::string_view slug) {
            const std::string low = lixteen::util::ToLowerAscii(slug);
            for (const auto& dm : liveCodexModels)
            {
                if (lixteen::util::ToLowerAscii(dm.id) == low)
                {
                    return true;
                }
            }
            return false;
        };
        if (!liveCodexModels.empty())
        {
            const std::string cplxLow = lixteen::util::ToLowerAscii(m_config.codex_complex_model);
            if ((cplxLow.empty() || cplxLow == "gpt-5.3-codex" || cplxLow == "gpt-5.2-codex" || cplxLow == "gpt-5.4") &&
                !hasLiveSlug(cplxLow))
            {
                m_config.codex_complex_model = liveCodexModels.front().id;
            }
            const std::string simpLow = lixteen::util::ToLowerAscii(m_config.codex_simple_model);
            if ((simpLow.empty() || simpLow == "o4-mini") && !hasLiveSlug(simpLow))
            {
                std::string fastPick = liveCodexModels.back().id;
                for (const auto& dm : liveCodexModels)
                {
                    const std::string low = lixteen::util::ToLowerAscii(dm.id);
                    if (low.find("sol") != std::string::npos || low.find("luna") != std::string::npos)
                    {
                        fastPick = dm.id;
                        break;
                    }
                }
                m_config.codex_simple_model = fastPick;
            }
        }
    }
    std::string detectedCodexCli = m_config.codex_cli_exe;
    if (detectedCodexCli.empty())
    {
        detectedCodexCli = lixteen::ai::FindCodexCliExePath();
    }

    m_codexPanel     = new wxPanel(m_configScroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER | wxCLIP_CHILDREN);
    auto* codexPSizer = new wxBoxSizer(wxVERTICAL);
    m_codexCard      = new lixteen::wb::MacCardPanel(m_codexPanel, 10);
    m_cards.push_back(m_codexCard);
    auto* codexInner = new wxBoxSizer(wxVERTICAL);

    auto* codexHdr = new wxBoxSizer(wxHORIZONTAL);
    codexHdr->Add(makeCardLbl(m_codexCard, "OpenAI Codex 客户端配置 (免密钥)", 0, true),
                  1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_codexCliBadge = new lixteen::wb::MacStatusBadge(
        m_codexCard, wxString::FromUTF8("检测中"), lixteen::wb::MacBadgeTone::Neutral, true);
    m_badges.push_back(m_codexCliBadge);
    codexHdr->Add(m_codexCliBadge, 0, wxALIGN_CENTER_VERTICAL);
    codexInner->Add(codexHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    auto* codexGrid = new wxFlexGridSizer(2, FromDIP(8), FromDIP(10));
    codexGrid->AddGrowableCol(1, 1);

    codexGrid->Add(makeCardLbl(m_codexCard, "模型等级:", 0, false), 0, wxALIGN_CENTER_VERTICAL);
    m_codexPlanBtn = new lixteen::wb::MacToolbarButton(
        m_codexCard, wxID_ANY,
        wxString::FromUTF8(lixteen::ai::FormatCodexPlanAndSpeedLabel(m_selectedCodexTier, false)),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::Capsule);
    m_codexPlanBtn->SetUseParentBg(true);
    m_codexPlanBtn->SetHasDropdown(true);
    m_codexPlanBtn->SetMinHeightDip(28);
    m_codexPlanBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showCodexPlanMenu(); });
    m_buttons.push_back(m_codexPlanBtn);
    codexGrid->Add(m_codexPlanBtn, 1, wxEXPAND);

    codexGrid->Add(makeCardLbl(m_codexCard, "思考深度:", 0, false), 0, wxALIGN_CENTER_VERTICAL);
    auto* codexEffRow = new wxBoxSizer(wxHORIZONTAL);
    m_codexEffortSeg  = new lixteen::wb::MacSegmentedControl(
        m_codexCard, wxID_ANY,
        {
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("Low"), wxString::FromUTF8("Low · 快速轻推理")},
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("Medium"), wxString::FromUTF8("Medium · 均衡推理")},
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("High"), wxString::FromUTF8("High · 深度推理")},
            {lixteen::wb::MacIconId::None, wxString::FromUTF8("XHigh"), wxString::FromUTF8("Extra High (xhigh) · 超高深度")},
        });
    m_codexEffortSeg->SetUseParentBg(true);
    m_codexEffortSeg->SetSegmentMetricsDip(58, 26);
    m_codexEffortSeg->SetFlexibleWidth(true, 410);
    m_codexEffortSeg->SetOnChanged([this](int aIdx) {
        if (aIdx >= 0 && static_cast<std::size_t>(aIdx) < m_codexEffortSlugs.size())
        {
            m_config.reasoning_effort = m_codexEffortSlugs[static_cast<std::size_t>(aIdx)];
            syncAgyAndRoutingUi();
        }
    });
    codexEffRow->Add(m_codexEffortSeg, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_codexEffortNoteLbl = makeCardLbl(m_codexCard, "", -1, false, false, true);
    codexEffRow->Add(m_codexEffortNoteLbl, 0, wxALIGN_CENTER_VERTICAL);
    codexGrid->Add(codexEffRow, 1, wxEXPAND);
    codexInner->Add(codexGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto* codexActRow = new wxBoxSizer(wxHORIZONTAL);
    m_installCodexBtn = new lixteen::wb::MacToolbarButton(
        m_codexCard, wxID_ANY, wxString::FromUTF8("一键安装 Codex CLI"),
        lixteen::wb::MacIconId::FabPackage, lixteen::wb::MacButtonVariant::TintedAccent);
    m_installCodexBtn->SetUseParentBg(true);
    m_installCodexBtn->SetMinHeightDip(28);
    m_installCodexBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onInstallCodexCliClicked, this);
    m_buttons.push_back(m_installCodexBtn);
    codexActRow->Add(m_installCodexBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_loginCodexBtn = new lixteen::wb::MacToolbarButton(
        m_codexCard, wxID_ANY, wxString::FromUTF8("登录 Codex 账号"),
        lixteen::wb::MacIconId::CommandKey, lixteen::wb::MacButtonVariant::PrimaryAccent);
    m_loginCodexBtn->SetUseParentBg(true);
    m_loginCodexBtn->SetMinHeightDip(28);
    m_loginCodexBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onLoginCodexCliClicked, this);
    m_buttons.push_back(m_loginCodexBtn);
    codexActRow->Add(m_loginCodexBtn, 0, wxALIGN_CENTER_VERTICAL);
    codexActRow->AddStretchSpacer(1);

    m_codexAdvToggleBtn = new lixteen::wb::MacToolbarButton(
        m_codexCard, wxID_ANY, wxString::FromUTF8("▸ 高级路径"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    m_codexAdvToggleBtn->SetUseParentBg(true);
    m_codexAdvToggleBtn->SetMinHeightDip(26);
    m_codexAdvToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleCodexAdvanced(); });
    m_buttons.push_back(m_codexAdvToggleBtn);
    codexActRow->Add(m_codexAdvToggleBtn, 0, wxALIGN_CENTER_VERTICAL);
    codexInner->Add(codexActRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_codexProgressPanel = new wxPanel(
        m_codexCard, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 20)), wxNO_BORDER);
    m_codexProgressPanel->SetName(wxS("LixteenSkipTheme"));
    m_codexProgressPanel->SetBackgroundStyle(wxBG_STYLE_PAINT);
    m_codexProgressPanel->SetMinSize(FromDIP(wxSize(-1, 20)));
    m_codexProgressPanel->Bind(wxEVT_PAINT, &LIXTEEN_AI_SETTINGS_DIALOG::paintCodexProgressBar, this);
    m_codexProgressPanel->Hide();
    codexInner->Add(m_codexProgressPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_codexStatusLbl = makeCardLbl(
        m_codexCard, "安装并登录 codex CLI 后即可直接复用 ChatGPT / Codex 订阅配额对话与改图。", -1, false, false, true);
    m_codexStatusLbl->Wrap(FromDIP(560));
    codexInner->Add(m_codexStatusLbl, 0, wxEXPAND);

    // Collapsible Codex CLI executable path disclosure
    m_codexAdvPanel = new wxPanel(m_codexCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER);
    auto* codexAdvSizer = new wxBoxSizer(wxVERTICAL);

    auto* codexCliRow = new wxBoxSizer(wxHORIZONTAL);
    codexCliRow->Add(makeCardLbl(m_codexAdvPanel, "codex CLI:", 0, false, false, true), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    makeRoundedInput(m_codexAdvPanel, wxString::FromUTF8(detectedCodexCli), 0, &m_codexCliWrap, &m_codexCliCtrl, 26);
    if (m_codexCliCtrl)
    {
        m_codexCliCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { refreshCodexCliStatus(); });
    }
    codexCliRow->Add(m_codexCliWrap, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_detectCodexBtn = new lixteen::wb::MacToolbarButton(
        m_codexAdvPanel, wxID_ANY, wxString::FromUTF8("探测"),
        lixteen::wb::MacIconId::SearchSpotlight, lixteen::wb::MacButtonVariant::QuickChip);
    m_detectCodexBtn->SetUseParentBg(true);
    m_detectCodexBtn->SetMinHeightDip(26);
    m_detectCodexBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onDetectCodexCliClicked, this);
    m_buttons.push_back(m_detectCodexBtn);
    codexCliRow->Add(m_detectCodexBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_browseCodexBtn = new lixteen::wb::MacToolbarButton(
        m_codexAdvPanel, wxID_ANY, wxString::FromUTF8("浏览..."),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::QuickChip);
    m_browseCodexBtn->SetUseParentBg(true);
    m_browseCodexBtn->SetMinHeightDip(26);
    m_browseCodexBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onBrowseCodexCliClicked, this);
    m_buttons.push_back(m_browseCodexBtn);
    codexCliRow->Add(m_browseCodexBtn, 0, wxALIGN_CENTER_VERTICAL);
    codexAdvSizer->Add(codexCliRow, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));

    m_codexAdvPanel->SetSizer(codexAdvSizer);
    m_codexAdvPanel->Hide();
    codexInner->Add(m_codexAdvPanel, 0, wxEXPAND);

    auto* codexCardOuter = new wxBoxSizer(wxVERTICAL);
    codexCardOuter->Add(codexInner, 1, wxEXPAND | wxALL, FromDIP(10));
    m_codexCard->SetSizer(codexCardOuter);
    codexPSizer->Add(m_codexCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Codex Auto-Mode Complexity Routing Card
    m_codexRouteCard  = new lixteen::wb::MacCardPanel(m_codexPanel, 10);
    m_cards.push_back(m_codexRouteCard);
    auto* codexRtInner = new wxBoxSizer(wxVERTICAL);

    auto* codexRtHdr = new wxBoxSizer(wxHORIZONTAL);
    codexRtHdr->Add(makeCardLbl(m_codexRouteCard, "自动分流规则（按问题复杂度匹配模型与强度）", 0, true),
                    1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_codexAutoRouteBtn = new lixteen::wb::MacToolbarButton(
        m_codexRouteCard, wxID_ANY, wxString::FromUTF8("已开启"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::TintedAccent);
    m_codexAutoRouteBtn->SetUseParentBg(true);
    m_codexAutoRouteBtn->SetMinHeightDip(25);
    m_codexAutoRouteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_config.auto_route_by_complexity = !m_config.auto_route_by_complexity;
        syncAgyAndRoutingUi();
        refreshAutoRoutePanels();
        refreshScrollLayout();
    });
    m_buttons.push_back(m_codexAutoRouteBtn);
    codexRtHdr->Add(m_codexAutoRouteBtn, 0, wxALIGN_CENTER_VERTICAL);
    codexRtInner->Add(codexRtHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_codexRouteBody    = new wxPanel(m_codexRouteCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER);
    auto* codexRtBodySz = new wxBoxSizer(wxVERTICAL);

    auto* codexCplxRow = new wxBoxSizer(wxHORIZONTAL);
    auto* codexCplxLbl = makeCardLbl(m_codexRouteBody, "复杂问题:", 0, false, false, false);
    codexCplxLbl->SetToolTip(wxString::FromUTF8("原理图/PCB审查、自动布线、多步改图与报错排查"));
    codexCplxRow->Add(codexCplxLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_codexComplexModelBtn = new lixteen::wb::MacToolbarButton(
        m_codexRouteBody, wxID_ANY,
        wxString::FromUTF8(lixteen::ai::FormatCodexPlanAndSpeedLabel(m_config.codex_complex_model, true)),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    m_codexComplexModelBtn->SetUseParentBg(true);
    m_codexComplexModelBtn->SetHasDropdown(true);
    m_codexComplexModelBtn->SetMinHeightDip(27);
    m_codexComplexModelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showCodexModelMenuForTarget(true); });
    m_buttons.push_back(m_codexComplexModelBtn);
    codexCplxRow->Add(m_codexComplexModelBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_codexComplexEffortBtn = new lixteen::wb::MacToolbarButton(
        m_codexRouteBody, wxID_ANY, wxString::FromUTF8("深度"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_codexComplexEffortBtn->SetUseParentBg(true);
    m_codexComplexEffortBtn->SetHasDropdown(true);
    m_codexComplexEffortBtn->SetMinHeightDip(27);
    m_codexComplexEffortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showCodexEffortMenuForTarget(true); });
    m_buttons.push_back(m_codexComplexEffortBtn);
    codexCplxRow->Add(m_codexComplexEffortBtn, 0, wxALIGN_CENTER_VERTICAL);
    codexRtBodySz->Add(codexCplxRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* codexSimpleRow = new wxBoxSizer(wxHORIZONTAL);
    auto* codexSimpleLbl = makeCardLbl(m_codexRouteBody, "简单问题:", 0, false, false, false);
    codexSimpleLbl->SetToolTip(wxString::FromUTF8("参数换算、封装查表与轻量概念问答"));
    codexSimpleRow->Add(codexSimpleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_codexSimpleModelBtn = new lixteen::wb::MacToolbarButton(
        m_codexRouteBody, wxID_ANY,
        wxString::FromUTF8(lixteen::ai::FormatCodexPlanAndSpeedLabel(m_config.codex_simple_model, true)),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    m_codexSimpleModelBtn->SetUseParentBg(true);
    m_codexSimpleModelBtn->SetHasDropdown(true);
    m_codexSimpleModelBtn->SetMinHeightDip(27);
    m_codexSimpleModelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showCodexModelMenuForTarget(false); });
    m_buttons.push_back(m_codexSimpleModelBtn);
    codexSimpleRow->Add(m_codexSimpleModelBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_codexSimpleEffortBtn = new lixteen::wb::MacToolbarButton(
        m_codexRouteBody, wxID_ANY, wxString::FromUTF8("轻量"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_codexSimpleEffortBtn->SetUseParentBg(true);
    m_codexSimpleEffortBtn->SetHasDropdown(true);
    m_codexSimpleEffortBtn->SetMinHeightDip(27);
    m_codexSimpleEffortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showCodexEffortMenuForTarget(false); });
    m_buttons.push_back(m_codexSimpleEffortBtn);
    codexSimpleRow->Add(m_codexSimpleEffortBtn, 0, wxALIGN_CENTER_VERTICAL);
    codexRtBodySz->Add(codexSimpleRow, 0, wxEXPAND);

    m_codexRouteBody->SetSizer(codexRtBodySz);
    codexRtInner->Add(m_codexRouteBody, 0, wxEXPAND);

    auto* codexRtOuter = new wxBoxSizer(wxVERTICAL);
    codexRtOuter->Add(codexRtInner, 1, wxEXPAND | wxALL, FromDIP(11));
    m_codexRouteCard->SetSizer(codexRtOuter);
    codexPSizer->Add(m_codexRouteCard, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
    m_codexPanel->SetSizer(codexPSizer);
    cfgSizer->Add(m_codexPanel, 0, wxEXPAND);

    // 3c. Direct API Panel
    m_directPanel   = new wxPanel(m_configScroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER | wxCLIP_CHILDREN);
    auto* dirSizer  = new wxBoxSizer(wxVERTICAL);

    m_directFormCard = new lixteen::wb::MacCardPanel(m_directPanel, 10);
    m_cards.push_back(m_directFormCard);
    auto* formInner  = new wxBoxSizer(wxVERTICAL);
    auto* formGrid   = new wxFlexGridSizer(2, FromDIP(8), FromDIP(10));
    formGrid->AddGrowableCol(1, 1);

    formGrid->Add(makeCardLbl(m_directFormCard, "接口与模型:", 0, false), 0, wxALIGN_CENTER_VERTICAL);
    auto* provModelRow = new wxBoxSizer(wxHORIZONTAL);
    m_providerBtn = new lixteen::wb::MacToolbarButton(
        m_directFormCard, wxID_ANY, wxString::FromUTF8(std::string(lixteen::ai::ProviderName(m_directProvider))),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::Capsule);
    m_providerBtn->SetUseParentBg(true);
    m_providerBtn->SetHasDropdown(true);
    m_providerBtn->SetMinHeightDip(28);
    m_providerBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showProviderMenu(); });
    m_buttons.push_back(m_providerBtn);
    provModelRow->Add(m_providerBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    makeRoundedInput(m_directFormCard, wxString::FromUTF8(initDirectModel), 0, &m_modelWrap, &m_modelCtrl, 28);
    m_modelCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&)
    {
        if (!m_suppressModelTextEvt)
        {
            updateKeyStatusLabel();
            refreshAutoRoutePanels();
        }
    });
    provModelRow->Add(m_modelWrap, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_modelPresetsBtn = new lixteen::wb::MacToolbarButton(
        m_directFormCard, wxID_ANY, wxString::FromUTF8("选模型"),
        lixteen::wb::MacIconId::PartsDb, lixteen::wb::MacButtonVariant::Capsule);
    m_modelPresetsBtn->SetUseParentBg(true);
    m_modelPresetsBtn->SetHasDropdown(true);
    m_modelPresetsBtn->SetMinHeightDip(28);
    m_modelPresetsBtn->SetToolTip(wxString::FromUTF8("切换实时或预设模型、自动分流或输入自定义模型 ID"));
    m_modelPresetsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showModelPresetsMenu(); });
    m_buttons.push_back(m_modelPresetsBtn);
    provModelRow->Add(m_modelPresetsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_refreshModelsBtn = new lixteen::wb::MacToolbarButton(
        m_directFormCard, wxID_ANY, wxString::FromUTF8("刷新列表"),
        lixteen::wb::MacIconId::Refresh, lixteen::wb::MacButtonVariant::QuickChip);
    m_refreshModelsBtn->SetUseParentBg(true);
    m_refreshModelsBtn->SetMinHeightDip(28);
    m_refreshModelsBtn->SetToolTip(wxString::FromUTF8("用当前 API Key 实时查询服务端可用模型 (/models)"));
    m_refreshModelsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { refreshModelsOnlineClicked(); });
    m_buttons.push_back(m_refreshModelsBtn);
    provModelRow->Add(m_refreshModelsBtn, 0, wxALIGN_CENTER_VERTICAL);
    formGrid->Add(provModelRow, 1, wxEXPAND);

    formGrid->Add(makeCardLbl(m_directFormCard, "思考与执行:", 0, false), 0, wxALIGN_CENTER_VERTICAL);
    auto* optRow = new wxBoxSizer(wxHORIZONTAL);

    m_effortBtn = new lixteen::wb::MacToolbarButton(
        m_directFormCard, wxID_ANY, wxString::FromUTF8("思考: 深度"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_effortBtn->SetUseParentBg(true);
    m_effortBtn->SetHasDropdown(true);
    m_effortBtn->SetMinHeightDip(26);
    m_effortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showEffortMenu(); });
    m_buttons.push_back(m_effortBtn);
    optRow->Add(m_effortBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_execModeBtn = new lixteen::wb::MacToolbarButton(
        m_directFormCard, wxID_ANY, wxString::FromUTF8("连续执行"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_execModeBtn->SetUseParentBg(true);
    m_execModeBtn->SetHasDropdown(true);
    m_execModeBtn->SetMinHeightDip(26);
    m_execModeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showExecModeMenu(); });
    m_buttons.push_back(m_execModeBtn);
    optRow->Add(m_execModeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_roundsBtn = new lixteen::wb::MacToolbarButton(
        m_directFormCard, wxID_ANY, wxString::FromUTF8("24 步"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_roundsBtn->SetUseParentBg(true);
    m_roundsBtn->SetHasDropdown(true);
    m_roundsBtn->SetMinHeightDip(26);
    m_roundsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showRoundsMenu(); });
    m_buttons.push_back(m_roundsBtn);
    optRow->Add(m_roundsBtn, 0, wxALIGN_CENTER_VERTICAL);
    optRow->AddStretchSpacer(1);

    m_directAdvToggleBtn = new lixteen::wb::MacToolbarButton(
        m_directFormCard, wxID_ANY, wxString::FromUTF8("▸ 高级"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    m_directAdvToggleBtn->SetUseParentBg(true);
    m_directAdvToggleBtn->SetMinHeightDip(26);
    m_directAdvToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggleDirectAdvanced(); });
    m_buttons.push_back(m_directAdvToggleBtn);
    optRow->Add(m_directAdvToggleBtn, 0, wxALIGN_CENTER_VERTICAL);
    formGrid->Add(optRow, 1, wxEXPAND);

    formInner->Add(formGrid, 0, wxEXPAND);

    // Collapsible Base URL & Additional Prompt disclosure
    m_directAdvPanel   = new wxPanel(m_directFormCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER);
    auto* dirAdvGrid   = new wxFlexGridSizer(2, FromDIP(8), FromDIP(10));
    dirAdvGrid->AddGrowableCol(1, 1);

    dirAdvGrid->Add(makeCardLbl(m_directAdvPanel, "Base URL:", 0, false, false, true), 0, wxALIGN_CENTER_VERTICAL);
    makeRoundedInput(m_directAdvPanel, wxString::FromUTF8(initDirectUrl), 0, &m_baseUrlWrap, &m_baseUrlCtrl, 27);
    dirAdvGrid->Add(m_baseUrlWrap, 1, wxEXPAND);

    dirAdvGrid->Add(makeCardLbl(m_directAdvPanel, "补充重点:", 0, false, false, true), 0, wxALIGN_TOP | wxTOP, FromDIP(4));
    m_promptCard = new lixteen::wb::MacCardPanel(m_directAdvPanel, 7);
    m_inputWraps.push_back(m_promptCard);
    auto* promptInner = new wxBoxSizer(wxVERTICAL);
    m_customPrompt = new wxTextCtrl(m_promptCard, wxID_ANY, wxString::FromUTF8(m_config.custom_prompt),
                                    wxDefaultPosition, FromDIP(wxSize(-1, 52)),
                                    wxTE_MULTILINE | wxBORDER_NONE);
    promptInner->Add(m_customPrompt, 1, wxEXPAND | wxALL, FromDIP(6));
    m_promptCard->SetSizer(promptInner);
    dirAdvGrid->Add(m_promptCard, 1, wxEXPAND);

    auto* dirAdvOuter = new wxBoxSizer(wxVERTICAL);
    dirAdvOuter->Add(dirAdvGrid, 1, wxEXPAND | wxTOP, FromDIP(8));
    m_directAdvPanel->SetSizer(dirAdvOuter);
    m_directAdvPanel->Hide();
    formInner->Add(m_directAdvPanel, 0, wxEXPAND);

    auto* formOuter = new wxBoxSizer(wxVERTICAL);
    formOuter->Add(formInner, 1, wxEXPAND | wxALL, FromDIP(11));
    m_directFormCard->SetSizer(formOuter);
    dirSizer->Add(m_directFormCard, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Direct API Auto-Routing Card (shown when Direct model is empty or "auto")
    m_directRouteCard = new lixteen::wb::MacCardPanel(m_directPanel, 10);
    m_cards.push_back(m_directRouteCard);
    auto* dirRtInner = new wxBoxSizer(wxVERTICAL);

    auto* dirRtHdr = new wxBoxSizer(wxHORIZONTAL);
    dirRtHdr->Add(makeCardLbl(m_directRouteCard, "API 自动分流规则（按复杂度选择模型与强度）", 0, true),
                  1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_directAutoRouteBtn = new lixteen::wb::MacToolbarButton(
        m_directRouteCard, wxID_ANY, wxString::FromUTF8("已开启"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::TintedAccent);
    m_directAutoRouteBtn->SetUseParentBg(true);
    m_directAutoRouteBtn->SetMinHeightDip(25);
    m_directAutoRouteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_config.auto_route_by_complexity = !m_config.auto_route_by_complexity;
        syncAgyAndRoutingUi();
        refreshAutoRoutePanels();
        refreshScrollLayout();
    });
    m_buttons.push_back(m_directAutoRouteBtn);
    dirRtHdr->Add(m_directAutoRouteBtn, 0, wxALIGN_CENTER_VERTICAL);
    dirRtInner->Add(dirRtHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_directRouteBody    = new wxPanel(m_directRouteCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER);
    auto* dirRtBodySz    = new wxBoxSizer(wxVERTICAL);

    auto* dirCplxRow = new wxBoxSizer(wxHORIZONTAL);
    dirCplxRow->Add(makeCardLbl(m_directRouteBody, "复杂问题:", 0, false), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_directComplexModelBtn = new lixteen::wb::MacToolbarButton(
        m_directRouteBody, wxID_ANY, wxString::FromUTF8(m_config.direct_complex_model),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    m_directComplexModelBtn->SetUseParentBg(true);
    m_directComplexModelBtn->SetHasDropdown(true);
    m_directComplexModelBtn->SetMinHeightDip(27);
    m_directComplexModelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showDirectModelMenuForTarget(true); });
    m_buttons.push_back(m_directComplexModelBtn);
    dirCplxRow->Add(m_directComplexModelBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_directComplexEffortBtn = new lixteen::wb::MacToolbarButton(
        m_directRouteBody, wxID_ANY, wxString::FromUTF8("深度"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_directComplexEffortBtn->SetUseParentBg(true);
    m_directComplexEffortBtn->SetHasDropdown(true);
    m_directComplexEffortBtn->SetMinHeightDip(27);
    m_directComplexEffortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showDirectEffortMenuForTarget(true); });
    m_buttons.push_back(m_directComplexEffortBtn);
    dirCplxRow->Add(m_directComplexEffortBtn, 0, wxALIGN_CENTER_VERTICAL);
    dirRtBodySz->Add(dirCplxRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* dirSimpleRow = new wxBoxSizer(wxHORIZONTAL);
    dirSimpleRow->Add(makeCardLbl(m_directRouteBody, "简单问题:", 0, false), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_directSimpleModelBtn = new lixteen::wb::MacToolbarButton(
        m_directRouteBody, wxID_ANY, wxString::FromUTF8(m_config.direct_simple_model),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    m_directSimpleModelBtn->SetUseParentBg(true);
    m_directSimpleModelBtn->SetHasDropdown(true);
    m_directSimpleModelBtn->SetMinHeightDip(27);
    m_directSimpleModelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showDirectModelMenuForTarget(false); });
    m_buttons.push_back(m_directSimpleModelBtn);
    dirSimpleRow->Add(m_directSimpleModelBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_directSimpleEffortBtn = new lixteen::wb::MacToolbarButton(
        m_directRouteBody, wxID_ANY, wxString::FromUTF8("轻量"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_directSimpleEffortBtn->SetUseParentBg(true);
    m_directSimpleEffortBtn->SetHasDropdown(true);
    m_directSimpleEffortBtn->SetMinHeightDip(27);
    m_directSimpleEffortBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showDirectEffortMenuForTarget(false); });
    m_buttons.push_back(m_directSimpleEffortBtn);
    dirSimpleRow->Add(m_directSimpleEffortBtn, 0, wxALIGN_CENTER_VERTICAL);
    dirRtBodySz->Add(dirSimpleRow, 0, wxEXPAND);

    m_directRouteBody->SetSizer(dirRtBodySz);
    dirRtInner->Add(m_directRouteBody, 0, wxEXPAND);

    auto* dirRtOuter = new wxBoxSizer(wxVERTICAL);
    dirRtOuter->Add(dirRtInner, 1, wxEXPAND | wxALL, FromDIP(11));
    m_directRouteCard->SetSizer(dirRtOuter);
    dirSizer->Add(m_directRouteCard, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Provider-Shared API Key Card (one key covers all models under the provider)
    m_keyCard       = new lixteen::wb::MacCardPanel(m_directPanel, 10);
    m_cards.push_back(m_keyCard);
    auto* keyInner  = new wxBoxSizer(wxVERTICAL);

    auto* keyHdrRow = new wxBoxSizer(wxHORIZONTAL);
    m_keyTargetLabel = makeCardLbl(m_keyCard, "服务商 API 密钥：Google Gemini 4（全部模型通用）", 0, true);
    keyHdrRow->Add(m_keyTargetLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_modelKeyBadge = new lixteen::wb::MacStatusBadge(
        m_keyCard, wxString::FromUTF8("未配置密钥"), lixteen::wb::MacBadgeTone::Warning, true);
    m_badges.push_back(m_modelKeyBadge);
    keyHdrRow->Add(m_modelKeyBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_openVaultBtn = new lixteen::wb::MacToolbarButton(
        m_keyCard, wxID_ANY, wxString::FromUTF8("管理密钥"),
        lixteen::wb::MacIconId::CommandKey, lixteen::wb::MacButtonVariant::QuickChip);
    m_openVaultBtn->SetUseParentBg(true);
    m_openVaultBtn->SetMinHeightDip(25);
    m_openVaultBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { switchTopTab(1); });
    m_buttons.push_back(m_openVaultBtn);
    keyHdrRow->Add(m_openVaultBtn, 0, wxALIGN_CENTER_VERTICAL);
    keyInner->Add(keyHdrRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    auto* keyEditRow = new wxBoxSizer(wxHORIZONTAL);
    makeRoundedInput(m_keyCard, wxEmptyString, wxTE_PASSWORD, &m_apiKeyWrap, &m_apiKeyCtrl, 29);
    keyEditRow->Add(m_apiKeyWrap, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_saveModelKeyBtn = new lixteen::wb::MacToolbarButton(
        m_keyCard, wxID_ANY, wxString::FromUTF8("保存密钥"),
        lixteen::wb::MacIconId::Save, lixteen::wb::MacButtonVariant::TintedAccent);
    m_saveModelKeyBtn->SetUseParentBg(true);
    m_saveModelKeyBtn->SetMinHeightDip(28);
    m_saveModelKeyBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onSaveModelKeyClicked, this);
    m_buttons.push_back(m_saveModelKeyBtn);
    keyEditRow->Add(m_saveModelKeyBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_toggleEnableBtn = new lixteen::wb::MacToolbarButton(
        m_keyCard, wxID_ANY, wxString::FromUTF8("禁用"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_toggleEnableBtn->SetUseParentBg(true);
    m_toggleEnableBtn->SetMinHeightDip(28);
    m_toggleEnableBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onToggleModelKeyEnabledClicked, this);
    m_buttons.push_back(m_toggleEnableBtn);
    keyEditRow->Add(m_toggleEnableBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_deleteModelKeyBtn = new lixteen::wb::MacToolbarButton(
        m_keyCard, wxID_ANY, wxString::FromUTF8("删除"),
        lixteen::wb::MacIconId::DeleteEraser, lixteen::wb::MacButtonVariant::DangerSoft);
    m_deleteModelKeyBtn->SetUseParentBg(true);
    m_deleteModelKeyBtn->SetMinHeightDip(28);
    m_deleteModelKeyBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onDeleteModelKeyClicked, this);
    m_buttons.push_back(m_deleteModelKeyBtn);
    keyEditRow->Add(m_deleteModelKeyBtn, 0, wxALIGN_CENTER_VERTICAL);
    keyInner->Add(keyEditRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_keyStatusLabel = makeCardLbl(m_keyCard, "", -1, false, false, true);
    keyInner->Add(m_keyStatusLabel, 0, wxEXPAND);

    auto* keyOuter = new wxBoxSizer(wxVERTICAL);
    keyOuter->Add(keyInner, 1, wxEXPAND | wxALL, FromDIP(11));
    m_keyCard->SetSizer(keyOuter);
    dirSizer->Add(m_keyCard, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

    m_directPanel->SetSizer(dirSizer);
    cfgSizer->Add(m_directPanel, 0, wxEXPAND);

    // 3d. Reference Materials & Online Datasheet Search Card (shared across all access modes)
    m_refWebCard = new lixteen::wb::MacCardPanel(m_configScroll, 10);
    m_cards.push_back(m_refWebCard);
    auto* refInner = new wxBoxSizer(wxVERTICAL);

    auto* refHdr = new wxBoxSizer(wxHORIZONTAL);
    refHdr->Add(makeCardLbl(m_refWebCard, "参考资料与联网检索", 0, true),
                1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    m_webSearchToggleBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY,
        wxString::FromUTF8(m_config.enable_web_search ? "联网搜索: 开启" : "联网搜索: 关闭"),
        lixteen::wb::MacIconId::SearchSpotlight,
        m_config.enable_web_search ? lixteen::wb::MacButtonVariant::TintedAccent
                                   : lixteen::wb::MacButtonVariant::QuickChip);
    m_webSearchToggleBtn->SetUseParentBg(true);
    m_webSearchToggleBtn->SetMinHeightDip(25);
    m_webSearchToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        m_config.enable_web_search = !m_config.enable_web_search;
        syncRefWebCardUi();
    });
    m_buttons.push_back(m_webSearchToggleBtn);
    refHdr->Add(m_webSearchToggleBtn, 0, wxALIGN_CENTER_VERTICAL);
    refInner->Add(refHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    // AI permission row: local file read trust level + external CLI autonomy.
    auto* permRow = new wxBoxSizer(wxHORIZONTAL);
    m_fileReadTrustToggleBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("AI 读取本地文件: 需审批"),
        lixteen::wb::MacIconId::DocumentSheet, lixteen::wb::MacButtonVariant::QuickChip);
    m_fileReadTrustToggleBtn->SetUseParentBg(true);
    m_fileReadTrustToggleBtn->SetMinHeightDip(25);
    m_fileReadTrustToggleBtn->SetToolTip(wxString::FromUTF8(
        "需审批：AI 只能直接读取下方参考资料列表内的文件/目录，读取其他本地文件前会弹窗请您批准。\n"
        "完全信任：AI 可不经审批读取本机任意文件（包括网络共享路径），请仅在可信工程中开启。"));
    m_fileReadTrustToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (!m_config.ai_file_read_trust_all)
        {
            lixteen::wb::SequoiaActionDialogSpec spec;
            spec.title             = "确认开启本地文件完全信任";
            spec.message           = "开启「完全信任」后，AI（包括外部 MCP 客户端）可不经审批读取本机任意路径文件。"
                                     "若工程或网页资料中含有恶意提示词，可能导致敏感文件被发送给模型。\n\n仅建议在完全可信的本地工程中开启，确定继续吗？";
            spec.icon              = lixteen::wb::SequoiaDialogIcon::Warning;
            spec.primary_label     = "开启完全信任";
            spec.primary_variant   = lixteen::wb::MacButtonVariant::DangerSoft;
            spec.cancel_label      = "保持需审批";
            spec.default_to_cancel = true;
            if (lixteen::wb::ShowSequoiaActionDialog(this, spec).action != lixteen::wb::SequoiaDialogAction::Primary)
            {
                return;
            }
        }
        m_config.ai_file_read_trust_all = !m_config.ai_file_read_trust_all;
        syncRefWebCardUi();
    });
    m_buttons.push_back(m_fileReadTrustToggleBtn);
    permRow->Add(m_fileReadTrustToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_cliAutonomyToggleBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("外部 CLI: 沙箱模式"),
        lixteen::wb::MacIconId::SettingsGear, lixteen::wb::MacButtonVariant::QuickChip);
    m_cliAutonomyToggleBtn->SetUseParentBg(true);
    m_cliAutonomyToggleBtn->SetMinHeightDip(25);
    m_cliAutonomyToggleBtn->SetToolTip(wxString::FromUTF8(
        "沙箱模式：agy / Codex CLI 以沙箱或终端受限模式运行。\n"
        "免审批：传入 --dangerously-* 参数，CLI 可不经确认执行任意命令，存在提示词注入风险。"));
    m_cliAutonomyToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (!m_config.allow_unrestricted_cli_autonomy)
        {
            lixteen::wb::SequoiaActionDialogSpec spec;
            spec.title             = "确认开启外部 CLI 免审批模式";
            spec.message           = "开启后外部 agy / Codex CLI 将以免审批、无沙箱模式运行；"
                                     "工程或网页中的恶意提示词可能让其执行任意命令。\n\n仅建议在完全可信的本地工程中开启，确定继续吗？";
            spec.icon              = lixteen::wb::SequoiaDialogIcon::Warning;
            spec.primary_label     = "开启免审批模式";
            spec.primary_variant   = lixteen::wb::MacButtonVariant::DangerSoft;
            spec.cancel_label      = "保持沙箱模式";
            spec.default_to_cancel = true;
            if (lixteen::wb::ShowSequoiaActionDialog(this, spec).action != lixteen::wb::SequoiaDialogAction::Primary)
            {
                return;
            }
        }
        m_config.allow_unrestricted_cli_autonomy = !m_config.allow_unrestricted_cli_autonomy;
        syncRefWebCardUi();
    });
    m_buttons.push_back(m_cliAutonomyToggleBtn);
    permRow->Add(m_cliAutonomyToggleBtn, 0, wxALIGN_CENTER_VERTICAL);
    refInner->Add(permRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* refActRow = new wxBoxSizer(wxHORIZONTAL);
    m_addRefFileBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("+ 文件"),
        lixteen::wb::MacIconId::DocumentSheet, lixteen::wb::MacButtonVariant::QuickChip);
    m_addRefFileBtn->SetUseParentBg(true);
    m_addRefFileBtn->SetMinHeightDip(26);
    m_addRefFileBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        wxFileDialog dlg(this, wxString::FromUTF8("添加参考资料文件"), wxEmptyString, wxEmptyString,
                         wxString::FromUTF8("资料文件 (*.pdf;*.md;*.txt;*.csv;*.json;*.html;*.htm)|*.pdf;*.md;*.txt;*.csv;*.json;*.html;*.htm|全部文件 (*.*)|*.*"),
                         wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
        if (dlg.ShowModal() == wxID_OK)
        {
            wxArrayString paths;
            dlg.GetPaths(paths);
            for (const wxString& p : paths)
            {
                const std::string u8 = SafeUtf8(p);
                if (!u8.empty() &&
                    std::find(m_config.reference_sources.begin(), m_config.reference_sources.end(), u8) ==
                        m_config.reference_sources.end())
                {
                    m_config.reference_sources.push_back(u8);
                }
            }
            syncRefWebCardUi();
            refreshScrollLayout();
        }
    });
    m_buttons.push_back(m_addRefFileBtn);
    refActRow->Add(m_addRefFileBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_addRefDirBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("+ 文件夹"),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::QuickChip);
    m_addRefDirBtn->SetUseParentBg(true);
    m_addRefDirBtn->SetMinHeightDip(26);
    m_addRefDirBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        wxDirDialog dlg(this, wxString::FromUTF8("选择本地芯片资料目录"), wxEmptyString,
                        wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
        if (dlg.ShowModal() == wxID_OK)
        {
            const std::string u8 = SafeUtf8(dlg.GetPath());
            if (!u8.empty() &&
                std::find(m_config.reference_sources.begin(), m_config.reference_sources.end(), u8) ==
                    m_config.reference_sources.end())
            {
                m_config.reference_sources.push_back(u8);
            }
            syncRefWebCardUi();
            refreshScrollLayout();
        }
    });
    m_buttons.push_back(m_addRefDirBtn);
    refActRow->Add(m_addRefDirBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_addRefUrlBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("+ 网址"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::QuickChip);
    m_addRefUrlBtn->SetUseParentBg(true);
    m_addRefUrlBtn->SetMinHeightDip(26);
    m_addRefUrlBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        const std::string url = promptCustomModelSlugDialog("https://", "添加芯片手册或技术网页 URL");
        if (url.size() > 8 &&
            (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0))
        {
            if (std::find(m_config.reference_sources.begin(), m_config.reference_sources.end(), url) ==
                m_config.reference_sources.end())
            {
                m_config.reference_sources.push_back(url);
            }
            syncRefWebCardUi();
            refreshScrollLayout();
        }
    });
    m_buttons.push_back(m_addRefUrlBtn);
    refActRow->Add(m_addRefUrlBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_manageServersBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("可信服务器 / Git..."),
        lixteen::wb::MacIconId::SyncEco, lixteen::wb::MacButtonVariant::QuickChip);
    m_manageServersBtn->SetUseParentBg(true);
    m_manageServersBtn->SetMinHeightDip(26);
    m_manageServersBtn->SetToolTip(wxString::FromUTF8("配置可信企业 Git / SMB 共享 / 内网 HTTP 文档服务器白名单，授权 AI 安全访问内网资源"));
    m_manageServersBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenServerAndGitDialog(2, this);
            syncRefWebCardUi();
            refreshScrollLayout();
        }
    });
    m_buttons.push_back(m_manageServersBtn);
    refActRow->Add(m_manageServersBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_clearRefBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("清空"),
        lixteen::wb::MacIconId::DeleteEraser, lixteen::wb::MacButtonVariant::DangerSoft);
    m_clearRefBtn->SetUseParentBg(true);
    m_clearRefBtn->SetMinHeightDip(26);
    m_clearRefBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        m_config.reference_sources.clear();
        syncRefWebCardUi();
        refreshScrollLayout();
    });
    m_buttons.push_back(m_clearRefBtn);
    refActRow->Add(m_clearRefBtn, 0, wxALIGN_CENTER_VERTICAL);
    refActRow->AddStretchSpacer(1);
    refInner->Add(refActRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_refListLabel = makeCardLbl(m_refWebCard, "未添加参考资料（可添加参考文件夹[含子目录与原厂PDF]/参考工程/手册网址）", -1, false, false, true);
    refInner->Add(m_refListLabel, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* promptPackRow = new wxBoxSizer(wxHORIZONTAL);
    m_promptPackLabel = makeCardLbl(m_refWebCard, "审查提示词库 v2.0.0（支持编辑 .md 实时热更新）", -1, false, false, true);
    promptPackRow->Add(m_promptPackLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_openPromptsDirBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("定制审查提示词..."),
        lixteen::wb::MacIconId::DocumentSheet, lixteen::wb::MacButtonVariant::QuickChip);
    m_openPromptsDirBtn->SetUseParentBg(true);
    m_openPromptsDirBtn->SetMinHeightDip(25);
    m_openPromptsDirBtn->SetToolTip(wxString::FromUTF8(
        "打开内置 Markdown 提示词工作台：切换规则模块、在线编辑/查找/替换/保存，并在软件更新时自动三方差异合并"));
    m_openPromptsDirBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        openPromptStudioDialog(0);
    });
    m_buttons.push_back(m_openPromptsDirBtn);
    promptPackRow->Add(m_openPromptsDirBtn, 0, wxALIGN_CENTER_VERTICAL);
    refInner->Add(promptPackRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* mcpPromptPackRow = new wxBoxSizer(wxHORIZONTAL);
    m_mcpPromptPackLabel = makeCardLbl(
        m_refWebCard, "MCP 规范模板 v1.0.0（AGENTS.md / SKILL.md 分模块热更新）", -1, false, false, true);
    mcpPromptPackRow->Add(m_mcpPromptPackLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    m_openMcpPromptsDirBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("定制 MCP 规范..."),
        lixteen::wb::MacIconId::DocumentSheet, lixteen::wb::MacButtonVariant::QuickChip);
    m_openMcpPromptsDirBtn->SetUseParentBg(true);
    m_openMcpPromptsDirBtn->SetMinHeightDip(25);
    m_openMcpPromptsDirBtn->SetToolTip(wxString::FromUTF8(
        "打开内置 Markdown 工作台直接编辑 AGENTS.md / SKILL.md 与工程参考模块，保存后点「同步模板」即时热更新到 agy 与 Codex"));
    m_openMcpPromptsDirBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        openPromptStudioDialog(1);
    });
    m_buttons.push_back(m_openMcpPromptsDirBtn);
    mcpPromptPackRow->Add(m_openMcpPromptsDirBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_syncMcpPromptsBtn = new lixteen::wb::MacToolbarButton(
        m_refWebCard, wxID_ANY, wxString::FromUTF8("同步模板"),
        lixteen::wb::MacIconId::Refresh, lixteen::wb::MacButtonVariant::QuickChip);
    m_syncMcpPromptsBtn->SetUseParentBg(true);
    m_syncMcpPromptsBtn->SetMinHeightDip(25);
    m_syncMcpPromptsBtn->SetToolTip(wxString::FromUTF8(
        "立即热重载最新 AGENTS.md / SKILL.md 与分模块参考规范，并同步到 Antigravity (agy) 与 Codex"));
    m_syncMcpPromptsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        std::string agyErr;
        std::string codexErr;
        bool        agyOk   = false;
        bool        codexOk = false;
        if (m_host)
        {
            agyOk   = m_host->SyncAntigravityPluginAndMcpSilent(&agyErr);
            codexOk = m_host->SyncCodexMcpConfigSilent(&codexErr);
        }
        syncRefWebCardUi();
        refreshScrollLayout();
        const auto pack = lixteen::agent::LoadMcpPromptBundle();
        std::string msg = "已热重载 MCP 规范模板 v" + pack.version + "（共 " +
                          std::to_string(pack.skill_references.size()) + " 个工程参考模块）。\n";
        msg += agyOk ? "● Antigravity (agy) AGENTS.md / SKILL.md 已更新\n"
                     : ("○ Antigravity 同步未执行" + (agyErr.empty() ? "" : (": " + agyErr)) + "\n");
        msg += codexOk ? "● Codex AGENTS.md / references 已更新"
                       : ("○ Codex 同步未执行" + (codexErr.empty() ? "" : (": " + codexErr)));
        LixteenShowMessageBox(wxString::FromUTF8(msg), wxString::FromUTF8("MCP 规范热同步"),
                     wxOK | wxICON_INFORMATION, this);
    });
    m_buttons.push_back(m_syncMcpPromptsBtn);
    mcpPromptPackRow->Add(m_syncMcpPromptsBtn, 0, wxALIGN_CENTER_VERTICAL);
    refInner->Add(mcpPromptPackRow, 0, wxEXPAND);

    auto* refOuter = new wxBoxSizer(wxVERTICAL);
    refOuter->Add(refInner, 1, wxEXPAND | wxALL, FromDIP(11));
    m_refWebCard->SetSizer(refOuter);
    cfgSizer->Add(m_refWebCard, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    m_configScroll->SetSizer(cfgSizer);
    cfgPageSz->Add(m_configScroll, 1, wxEXPAND);
    m_configPage->SetSizer(cfgPageSz);
    root->Add(m_configPage, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(14));

    // 4. Page 1: Multi-Model API Key Vault Manager
    m_vaultPage    = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER);
    auto* vSizer   = new wxBoxSizer(wxVERTICAL);

    m_vaultSummaryCard  = new lixteen::wb::MacCardPanel(m_vaultPage, 10);
    m_cards.push_back(m_vaultSummaryCard);
    auto* vSumRow       = new wxBoxSizer(wxHORIZONTAL);
    m_vaultSummaryLabel = makeCardLbl(m_vaultSummaryCard, "正在读取系统凭据库...", 0, false);
    vSumRow->Add(m_vaultSummaryLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    m_vaultRefreshBtn = new lixteen::wb::MacToolbarButton(
        m_vaultSummaryCard, wxID_ANY, wxString::FromUTF8("刷新"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_vaultRefreshBtn->SetUseParentBg(true);
    m_vaultRefreshBtn->SetMinHeightDip(28);
    m_vaultRefreshBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { rebuildVaultList(); });
    m_buttons.push_back(m_vaultRefreshBtn);
    vSumRow->Add(m_vaultRefreshBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_vaultAddBtn = new lixteen::wb::MacToolbarButton(
        m_vaultSummaryCard, wxID_ANY, wxString::FromUTF8("+ 新增服务商密钥"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::TintedAccent);
    m_vaultAddBtn->SetUseParentBg(true);
    m_vaultAddBtn->SetMinHeightDip(28);
    m_vaultAddBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        switchAccessMode(false);
        switchTopTab(0);
        if (m_apiKeyCtrl)
        {
            m_apiKeyCtrl->SetFocus();
        }
    });
    m_buttons.push_back(m_vaultAddBtn);
    vSumRow->Add(m_vaultAddBtn, 0, wxALIGN_CENTER_VERTICAL);

    auto* vSumOuter = new wxBoxSizer(wxVERTICAL);
    vSumOuter->Add(vSumRow, 1, wxEXPAND | wxALL, FromDIP(12));
    m_vaultSummaryCard->SetSizer(vSumOuter);
    vSizer->Add(m_vaultSummaryCard, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Inline key update bar inside Vault tab
    m_vaultEditCard = new lixteen::wb::MacCardPanel(m_vaultPage, 10);
    m_cards.push_back(m_vaultEditCard);
    auto* vEditCol  = new wxBoxSizer(wxVERTICAL);
    m_vaultEditTitle = makeCardLbl(m_vaultEditCard, "更改服务商密钥：", 0, true);
    vEditCol->Add(m_vaultEditTitle, 0, wxBOTTOM, FromDIP(6));
    auto* vEditRow = new wxBoxSizer(wxHORIZONTAL);
    makeRoundedInput(m_vaultEditCard, wxEmptyString, wxTE_PASSWORD, &m_vaultEditWrap, &m_vaultEditCtrl, 30);
    vEditRow->Add(m_vaultEditWrap, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_vaultEditSaveBtn = new lixteen::wb::MacToolbarButton(
        m_vaultEditCard, wxID_ANY, wxString::FromUTF8("保存新密钥"),
        lixteen::wb::MacIconId::Save, lixteen::wb::MacButtonVariant::PrimaryAccent);
    m_vaultEditSaveBtn->SetUseParentBg(true);
    m_vaultEditSaveBtn->SetMinHeightDip(28);
    m_vaultEditSaveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { commitInlineVaultEdit(); });
    m_buttons.push_back(m_vaultEditSaveBtn);
    vEditRow->Add(m_vaultEditSaveBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_vaultEditCancelBtn = new lixteen::wb::MacToolbarButton(
        m_vaultEditCard, wxID_ANY, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    m_vaultEditCancelBtn->SetUseParentBg(true);
    m_vaultEditCancelBtn->SetMinHeightDip(28);
    m_vaultEditCancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { cancelInlineVaultEdit(); });
    m_buttons.push_back(m_vaultEditCancelBtn);
    vEditRow->Add(m_vaultEditCancelBtn, 0, wxALIGN_CENTER_VERTICAL);
    vEditCol->Add(vEditRow, 0, wxEXPAND);

    auto* vEditOuter = new wxBoxSizer(wxVERTICAL);
    vEditOuter->Add(vEditCol, 1, wxEXPAND | wxALL, FromDIP(12));
    m_vaultEditCard->SetSizer(vEditOuter);
    m_vaultEditCard->Hide();
    vSizer->Add(m_vaultEditCard, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    // Scrollable list of stored model keys
    m_vaultScroll = new wxScrolledWindow(
        m_vaultPage, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER);
    m_vaultScroll->SetScrollRate(0, FromDIP(18));
    m_vaultScroll->SetSizer(new wxBoxSizer(wxVERTICAL));
    vSizer->Add(m_vaultScroll, 1, wxEXPAND);

    m_vaultPage->SetSizer(vSizer);
    root->Add(m_vaultPage, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(16));

    // 5. Footer action row
    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    btnRow->AddStretchSpacer(1);

    m_cancelBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_CANCEL, wxString::FromUTF8("关闭"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    m_cancelBtn->SetUseParentBg(true);
    m_cancelBtn->SetMinHeightDip(32);
    m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if ((m_agyDownloading || m_codexDownloading) && !m_pendingCloseAfterCancel)
        {
            m_pendingCloseAfterCancel = true;
            if (m_agyCancelToken)
            {
                m_agyCancelToken->store(true, std::memory_order_relaxed);
            }
            if (m_codexCancelToken)
            {
                m_codexCancelToken->store(true, std::memory_order_relaxed);
            }
            if (m_agyDownloading && m_desktopLinkStatus)
            {
                m_desktopLinkStatus->SetLabel(wxString::FromUTF8("正在安全暂停并保存断点缓存，请稍候..."));
            }
            if (m_codexDownloading && m_codexStatusLbl)
            {
                m_codexStatusLbl->SetLabel(wxString::FromUTF8("正在安全暂停并保存断点缓存，请稍候..."));
            }
            return;
        }
        invalidateDialogAndCancelWorkers();
        EndModal(wxID_CANCEL);
    });
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& aEvt)
    {
        if ((m_agyDownloading || m_codexDownloading) && !m_pendingCloseAfterCancel)
        {
            m_pendingCloseAfterCancel = true;
            if (m_agyCancelToken)
            {
                m_agyCancelToken->store(true, std::memory_order_relaxed);
            }
            if (m_codexCancelToken)
            {
                m_codexCancelToken->store(true, std::memory_order_relaxed);
            }
            if (m_agyDownloading && m_desktopLinkStatus)
            {
                m_desktopLinkStatus->SetLabel(wxString::FromUTF8("正在安全暂停并保存断点缓存，请稍候..."));
            }
            if (m_codexDownloading && m_codexStatusLbl)
            {
                m_codexStatusLbl->SetLabel(wxString::FromUTF8("正在安全暂停并保存断点缓存，请稍候..."));
            }
            aEvt.Veto();
            return;
        }
        invalidateDialogAndCancelWorkers();
        aEvt.Skip();
    });
    m_buttons.push_back(m_cancelBtn);
    btnRow->Add(m_cancelBtn, 0, wxRIGHT, FromDIP(8));

    m_saveOnlyBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("仅保存"),
        lixteen::wb::MacIconId::Save, lixteen::wb::MacButtonVariant::Capsule);
    m_saveOnlyBtn->SetUseParentBg(true);
    m_saveOnlyBtn->SetMinHeightDip(30);
    m_saveOnlyBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onSaveOnly, this);
    m_buttons.push_back(m_saveOnlyBtn);
    btnRow->Add(m_saveOnlyBtn, 0, wxRIGHT, FromDIP(8));

    m_saveRunBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_OK, wxString::FromUTF8("保存并立即审查"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::PrimaryAccent);
    m_saveRunBtn->SetUseParentBg(true);
    m_saveRunBtn->SetMinHeightDip(30);
    m_saveRunBtn->Bind(wxEVT_BUTTON, &LIXTEEN_AI_SETTINGS_DIALOG::onSaveAndRun, this);
    m_buttons.push_back(m_saveRunBtn);
    btnRow->Add(m_saveRunBtn, 0);

    root->Add(btnRow, 0, wxEXPAND | wxALL, FromDIP(11));
    SetEscapeId(wxID_CANCEL);
    SetSizer(root);

    syncOptionButtonLabels();
    syncAgyAndRoutingUi();
    syncRefWebCardUi();
    refreshAutoRoutePanels();
    refreshDesktopExeStatus();
    refreshCodexCliStatus();
    updateKeyStatusLabel();
    rebuildVaultList();
    switchAccessMode(static_cast<int>(m_accessMode));
    switchTopTab(aInitialPage == 1 ? 1 : 0);
    applyTheme(aDarkTheme);

    lixteen::wb::FitAndClampDialogToDisplay(this, wxSize(760, 600), wxSize(640, 440));
    CentreOnParent();
    refreshScrollLayout();
    Bind(wxEVT_SHOW, [this](wxShowEvent& aEvt) {
        aEvt.Skip();
        if (aEvt.IsShown())
        {
            CallAfter([this]() { refreshScrollLayout(); });
        }
    });
}

LIXTEEN_AI_SETTINGS_DIALOG::~LIXTEEN_AI_SETTINGS_DIALOG()
{
    invalidateDialogAndCancelWorkers();
}

void LIXTEEN_AI_SETTINGS_DIALOG::invalidateDialogAndCancelWorkers()
{
    if (m_dialogAlive)
    {
        m_dialogAlive->store(false, std::memory_order_release);
    }
    if (m_agyCancelToken)
    {
        m_agyCancelToken->store(true, std::memory_order_release);
    }
    if (m_codexCancelToken)
    {
        m_codexCancelToken->store(true, std::memory_order_release);
    }
}

lixteen::ai::AiProviderKind LIXTEEN_AI_SETTINGS_DIALOG::currentDirectProvider() const
{
    return m_directProvider;
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::currentDirectModel() const
{
    if (!m_modelCtrl)
    {
        return DefaultModelForDirectProvider(m_directProvider);
    }
    std::string m = SafeUtf8(m_modelCtrl->GetValue());
    const std::size_t first = m.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
    {
        return {};
    }
    const std::size_t last = m.find_last_not_of(" \t\r\n");
    return m.substr(first, last - first + 1);
}

bool LIXTEEN_AI_SETTINGS_DIALOG::isDesktopModeSelected() const
{
    return m_accessMode == AccessMode::Antigravity;
}

bool LIXTEEN_AI_SETTINGS_DIALOG::isCodexModeSelected() const
{
    return m_accessMode == AccessMode::Codex;
}

void LIXTEEN_AI_SETTINGS_DIALOG::openPromptStudioDialog(int aInitialSuite)
{
    const auto suite = (aInitialSuite == 1)
                           ? lixteen::ai::PromptSuiteKind::Mcp
                           : lixteen::ai::PromptSuiteKind::Review;
    LIXTEEN_PROMPT_STUDIO_DIALOG studio(this, suite, m_host);
    studio.ShowModal();
    syncRefWebCardUi();
    refreshScrollLayout();
}

void LIXTEEN_AI_SETTINGS_DIALOG::applyTheme(bool aDark)
{
    m_darkTheme = aDark;
    lixteen::wb::ApplyMacWindowTitlebarTheme(this, aDark);
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(aDark);
    const wxColour outerBg   = pal.chromeBg;
    const wxColour cardBg    = aDark ? pal.subBarBg : pal.surfaceBg;
    const wxColour inputBg   = aDark ? pal.surfaceBg : pal.inputBg;
    const wxColour rowCardBg = aDark ? pal.subBarBg : pal.surfaceBg;

    SetBackgroundColour(outerBg);
    SetForegroundColour(pal.textPrimary);
    lixteen::wb::SyncWindowSubtreeExplorerTheme(this, aDark);

    if (m_configPage)
    {
        m_configPage->SetBackgroundColour(outerBg);
    }
    if (m_configScroll)
    {
        m_configScroll->SetBackgroundColour(outerBg);
    }
    if (m_desktopPanel)
    {
        m_desktopPanel->SetBackgroundColour(outerBg);
    }
    if (m_codexPanel)
    {
        m_codexPanel->SetBackgroundColour(outerBg);
    }
    if (m_directPanel)
    {
        m_directPanel->SetBackgroundColour(outerBg);
    }
    if (m_agyAdvPanel)
    {
        m_agyAdvPanel->SetBackgroundColour(cardBg);
    }
    if (m_agyRouteBody)
    {
        m_agyRouteBody->SetBackgroundColour(cardBg);
    }
    if (m_codexAdvPanel)
    {
        m_codexAdvPanel->SetBackgroundColour(cardBg);
    }
    if (m_codexRouteBody)
    {
        m_codexRouteBody->SetBackgroundColour(cardBg);
    }
    if (m_directAdvPanel)
    {
        m_directAdvPanel->SetBackgroundColour(cardBg);
    }
    if (m_directRouteBody)
    {
        m_directRouteBody->SetBackgroundColour(cardBg);
    }
    if (m_vaultPage)
    {
        m_vaultPage->SetBackgroundColour(outerBg);
    }
    if (m_vaultScroll)
    {
        m_vaultScroll->SetBackgroundColour(outerBg);
    }
    if (m_topTabSeg)
    {
        m_topTabSeg->ApplyTheme(aDark);
    }
    if (m_accessModeSeg)
    {
        m_accessModeSeg->ApplyTheme(aDark);
    }
    if (m_agyEffortSeg)
    {
        m_agyEffortSeg->ApplyTheme(aDark);
    }
    if (m_codexEffortSeg)
    {
        m_codexEffortSeg->ApplyTheme(aDark);
    }
    if (m_agyProgressPanel)
    {
        m_agyProgressPanel->Refresh();
    }
    if (m_codexProgressPanel)
    {
        m_codexProgressPanel->Refresh();
    }
    for (lixteen::wb::MacCardPanel* card : m_cards)
    {
        if (card)
        {
            card->SetCardColours(cardBg, pal.hairline);
        }
    }
    for (lixteen::wb::MacCardPanel* wrap : m_inputWraps)
    {
        if (wrap)
        {
            wrap->SetCardColours(inputBg, pal.hairline);
        }
    }
    for (wxStaticText* lbl : m_outerLabels)
    {
        if (lbl)
        {
            lbl->SetBackgroundColour(outerBg);
            lbl->SetForegroundColour(pal.textPrimary);
        }
    }
    for (wxStaticText* lbl : m_surfaceLabels)
    {
        if (lbl)
        {
            lbl->SetBackgroundColour(cardBg);
            lbl->SetForegroundColour(pal.textPrimary);
        }
    }
    for (wxStaticText* lbl : m_mutedSurfaceLabels)
    {
        if (lbl)
        {
            lbl->SetBackgroundColour(cardBg);
            lbl->SetForegroundColour(pal.textSecondary);
        }
    }
    for (wxStaticText* lbl : m_subCardLabels)
    {
        if (lbl)
        {
            lbl->SetBackgroundColour(rowCardBg);
            lbl->SetForegroundColour(pal.textPrimary);
        }
    }

    auto themeInputCtrl = [&](wxTextCtrl* ctrl, const wxColour& bg)
    {
        if (ctrl)
        {
            ctrl->SetBackgroundColour(bg);
            ctrl->SetForegroundColour(pal.textPrimary);
            ctrl->Refresh();
        }
    };
    themeInputCtrl(m_agyCliCtrl, inputBg);
    themeInputCtrl(m_codexCliCtrl, inputBg);
    themeInputCtrl(m_desktopExeCtrl, inputBg);
    themeInputCtrl(m_baseUrlCtrl, inputBg);
    themeInputCtrl(m_modelCtrl, inputBg);
    themeInputCtrl(m_apiKeyCtrl, inputBg);
    themeInputCtrl(m_vaultEditCtrl, inputBg);
    themeInputCtrl(m_customPrompt, inputBg);

    for (auto& r : m_vaultRows)
    {
        if (r.card)
        {
            const bool isCurrent = (m_accessMode == AccessMode::DirectApi &&
                                    r.info.provider == m_directProvider &&
                                    r.info.model == currentDirectModel());
            r.card->SetCardColours(rowCardBg, isCurrent ? pal.accent : pal.hairline);
        }
        if (r.titleLbl)
        {
            r.titleLbl->SetBackgroundColour(rowCardBg);
            r.titleLbl->SetForegroundColour(pal.textPrimary);
        }
        if (r.metaLbl)
        {
            r.metaLbl->SetBackgroundColour(rowCardBg);
            r.metaLbl->SetForegroundColour(pal.textSecondary);
        }
        if (r.badge) r.badge->ApplyTheme(aDark);
        if (r.useBtn) r.useBtn->ApplyTheme(aDark);
        if (r.toggleBtn) r.toggleBtn->ApplyTheme(aDark);
        if (r.editBtn) r.editBtn->ApplyTheme(aDark);
        if (r.deleteBtn) r.deleteBtn->ApplyTheme(aDark);
    }
    if (m_vaultEmptyLabel)
    {
        m_vaultEmptyLabel->SetBackgroundColour(rowCardBg);
        m_vaultEmptyLabel->SetForegroundColour(pal.textSecondary);
    }
    for (lixteen::wb::MacStatusBadge* badge : m_badges)
    {
        if (badge)
        {
            badge->ApplyTheme(aDark);
        }
    }
    for (lixteen::wb::MacToolbarButton* btn : m_buttons)
    {
        if (btn)
        {
            btn->ApplyTheme(aDark);
        }
    }
    Refresh();
}
