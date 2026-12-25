#pragma once

#include "lixteen/util/fs.h"

#include <wx/stdpaths.h>
#include <wx/string.h>
#include <wx/webview.h>

#if wxUSE_WEBVIEW && defined(__WXMSW__) && defined(__has_include)
#if __has_include(<WebView2.h>)
#define LIXTEEN_HAS_WEBVIEW2_NATIVE 1
#include <wx/msw/wrapwin.h>
#include <objbase.h>
#include <WebView2.h>
#endif
#endif

#include <filesystem>
#include <optional>

namespace lixteen::wb
{

/// Returns the persistent per-user Edge WebView2 user-data folder so supplier/LCSC
/// logins, cookies, and saved passwords persist cleanly across dialog opens and restarts.
inline wxString ResolveLixteenWebViewUserDataDir()
{
    std::error_code ec;
    const std::filesystem::path dir =
        std::filesystem::path(wxStandardPaths::Get().GetUserLocalDataDir().wc_str()) / "WebView2";
    std::filesystem::create_directories(dir, ec);
    return wxString::FromUTF8(lixteen::util::PathToUtf8(dir));
}

#if wxUSE_WEBVIEW

#if defined(__WXMSW__) && wxCHECK_VERSION(3, 3, 0)
namespace detail
{

inline std::optional<wxWebViewConfiguration>& SharedWebView2ConfigSlot()
{
    static std::optional<wxWebViewConfiguration> s_cfg;
    return s_cfg;
}

}  // namespace detail

/// Returns a process-wide shared wxWebViewConfiguration for Edge WebView2.
/// Sharing one configuration ensures wxWebViewConfigurationImplEdge calls
/// CreateCoreWebView2EnvironmentWithOptions ONCE and reuses the live ICoreWebView2Environment
/// across sequential and nested LCSC browser / PDF viewer dialogs, avoiding 0x8007139F
/// environment-lock races and null-environment dereferences in wxWebViewEdgeImpl.
inline wxWebViewConfiguration SharedLixteenWebView2Config()
{
    auto& slot = detail::SharedWebView2ConfigSlot();
    if (!slot.has_value())
    {
        wxWebViewConfiguration cfg = wxWebView::NewConfiguration(wxWebViewBackendEdge);
        cfg.SetDataPath(ResolveLixteenWebViewUserDataDir());
        slot.emplace(std::move(cfg));
    }
    return *slot;
}

/// Releases the cached wxWebViewConfiguration (and its ICoreWebView2Environment COM pointer)
/// while COM and WebView2Loader.dll are still initialized (called during workbench teardown).
inline void ResetSharedLixteenWebView2Config()
{
    detail::SharedWebView2ConfigSlot().reset();
}
#else
inline void ResetSharedLixteenWebView2Config() {}
#endif

/// Creates a platform-appropriate embedded wxWebView:
/// - Windows (wx >= 3.3): Edge WebView2 with shared configuration (async wxEVT_WEBVIEW_CREATED).
/// - macOS / POSIX: native WKWebView / WebKit via wxWebViewBackendDefault (synchronously ready).
inline wxWebView* CreateLixteenWebView(wxWindow* aParent,
                                       const wxString& aInitialUrl,
                                       bool* aOutSyncReady = nullptr)
{
    if (aOutSyncReady)
    {
        *aOutSyncReady = false;
    }
#if defined(__WXMSW__) && wxCHECK_VERSION(3, 3, 0)
    if (wxWebView::IsBackendAvailable(wxWebViewBackendEdge))
    {
        wxWebViewConfiguration cfg = SharedLixteenWebView2Config();
        wxWebView* wv = wxWebView::New(cfg);
        if (wv && wv->Create(aParent, wxID_ANY, aInitialUrl,
                             wxDefaultPosition, wxDefaultSize, wxNO_BORDER))
        {
            return wv;
        }
        if (wv)
        {
            wv->Destroy();
        }
    }
    return nullptr;
#else
    const wxString backend = wxWebView::IsBackendAvailable(wxWebViewBackendWebKit)
                                 ? wxString(wxWebViewBackendWebKit)
                                 : wxString(wxWebViewBackendDefault);
    if (!wxWebView::IsBackendAvailable(backend))
    {
        return nullptr;
    }
    wxWebView* wv = wxWebView::New(aParent, wxID_ANY, aInitialUrl,
                                   wxDefaultPosition, wxDefaultSize,
                                   backend, wxNO_BORDER);
    if (wv && aOutSyncReady)
    {
        *aOutSyncReady = true;
    }
    return wv;
#endif
}

/// Enables Edge WebView2 password autosave, autofill, and preferred color scheme on a created wxWebView.
inline void EnableLixteenWebView2PasswordPersistence(wxWebView* aWebView, bool aDarkMode = false)
{
#if defined(LIXTEEN_HAS_WEBVIEW2_NATIVE)
    if (!aWebView) return;
    auto* core = static_cast<ICoreWebView2*>(aWebView->GetNativeBackend());
    if (!core) return;

    ICoreWebView2Settings* baseSettings = nullptr;
    if (SUCCEEDED(core->get_Settings(&baseSettings)) && baseSettings)
    {
        ICoreWebView2Settings4* settings4 = nullptr;
        if (SUCCEEDED(baseSettings->QueryInterface(IID_ICoreWebView2Settings4,
                                                   reinterpret_cast<void**>(&settings4))) && settings4)
        {
            settings4->put_IsPasswordAutosaveEnabled(TRUE);
            settings4->put_IsGeneralAutofillEnabled(TRUE);
            settings4->Release();
        }
        baseSettings->Release();
    }

    ICoreWebView2_13* core13 = nullptr;
    if (SUCCEEDED(core->QueryInterface(IID_ICoreWebView2_13,
                                       reinterpret_cast<void**>(&core13))) && core13)
    {
        ICoreWebView2Profile* profile = nullptr;
        if (SUCCEEDED(core13->get_Profile(&profile)) && profile)
        {
            profile->put_PreferredColorScheme(aDarkMode ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK
                                                        : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT);
            ICoreWebView2Profile6* profile6 = nullptr;
            if (SUCCEEDED(profile->QueryInterface(IID_ICoreWebView2Profile6,
                                                  reinterpret_cast<void**>(&profile6))) && profile6)
            {
                profile6->put_IsPasswordAutosaveEnabled(TRUE);
                profile6->put_IsGeneralAutofillEnabled(TRUE);
                profile6->Release();
            }
            profile->Release();
        }
        core13->Release();
    }
#else
    (void)aWebView;
    (void)aDarkMode;
#endif
}

/// Executes JavaScript inside Edge WebView2 in fire-and-forget mode (nullptr completion handler).
/// Unlike wxWebViewEdge::RunScriptAsync (which captures raw `[this]` in an async COM callback
/// that can use-after-free if the dialog closes while script execution is queued), passing
/// `nullptr` to ICoreWebView2::ExecuteScript guarantees zero dangling callbacks after destruction.
inline bool ExecuteWebView2ScriptFireAndForget(wxWebView* aWebView, const wxString& aScript)
{
    if (!aWebView || aScript.empty()) return false;
#if defined(LIXTEEN_HAS_WEBVIEW2_NATIVE)
    auto* core = static_cast<ICoreWebView2*>(aWebView->GetNativeBackend());
    if (!core) return false;
    return SUCCEEDED(core->ExecuteScript(aScript.wc_str(), nullptr));
#elif wxCHECK_VERSION(3, 1, 6)
    aWebView->RunScriptAsync(aScript);
    return true;
#else
    return aWebView->RunScript(aScript);
#endif
}

#else

inline void ResetSharedLixteenWebView2Config() {}

#endif  // wxUSE_WEBVIEW

}  // namespace lixteen::wb
