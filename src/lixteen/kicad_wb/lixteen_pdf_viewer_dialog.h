#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_wx_util.h"

#include <wx/dialog.h>
#include <wx/timer.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxWebView;

namespace lixteen::wb
{

/// Embedded PDF datasheet viewer powered by Microsoft Edge WebView2 (built-in Ctrl+F search,
/// page jump, outline, zoom) with one-click local caching into `<LibRoot>/datasheets/`
/// and direct handoff to Datasheet Library Builder.
class LIXTEEN_PDF_VIEWER_DIALOG : public wxDialog
{
public:
    LIXTEEN_PDF_VIEWER_DIALOG(wxWindow*               aParent,
                              LIXTEEN_WORKBENCH_HOST* aHost,
                              const std::string&      aSourceUrlOrPath,
                              const std::string&      aTitle  = {},
                              const std::string&      aPartId = {});
    ~LIXTEEN_PDF_VIEWER_DIALOG() override;

    std::filesystem::path GetCachedLocalPath() const { return m_cachedLocalPath; }

private:
    void applyTheme();
    void setStatus(const wxString& aMsg, bool aWarn = false);
    void joinWorker();
    void requestSafeClose(int aModalCode);
    void finishSafeClose();
    void loadSourceIntoWebView(const std::string& aUrlOrPath);
    void onSaveToLocalLibrary();
    void onBuildLibraryFromPdf();
    void onOpenExternal();

    LIXTEEN_WORKBENCH_HOST* m_host      = nullptr;
    LIXTEEN_THEME_MODE      m_themeMode = LIXTEEN_THEME_MODE::DARK;
    std::string             m_source;
    std::string             m_title;
    std::string             m_partId;
    std::filesystem::path   m_cachedLocalPath;

    std::shared_ptr<UiAliveState> m_uiAlive = std::make_shared<UiAliveState>();
    std::atomic<bool>             m_busy{false};
    std::thread                   m_worker;

    bool                    m_webViewReady        = false;
    bool                    m_webViewCreateFailed = false;
    bool                    m_closing             = false;
    bool                    m_finishedClose       = false;
    bool                    m_allowFinalClose     = false;
    int                     m_pendingModalCode    = wxID_OK;
    int                     m_closeWaitTicks      = 0;
    wxTimer                 m_closeWaitTimer;

    wxStaticText*           m_titleLbl      = nullptr;
    MacToolbarButton*       m_saveLocalBtn  = nullptr;
    MacToolbarButton*       m_buildLibBtn   = nullptr;
    MacToolbarButton*       m_openExtBtn    = nullptr;
    MacToolbarButton*       m_closeBtn      = nullptr;
    wxWebView*              m_webView       = nullptr;
    wxStaticText*           m_fallbackLbl   = nullptr;
    wxStaticText*           m_statusLbl     = nullptr;
};

}  // namespace lixteen::wb
