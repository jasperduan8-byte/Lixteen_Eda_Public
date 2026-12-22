#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"

#include <wx/dialog.h>
#include <wx/timer.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

class wxStaticText;
class wxTextCtrl;
class wxWebView;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

/// Native Sequoia interactive Help Center dialog hosting the offline WebView2
/// tutorial, live interactive demos, and real-time searchable shortcut table,
/// with graceful native Sequoia fallback when WebView2 runtime is unavailable.
class LIXTEEN_HELP_CENTER_DIALOG : public wxDialog
{
public:
    LIXTEEN_HELP_CENTER_DIALOG(wxWindow*               aParent,
                               LIXTEEN_WORKBENCH_HOST* aHost,
                               const std::string&      aInitialSection = "quickstart");
    ~LIXTEEN_HELP_CENTER_DIALOG() override;

    void NavigateToSection(const std::string& aSectionId, const std::string& aShortcutScope = {});
    void RefreshLiveShortcuts();
    void ApplyThemeMode(LIXTEEN_THEME_MODE aMode);
    void ForceCloseForAppExit();

private:
    void initWebViewDeferred();
    void injectRuntimePayload(bool aNavigateSection);
    void dispatchHostAction(const std::string& aAction);
    void requestSafeClose();
    void finishSafeClose();
    std::string buildFallbackSummaryText() const;

    LIXTEEN_WORKBENCH_HOST*       m_host                = nullptr;
    LIXTEEN_THEME_MODE            m_themeMode           = LIXTEEN_THEME_MODE::LIGHT;
    std::string                   m_pendingSection      = "quickstart";
    std::filesystem::path         m_helpHtmlPath;
    std::string                   m_expectedFileUrlLower;
    wxPanel*                      m_webHostPanel        = nullptr;
    wxWebView*                    m_webView             = nullptr;
    bool                          m_webViewInitStarted  = false;
    bool                          m_webViewReady        = false;
    bool                          m_webViewLoaded       = false;
    bool                          m_webViewCreateFailed = false;
    bool                          m_closing             = false;
    bool                          m_allowFinalClose     = false;
    wxTimer                       m_closeWaitTimer;
    int                           m_closeWaitTicks      = 0;
    std::shared_ptr<std::atomic<bool>> m_aliveFlag      = std::make_shared<std::atomic<bool>>(true);

    // Sequoia chrome controls
    MacCardPanel*                 m_headerCard          = nullptr;
    wxStaticText*                 m_titleLbl            = nullptr;
    wxStaticText*                 m_subLbl              = nullptr;
    MacStatusBadge*               m_verBadge            = nullptr;
    MacToolbarButton*             m_quickStartBtn       = nullptr;
    MacToolbarButton*             m_shortcutsBtn        = nullptr;
    MacToolbarButton*             m_customKeysBtn       = nullptr;
    MacToolbarButton*             m_settingsBtn         = nullptr;
    MacToolbarButton*             m_refreshBtn          = nullptr;
    MacCardPanel*                 m_fallbackCard        = nullptr;
    wxTextCtrl*                   m_fallbackCtrl        = nullptr;
};

/// Opens (or raises & navigates) the single modeless Lixteen EDA Help Center window.
void ShowOrRaiseHelpCenterDialog(wxWindow*               aParent,
                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                 const std::string&      aInitialSection = "quickstart");

/// Live-syncs theme changes into an already-open Help Center window (no-op if closed).
void SyncOpenHelpCenterTheme(LIXTEEN_THEME_MODE aMode);

/// Pushes updated live shortcuts into an already-open Help Center window (no-op if closed).
void RefreshOpenHelpCenterShortcuts();

/// Immediately closes and destroys any open Help Center dialog during application shutdown.
void ForceCloseOpenHelpCenterForAppExit();

}  // namespace lixteen::wb
