#include "kicad_wb/lixteen_help_center_dialog.h"
#include "kicad_wb/lixteen_webview_shared.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"
#include "lixteen/version.h"
#include "lixteen/workbench/help_center_catalog.h"

#include <json_common.h>
#include <kicad_manager_frame.h>
#include <pgm_base.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/weakref.h>
#include <wx/webview.h>

#include <cctype>
#include <cstdio>
#include <sstream>

namespace lixteen::wb
{

namespace
{

using lixteen::util::PathToUtf8;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

wxWeakRef<LIXTEEN_HELP_CENTER_DIALOG> g_openHelpDialog;

std::string EncodeLocalFilePathToFileUrl(const std::filesystem::path& aPath)
{
    std::string utf8 = PathToUtf8(aPath);
    for (char& ch : utf8)
    {
        if (ch == '\\') ch = '/';
    }
    const bool  startsWithSlash = !utf8.empty() && utf8.front() == '/';
    std::string out             = startsWithSlash ? "file://" : "file:///";
    out.reserve(utf8.size() * 2 + 12);
    for (unsigned char c : utf8)
    {
        if (std::isalnum(c) || c == '/' || c == ':' || c == '-' || c == '_' || c == '.' || c == '~')
        {
            out.push_back(static_cast<char>(c));
        }
        else
        {
            char hex[4]{};
            std::snprintf(hex, sizeof(hex), "%%%02X", static_cast<unsigned int>(c));
            out += hex;
        }
    }
    return out;
}

bool IsAllowedLocalHelpUrl(std::string_view aUrl, std::string_view aExpectedLower)
{
    const std::string low = ToLowerAscii(TrimAscii(aUrl));
    if (low.empty() || low == "about:blank" || low == "about:srcdoc")
    {
        return true;
    }
    if (aExpectedLower.empty())
    {
        return false;
    }
    if (low == aExpectedLower)
    {
        return true;
    }
    // Allow fragment/query navigation on the exact bundled index.html only
    if (low.size() > aExpectedLower.size() &&
        low.compare(0, aExpectedLower.size(), aExpectedLower) == 0 &&
        (low[aExpectedLower.size()] == '#' || low[aExpectedLower.size()] == '?'))
    {
        return true;
    }
    return false;
}

std::string ThemeModeToHelpKey(LIXTEEN_THEME_MODE aMode)
{
    switch (aMode)
    {
    case LIXTEEN_THEME_MODE::DARK:    return "dark";
    case LIXTEEN_THEME_MODE::EYECARE: return "eyecare";
    case LIXTEEN_THEME_MODE::LIGHT:   return "light";
    }
    return "light";
}

}  // namespace

LIXTEEN_HELP_CENTER_DIALOG::LIXTEEN_HELP_CENTER_DIALOG(wxWindow*               aParent,
                                                       LIXTEEN_WORKBENCH_HOST* aHost,
                                                       const std::string&      aInitialSection)
    : wxDialog(aParent, wxID_ANY,
               Wx("ViaLeap 帮助中心与交互教程"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxMINIMIZE_BOX | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_themeMode(aHost ? aHost->GetWorkbenchThemeMode() : LixteenGetActiveThemeMode())
    , m_pendingSection(aInitialSection.empty() ? "quickstart" : aInitialSection)
{
    LixteenApplyAppWindowIcon(this);

    const wxScopedCharBuffer    exeUtf8 = wxStandardPaths::Get().GetExecutablePath().ToUTF8();
    const std::filesystem::path exePath = lixteen::util::PathFromUtf8(exeUtf8 ? exeUtf8.data() : "");
    m_helpHtmlPath = lixteen::workbench::ResolveHelpCenterHtmlPath(exePath.parent_path());
    if (!m_helpHtmlPath.empty())
    {
        m_expectedFileUrlLower = ToLowerAscii(EncodeLocalFilePathToFileUrl(m_helpHtmlPath));
    }

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Top Sequoia Header Chrome
    m_headerCard = new MacCardPanel(this, 10);
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);

    auto* brandIcon = new wxStaticBitmap(m_headerCard, wxID_ANY, RenderLixteenBrandBitmap(FromDIP(26)));
    hdrRow->Add(brandIcon, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(10));

    auto* titleCol = new wxBoxSizer(wxVERTICAL);
    auto* nameRow  = new wxBoxSizer(wxHORIZONTAL);
    m_titleLbl     = new wxStaticText(m_headerCard, wxID_ANY, Wx("帮助与文档中心"));
    LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    nameRow->Add(m_titleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    m_verBadge = new MacStatusBadge(m_headerCard, Wx("v" + std::string(lixteen::kVersion)),
                                    MacBadgeTone::Accent, false);
    nameRow->Add(m_verBadge, 0, wxALIGN_CENTER_VERTICAL);
    titleCol->Add(nameRow, 0, wxBOTTOM, FromDIP(1));

    m_subLbl = new wxStaticText(m_headerCard, wxID_ANY,
                                Wx("全模块实操教程 · 参数词典 · 8 项交互演示 · 本机实时快捷键速查 (F1)"),
                                wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    LixteenSetWindowFontRole(m_subLbl, LIXTEEN_FONT_ROLE::CAPTION);
    titleCol->Add(m_subLbl, 0, wxEXPAND);
    hdrRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP(7));

    auto addHeaderBtn = [&](const char* aLabel, MacIconId aIcon, MacButtonVariant aVar,
                            std::function<void()> aCb) -> MacToolbarButton* {
        auto* btn = new MacToolbarButton(m_headerCard, wxID_ANY, Wx(aLabel), aIcon, aVar);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(28);
        btn->Bind(wxEVT_BUTTON, [cb = std::move(aCb)](wxCommandEvent&) { cb(); });
        hdrRow->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
        return btn;
    };

    m_quickStartBtn = addHeaderBtn("快速上手", MacIconId::HomeWelcome, MacButtonVariant::Capsule,
                                   [this]() { NavigateToSection("quickstart"); });
    m_shortcutsBtn  = addHeaderBtn("快捷键速查", MacIconId::CommandKey, MacButtonVariant::Capsule,
                                   [this]() { NavigateToSection("hotkeys"); });
    m_customKeysBtn = addHeaderBtn("自定义快捷键", MacIconId::Properties, MacButtonVariant::Capsule,
                                   [this]() { dispatchHostAction("open_hotkeys"); });
    m_settingsBtn   = addHeaderBtn("设置中心", MacIconId::SettingsGear, MacButtonVariant::Capsule,
                                   [this]() { dispatchHostAction("open_settings"); });
    m_refreshBtn    = addHeaderBtn("同步键位", MacIconId::Refresh, MacButtonVariant::Capsule,
                                   [this]() { RefreshLiveShortcuts(); });
    hdrRow->AddSpacer(FromDIP(10));

    m_headerCard->SetSizer(hdrRow);
    root->Add(m_headerCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // Host container for embedded Edge WebView2 Interactive Help App (100% offline local file).
    // Mounted asynchronously on the first tick after Show() so cold F1 open renders its Sequoia
    // window frame immediately (< 12 ms) without blocking on Edge WebView2 environment startup.
    m_webHostPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                 wxBORDER_NONE | wxCLIP_CHILDREN);
    m_webHostPanel->SetBackgroundColour(GetMacPalette(m_themeMode).surfaceBg);
    m_webHostPanel->SetSizer(new wxBoxSizer(wxVERTICAL));
    root->Add(m_webHostPanel, 1, wxEXPAND | wxALL, FromDIP(10));

    auto alive = m_aliveFlag;
    CallAfter([this, alive]() {
        if (alive && alive->load() && !m_closing && !IsBeingDeleted())
            initWebViewDeferred();
    });

    m_closeWaitTimer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        ++m_closeWaitTicks;
        if (m_webViewReady || m_webViewCreateFailed || m_closeWaitTicks >= 40)
        {
            finishSafeClose();
        }
    });

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& ev) {
        const bool appClosing =
            !ev.CanVeto() || (m_host && m_host->IsAppClosing()) ||
            (PgmOrNull() && Pgm().m_Quitting);
        if (m_allowFinalClose || appClosing)
        {
            m_closeWaitTimer.Stop();
            m_closing         = true;
            m_allowFinalClose = true;
            Hide();
            ev.Skip();
            return;
        }
        ev.Veto();
        requestSafeClose();
    });

    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& ev) {
        if (ev.GetKeyCode() == WXK_ESCAPE)
        {
            requestSafeClose();
            return;
        }
        ev.Skip();
    });

    SetSizer(root);
    FitAndClampDialogToDisplay(this, wxSize(1180, 780), wxSize(860, 580));
    ApplyThemeMode(m_themeMode);
    LixteenApplyUiFontToWindowTree(this);
    CenterOnParent();
}

LIXTEEN_HELP_CENTER_DIALOG::~LIXTEEN_HELP_CENTER_DIALOG()
{
    m_aliveFlag->store(false);
    m_closeWaitTimer.Stop();
}

void LIXTEEN_HELP_CENTER_DIALOG::initWebViewDeferred()
{
    if (m_webViewInitStarted || m_closing || IsBeingDeleted() || !m_webHostPanel)
        return;
    m_webViewInitStarted = true;

    wxSizer* hostSizer = m_webHostPanel->GetSizer();
    bool     webViewCreated = false;
#if wxUSE_WEBVIEW
    if (!m_helpHtmlPath.empty())
    {
        bool syncReady = false;
        m_webView = CreateLixteenWebView(m_webHostPanel, Wx("about:blank"), &syncReady);
        if (m_webView)
        {
            m_webView->EnableContextMenu(false);
#if wxCHECK_VERSION(3, 3, 0)
            m_webView->EnableBrowserAcceleratorKeys(true);
#endif
            (void)m_webView->AddScriptMessageHandler(Wx("lixteenHelp"));

            if (syncReady)
            {
                m_webViewReady = true;
                EnableLixteenWebView2PasswordPersistence(m_webView, m_themeMode == LIXTEEN_THEME_MODE::DARK);
                const std::string url = EncodeLocalFilePathToFileUrl(m_helpHtmlPath);
                m_webView->LoadURL(Wx(url));
            }
#ifdef wxEVT_WEBVIEW_CREATED
            m_webView->Bind(wxEVT_WEBVIEW_CREATED, [this](wxWebViewEvent&) {
                m_webViewReady = true;
                if (m_closing || IsBeingDeleted())
                {
                    CallAfter([this]() { finishSafeClose(); });
                    return;
                }
                if (m_webView)
                {
                    (void)m_webView->AddScriptMessageHandler(Wx("lixteenHelp"));
                    EnableLixteenWebView2PasswordPersistence(m_webView, m_themeMode == LIXTEEN_THEME_MODE::DARK);
                    const std::string url = EncodeLocalFilePathToFileUrl(m_helpHtmlPath);
                    m_webView->LoadURL(Wx(url));
                }
            });
#endif

            m_webView->Bind(wxEVT_WEBVIEW_ERROR, [this](wxWebViewEvent&) {
                if (!m_webViewReady) m_webViewCreateFailed = true;
                if (m_closing || IsBeingDeleted())
                {
                    CallAfter([this]() { finishSafeClose(); });
                }
            });

            m_webView->Bind(wxEVT_WEBVIEW_NAVIGATING, [this](wxWebViewEvent& ev) {
                if (!IsAllowedLocalHelpUrl(SafeUtf8(ev.GetURL()), m_expectedFileUrlLower))
                {
                    ev.Veto();
                }
            });

            m_webView->Bind(wxEVT_WEBVIEW_NEWWINDOW, [](wxWebViewEvent& ev) {
                ev.Veto();
            });

            m_webView->Bind(wxEVT_WEBVIEW_LOADED, [this](wxWebViewEvent&) {
                if (m_closing || IsBeingDeleted() || !m_webView) return;
                if (!IsAllowedLocalHelpUrl(SafeUtf8(m_webView->GetCurrentURL()), m_expectedFileUrlLower)) return;
                m_webViewLoaded = true;
                injectRuntimePayload(true);
            });

            m_webView->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED, [this](wxWebViewEvent& ev) {
                if (m_closing || IsBeingDeleted() || !m_webView ||
                    ev.GetMessageHandler() != Wx("lixteenHelp"))
                {
                    return;
                }
                if (!IsAllowedLocalHelpUrl(SafeUtf8(m_webView->GetCurrentURL()), m_expectedFileUrlLower))
                {
                    return;
                }
                const std::string raw = TrimAscii(SafeUtf8(ev.GetString()));
                if (raw.empty()) return;
                try
                {
                    auto j = nlohmann::json::parse(raw);
                    if (j.is_string()) j = nlohmann::json::parse(j.get<std::string>());
                    if (j.is_object())
                    {
                        const std::string action = TrimAscii(j.value("action", std::string()));
                        if (!action.empty())
                        {
                            dispatchHostAction(action);
                        }
                    }
                }
                catch (...)
                {
                }
            });

            if (hostSizer)
                hostSizer->Add(m_webView, 1, wxEXPAND);
            webViewCreated = true;
        }
    }
#endif

    if (!webViewCreated)
    {
        m_webViewCreateFailed = true;
        const MacThemePalette pal = GetMacPalette(m_themeMode);
        m_fallbackCard = new MacCardPanel(m_webHostPanel, 10);
        m_fallbackCard->SetCardColours(pal.surfaceBg, pal.hairline);
        auto* fbSz     = new wxBoxSizer(wxVERTICAL);
        m_fallbackCtrl = new wxTextCtrl(
            m_fallbackCard, wxID_ANY, Wx(buildFallbackSummaryText()),
            wxDefaultPosition, wxDefaultSize,
            wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxBORDER_NONE);
        m_fallbackCtrl->SetBackgroundColour(pal.surfaceBg);
        m_fallbackCtrl->SetForegroundColour(pal.textPrimary);
        fbSz->Add(m_fallbackCtrl, 1, wxEXPAND | wxALL, FromDIP(14));
        m_fallbackCard->SetSizer(fbSz);
        if (hostSizer)
            hostSizer->Add(m_fallbackCard, 1, wxEXPAND);
        LixteenApplyUiFontToWindowTree(m_fallbackCard);
        SyncWindowSubtreeExplorerTheme(m_fallbackCard, pal.dark);
    }

    m_webHostPanel->Layout();
}

void LIXTEEN_HELP_CENTER_DIALOG::NavigateToSection(const std::string& aSectionId,
                                                   const std::string& aShortcutScope)
{
    if (!aSectionId.empty())
    {
        m_pendingSection = aSectionId;
    }
    if (m_webView && m_webViewLoaded && !m_closing)
    {
        nlohmann::json secJ   = m_pendingSection;
        nlohmann::json scopeJ = aShortcutScope;
        const std::string js =
            "if (window.__LIXTEEN_OPEN_SECTION__) window.__LIXTEEN_OPEN_SECTION__(" +
            secJ.dump() + ", " + scopeJ.dump() + ");";
        (void)ExecuteWebView2ScriptFireAndForget(m_webView, Wx(js));
    }
}

void LIXTEEN_HELP_CENTER_DIALOG::RefreshLiveShortcuts()
{
    if (m_webView && m_webViewLoaded && !m_closing)
    {
        injectRuntimePayload(false);
    }
    else if (m_fallbackCtrl)
    {
        m_fallbackCtrl->SetValue(Wx(buildFallbackSummaryText()));
    }
}

void LIXTEEN_HELP_CENTER_DIALOG::ApplyThemeMode(LIXTEEN_THEME_MODE aMode)
{
    m_themeMode = aMode;
    const MacThemePalette pal = GetMacPalette(aMode);
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, pal.dark);

    if (m_headerCard) m_headerCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_titleLbl)
    {
        m_titleLbl->SetBackgroundColour(pal.surfaceBg);
        m_titleLbl->SetForegroundColour(pal.textPrimary);
    }
    if (m_subLbl)
    {
        m_subLbl->SetBackgroundColour(pal.surfaceBg);
        m_subLbl->SetForegroundColour(pal.textSecondary);
    }
    if (m_verBadge)
    {
        m_verBadge->SetBackgroundColour(pal.surfaceBg);
        m_verBadge->ApplyTheme(pal.dark);
    }
    for (MacToolbarButton* btn : {m_quickStartBtn, m_shortcutsBtn, m_customKeysBtn, m_settingsBtn, m_refreshBtn})
    {
        if (btn)
        {
            btn->SetBackgroundColour(pal.surfaceBg);
            btn->ApplyTheme(pal.dark);
        }
    }
    if (m_webHostPanel) m_webHostPanel->SetBackgroundColour(pal.surfaceBg);
    if (m_fallbackCard) m_fallbackCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_fallbackCtrl)
    {
        m_fallbackCtrl->SetBackgroundColour(pal.surfaceBg);
        m_fallbackCtrl->SetForegroundColour(pal.textPrimary);
    }

    SyncWindowSubtreeExplorerTheme(this, pal.dark);

#if wxUSE_WEBVIEW
    if (m_webView && m_webViewReady && !m_closing)
    {
        EnableLixteenWebView2PasswordPersistence(m_webView, pal.dark);
        if (m_webViewLoaded)
        {
            const std::string js =
                "if (window.__LIXTEEN_SET_THEME__) window.__LIXTEEN_SET_THEME__(\"" +
                ThemeModeToHelpKey(aMode) + "\");";
            (void)ExecuteWebView2ScriptFireAndForget(m_webView, Wx(js));
        }
    }
#endif
    Refresh();
}

void LIXTEEN_HELP_CENTER_DIALOG::injectRuntimePayload(bool aNavigateSection)
{
    if (!m_webView || m_closing) return;

    lixteen::workbench::HelpCenterRuntimeContext ctx;
    ctx.version        = std::string(lixteen::kVersion);
    ctx.theme_mode     = ThemeModeToHelpKey(m_themeMode);
    ctx.initial_section = aNavigateSection ? m_pendingSection : std::string();
    if (m_host)
    {
        ctx.font_size_pt   = m_host->GetUiFontPt();
        ctx.hotkey_profile = m_host->GetUiPreferences().hotkey_profile;
        ctx.custom_hotkeys = m_host->GetCustomHotkeys();
        ctx.has_active_project =
            (m_host->ManagerFrame() && m_host->ManagerFrame()->IsProjectActive());
        const auto kind = m_host->ActiveDocumentKind();
        if (kind == lixteen::workbench::DocumentKind::Schematic) ctx.active_editor = "schematic";
        else if (kind == lixteen::workbench::DocumentKind::Pcb) ctx.active_editor = "pcb";
        else ctx.active_editor = "welcome";
    }

    const std::string jsonPayload = lixteen::workbench::BuildHelpCenterRuntimePayloadJson(ctx);
    const std::string js =
        "if (window.__LIXTEEN_HELP_INIT__) window.__LIXTEEN_HELP_INIT__(" + jsonPayload + ");";
    (void)ExecuteWebView2ScriptFireAndForget(m_webView, Wx(js));
}

void LIXTEEN_HELP_CENTER_DIALOG::dispatchHostAction(const std::string& aAction)
{
    if (!m_host || !m_host->ManagerFrame()) return;

    LIXTEEN_WORKBENCH_HOST* host  = m_host;
    auto                    alive = m_aliveFlag;
    wxWindow*               mgr   = reinterpret_cast<wxWindow*>(m_host->ManagerFrame());

    mgr->CallAfter([this, host, alive, act = aAction]() {
        if (!host || !host->ManagerFrame()) return;

        if (act == "open_hotkeys")
        {
            host->ShowShortcutsDialog();
            if (alive && alive->load())
            {
                RefreshLiveShortcuts();
            }
        }
        else if (act == "open_settings")
        {
            host->OpenWorkbenchCommonPreferencesDialog();
        }
        else if (act == "open_ai_settings")
        {
            host->OpenAiSettingsDialog(0);
        }
        else if (act == "open_parts_db")
        {
            host->OpenPartsDatabaseDialog("parts");
        }
        else if (act == "open_lcsc_import")
        {
            host->OpenLcscImportDialog();
        }
        else if (act == "open_pdf_export")
        {
            host->OpenProjectPdfExportDialog(true, false, 0);
        }
        else if (act == "open_fab_export")
        {
            host->PromptManufacturingExportDialog();
        }
        else if (act == "open_new_project")
        {
            (void)host->PromptNewProject();
        }
        else if (act == "open_smart_import")
        {
            host->PromptSmartImportFile();
        }
        else if (act == "open_cloud_account")
        {
            host->OpenCloudAccountDialog();
        }
        else if (act == "open_checks")
        {
            if (host->ActiveDocumentKind() == lixteen::workbench::DocumentKind::Schematic)
                host->OpenInteractiveErcDialog();
            else
                host->OpenInteractiveDrcDialog();
        }
    });
}

void LIXTEEN_HELP_CENTER_DIALOG::requestSafeClose()
{
    // Keep the Help Center alive & warm via Hide() when the user closes it (Esc / '×'), so
    // subsequent F1 / menu opens appear in < 3 ms without respawning msedgewebview2.exe!
    // ForceCloseOpenHelpCenterForAppExit() destroys it cleanly on application exit.
    Hide();
}

void LIXTEEN_HELP_CENTER_DIALOG::finishSafeClose()
{
    m_closeWaitTimer.Stop();
    if (m_allowFinalClose) return;
    m_allowFinalClose = true;
    Destroy();
}

void LIXTEEN_HELP_CENTER_DIALOG::ForceCloseForAppExit()
{
    m_closeWaitTimer.Stop();
    m_aliveFlag->store(false);
    m_closing         = true;
    m_allowFinalClose = true;
    Hide();
    Destroy();
}

std::string LIXTEEN_HELP_CENTER_DIALOG::buildFallbackSummaryText() const
{
    std::ostringstream oss;
    oss << "ViaLeap v" << lixteen::kVersion << " 帮助中心（离线文字回退模式）\n"
#ifdef _WIN32
        << "（检测到当前系统未安装 Edge WebView2 运行时，以下为全模块文字指南与本机实时快捷键速查）\n\n";
#elif defined(__APPLE__)
        << "（内置 WebKit 帮助视图暂不可用，以下为全模块文字指南与本机实时快捷键速查）\n\n";
#else
        << "（内置 WebView 帮助视图暂不可用，以下为全模块文字指南与本机实时快捷键速查）\n\n";
#endif

    for (const auto& m : lixteen::workbench::BuiltinHelpCenterModules())
    {
        oss << "■ [" << m.badge << "] " << m.title << " — " << m.subtitle << "\n";
        oss << "  " << m.summary << "\n";
        for (const auto& h : m.highlights)
        {
            oss << "   • " << h << "\n";
        }
        oss << "\n";
    }

    const std::string prof = m_host ? m_host->GetUiPreferences().hotkey_profile : "ad";
    const auto        cfg  = m_host ? m_host->GetCustomHotkeys() : lixteen::workbench::HotkeyCustomConfig{};
    const auto        list = lixteen::workbench::CollectLiveHelpShortcuts(prof, cfg);

    oss << "==================== 全模块实时快捷键 (" << list.size() << " 条) ====================\n";
    for (const auto& s : list)
    {
        oss << "[" << s.scope_label << "] " << s.title << "  ->  " << s.shortcut;
        if (s.customized) oss << " (已自定义)";
        oss << "\n";
    }
    return oss.str();
}

void ShowOrRaiseHelpCenterDialog(wxWindow*               aParent,
                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                 const std::string&      aInitialSection)
{
    if (LIXTEEN_HELP_CENTER_DIALOG* existing = g_openHelpDialog.get())
    {
        if (existing->IsIconized()) existing->Iconize(false);
        existing->Show();
        existing->Raise();
        if (!aInitialSection.empty())
        {
            existing->NavigateToSection(aInitialSection);
        }
        existing->RefreshLiveShortcuts();
        return;
    }

    auto* dlg = new LIXTEEN_HELP_CENTER_DIALOG(aParent, aHost, aInitialSection);
    g_openHelpDialog = dlg;
    dlg->Show();
    dlg->Raise();
}

void SyncOpenHelpCenterTheme(LIXTEEN_THEME_MODE aMode)
{
    if (LIXTEEN_HELP_CENTER_DIALOG* existing = g_openHelpDialog.get())
    {
        existing->ApplyThemeMode(aMode);
    }
}

void RefreshOpenHelpCenterShortcuts()
{
    if (LIXTEEN_HELP_CENTER_DIALOG* existing = g_openHelpDialog.get())
    {
        existing->RefreshLiveShortcuts();
    }
}

void ForceCloseOpenHelpCenterForAppExit()
{
    if (LIXTEEN_HELP_CENTER_DIALOG* existing = g_openHelpDialog.get())
    {
        g_openHelpDialog = nullptr;
        existing->ForceCloseForAppExit();
    }
}

}  // namespace lixteen::wb
