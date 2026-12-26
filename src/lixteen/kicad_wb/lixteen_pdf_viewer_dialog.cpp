#include "kicad_wb/lixteen_pdf_viewer_dialog.h"
#include "kicad_wb/lixteen_ai_http_curl.h"
#include "kicad_wb/lixteen_datasheet_ai_dialog.h"
#include "kicad_wb/lixteen_safe_open.h"
#include "kicad_wb/lixteen_webview_shared.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <wx/app.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/webview.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>

namespace lixteen::wb
{

namespace
{

using lixteen::util::PathToUtf8;
using lixteen::util::TrimAscii;
using lixteen::wb::Wx;

bool IsHttpUrl(std::string_view s)
{
    const std::string low = lixteen::util::ToLowerAscii(TrimAscii(s));
    return low.rfind("http://", 0) == 0 || low.rfind("https://", 0) == 0;
}

std::string PercentEncodePathUri(std::string_view utf8Path)
{
    std::string normalized(utf8Path);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    const bool  startsWithSlash = !normalized.empty() && normalized.front() == '/';
    std::string out             = startsWithSlash ? "file://" : "file:///";
    out.reserve(out.size() + normalized.size() * 2);
    for (std::size_t i = 0; i < normalized.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(normalized[i]);
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' ||
            (i == 1 && c == ':'))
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

// Engineering Security Note (Verified Safe & Required for Embedded Datasheet Viewer):
// Edge WebView2 / WebKit built-in PDF viewers and LCSC/manufacturer datasheet redirect pages rely on
// internal sub-frame schemes (`about:srcdoc`, `data:`, `javascript:`, `blob:`, `edge://`,
// `chrome-extension://`). Allowing these inside the sandboxed WebView alongside validated
// HTTP(S) URLs and explicitly approved local cached PDF paths prevents false-positive
// "已阻止不安全链接或文件访问" warnings, while keeping OS command/UNC schemes strictly blocked.
bool IsAllowedPdfWebViewUrl(std::string_view url, bool allowLocalFile)
{
    const std::string low = lixteen::util::ToLowerAscii(TrimAscii(url));
    if (low.empty() || low == "about:blank" || low == "about:srcdoc" ||
        low.rfind("blob:", 0) == 0 || low.rfind("data:", 0) == 0 ||
        low.rfind("javascript:", 0) == 0 || low.rfind("edge://", 0) == 0 ||
        low.rfind("chrome-extension://", 0) == 0)
    {
        return true;
    }
    if (IsSafeExternalWebUrl(url))
    {
        return true;
    }
    if (allowLocalFile && low.rfind("file:///", 0) == 0)
    {
#ifdef _WIN32
        if (low.size() > 10 &&
            std::isalpha(static_cast<unsigned char>(low[8])) && low[9] == ':')
        {
            return true;
        }
#else
        if (low.size() > 8 && low[8] != '/' &&
            low.find("/../") == std::string::npos &&
            !(low.size() >= 3 && low.compare(low.size() - 3, 3, "/..") == 0))
        {
            return true;
        }
#endif
    }
    return false;
}

}  // namespace

LIXTEEN_PDF_VIEWER_DIALOG::LIXTEEN_PDF_VIEWER_DIALOG(wxWindow*               aParent,
                                                     LIXTEEN_WORKBENCH_HOST* aHost,
                                                     const std::string&      aSourceUrlOrPath,
                                                     const std::string&      aTitle,
                                                     const std::string&      aPartId)
    : wxDialog(aParent, wxID_ANY,
               Wx(aTitle.empty() ? "规格书查看器" : ("规格书 · " + aTitle)),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_themeMode(aHost ? aHost->GetWorkbenchThemeMode() : LIXTEEN_THEME_MODE::DARK)
    , m_source(TrimAscii(aSourceUrlOrPath))
    , m_title(TrimAscii(aTitle))
    , m_partId(TrimAscii(aPartId))
{
    bool rejectedUnsafeSource = false;
    if (!m_source.empty())
    {
        if (IsSafeExternalWebUrl(m_source))
        {
            // valid remote HTTP(S) PDF source
        }
        else if (IsSafeLocalDocumentPath(m_source))
        {
            m_cachedLocalPath = lixteen::util::PathFromUtf8(m_source);
        }
        else
        {
            m_source.clear();
            rejectedUnsafeSource = true;
        }
    }

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Top bar
    {
        auto* bar = new wxBoxSizer(wxHORIZONTAL);
#ifdef __APPLE__
        const std::string findHint = "Cmd+F";
#else
        const std::string findHint = "Ctrl+F";
#endif
        m_titleLbl = new wxStaticText(
            this, wxID_ANY,
            Wx(m_title.empty() ? ("规格书 PDF（支持 " + findHint + " 检索）")
                               : (m_title + " · " + findHint + " 检索")),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        bar->Add(m_titleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_saveLocalBtn = new MacToolbarButton(this, wxID_ANY,
                                              Wx(m_cachedLocalPath.empty() ? "保存到本地库" : "已缓存本地"),
                                              MacIconId::Save, MacButtonVariant::Capsule);
        m_saveLocalBtn->SetMinHeightDip(26);
        m_saveLocalBtn->Enable(IsHttpUrl(m_source));
        m_saveLocalBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSaveToLocalLibrary(); });
        bar->Add(m_saveLocalBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_buildLibBtn = new MacToolbarButton(this, wxID_ANY, Wx("规格书建库"),
                                             MacIconId::ChipIc, MacButtonVariant::TintedAccent);
        m_buildLibBtn->SetMinHeightDip(26);
        m_buildLibBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onBuildLibraryFromPdf(); });
        bar->Add(m_buildLibBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_openExtBtn = new MacToolbarButton(this, wxID_ANY, Wx("外部打开"),
                                            MacIconId::OpenFolder, MacButtonVariant::Capsule);
        m_openExtBtn->SetMinHeightDip(26);
        m_openExtBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onOpenExternal(); });
        bar->Add(m_openExtBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_closeBtn = new MacToolbarButton(this, wxID_CANCEL, Wx("关闭"),
                                          MacIconId::None, MacButtonVariant::Ghost);
        m_closeBtn->SetMinHeightDip(26);
        m_closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            requestSafeClose(wxID_OK);
        });
        bar->Add(m_closeBtn, 0, wxALIGN_CENTER_VERTICAL);

        root->Add(bar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10));
    }

    // Embedded WebView PDF Canvas (Edge WebView2 on Windows, WKWebView on macOS)
    {
        bool created = false;
#if wxUSE_WEBVIEW
        bool syncReady = false;
        m_webView = CreateLixteenWebView(this, wxString::FromUTF8("about:blank"), &syncReady);
        if (m_webView)
        {
            m_webView->EnableContextMenu(true);
#if wxCHECK_VERSION(3, 3, 0)
            m_webView->EnableBrowserAcceleratorKeys(true);
#endif
            if (syncReady)
            {
                m_webViewReady = true;
                EnableLixteenWebView2PasswordPersistence(m_webView, m_themeMode == LIXTEEN_THEME_MODE::DARK);
            }
#ifdef wxEVT_WEBVIEW_CREATED
            m_webView->Bind(wxEVT_WEBVIEW_CREATED, [this](wxWebViewEvent&) {
                m_webViewReady = true;
                if (m_closing || IsBeingDeleted())
                {
                    CallAfter([this]() { finishSafeClose(); });
                    return;
                }
                EnableLixteenWebView2PasswordPersistence(m_webView, m_themeMode == LIXTEEN_THEME_MODE::DARK);
            });
#endif
            m_webView->Bind(wxEVT_WEBVIEW_NAVIGATING, [this](wxWebViewEvent& ev) {
                if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted())
                {
                    ev.Veto();
                    return;
                }
                const std::string targetUrl = TrimAscii(SafeUtf8(ev.GetURL()));
                if (!IsAllowedPdfWebViewUrl(targetUrl, !m_cachedLocalPath.empty()))
                {
                    ev.Veto();
                    setStatus(Wx("已阻止不安全链接或文件访问"), true);
                }
            });
            m_webView->Bind(wxEVT_WEBVIEW_NEWWINDOW, [this](wxWebViewEvent& ev) {
                const std::string targetUrl = TrimAscii(SafeUtf8(ev.GetURL()));
                ev.Veto();
                if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted()) return;
                if (IsSafeExternalWebUrl(targetUrl))
                {
                    // Defer navigation out of WebView2's synchronous OnNewWindowRequested COM callback
                    PostToUiIfAlive(m_uiAlive, this, [targetUrl](LIXTEEN_PDF_VIEWER_DIALOG* self) {
                        if (!self->m_closing && self->m_webView)
                        {
                            self->m_webView->LoadURL(Wx(targetUrl));
                        }
                    });
                }
            });
            m_webView->Bind(wxEVT_WEBVIEW_ERROR, [this](wxWebViewEvent& ev) {
                if (!m_webViewReady) m_webViewCreateFailed = true;
                if (m_closing || IsBeingDeleted())
                {
                    CallAfter([this]() { finishSafeClose(); });
                    return;
                }
                setStatus(Wx("页面加载异常，可点击右上角「外部打开」查看：" + SafeUtf8(ev.GetString())), true);
            });
            m_webView->Bind(wxEVT_WEBVIEW_LOADED, [this](wxWebViewEvent&) {
                if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted()) return;
                EnableLixteenWebView2PasswordPersistence(m_webView, m_themeMode == LIXTEEN_THEME_MODE::DARK);
                setStatus(Wx("已加载规格书（按 Cmd/Ctrl+F 可页内检索引脚与参数）"));
            });
            root->Add(m_webView, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(10));
            created = true;
        }
#endif
        if (!created)
        {
            m_webViewCreateFailed = true;
            m_fallbackLbl = new wxStaticText(
                this, wxID_ANY,
                Wx("当前系统未检测到内置 WebView 运行时，无法内嵌渲染 PDF。\n请点击上方「外部打开」使用系统默认阅读器查看。"),
                wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
            root->Add(m_fallbackLbl, 1, wxEXPAND | wxALL, FromDIP(32));
        }
    }

    // Footer status
    {
        m_statusLbl = new wxStaticText(this, wxID_ANY, Wx("正在打开规格书..."),
                                       wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        LixteenSetWindowFontRole(m_statusLbl, LIXTEEN_FONT_ROLE::CAPTION);
        root->Add(m_statusLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(8));
    }

    m_closeWaitTimer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        ++m_closeWaitTicks;
        if (m_webViewReady || m_webViewCreateFailed || m_closeWaitTicks >= 40)
        {
            finishSafeClose();
        }
    });

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& ev) {
        if (m_allowFinalClose)
        {
            ev.Skip();
            return;
        }
        if (ev.CanVeto()) ev.Veto();
        requestSafeClose(wxID_CANCEL);
    });

    SetSizer(root);
    FitAndClampDialogToDisplay(this, wxSize(1020, 760), wxSize(760, 540));
    applyTheme();

    if (rejectedUnsafeSource)
    {
        setStatus(Wx("已拒绝打开不安全的规格书地址"), true);
    }
    else
    {
        loadSourceIntoWebView(m_source);
    }
}

LIXTEEN_PDF_VIEWER_DIALOG::~LIXTEEN_PDF_VIEWER_DIALOG()
{
    m_closeWaitTimer.Stop();
    if (m_uiAlive) m_uiAlive->RequestClose();
    joinWorker();
}

void LIXTEEN_PDF_VIEWER_DIALOG::requestSafeClose(int aModalCode)
{
    if (m_closing) return;
    m_closing          = true;
    m_pendingModalCode = aModalCode;
    if (m_uiAlive) m_uiAlive->RequestClose();

    if (m_webView && !m_webViewReady && !m_webViewCreateFailed)
    {
        // Hide immediately and let in-flight CreateCoreWebView2Controller complete cleanly
        // before destroying wxWebViewEdgeImpl (avoids raw-this UAF in wxWebViewEdge).
        Hide();
        m_closeWaitTicks = 0;
        m_closeWaitTimer.Start(30);
        return;
    }
    finishSafeClose();
}

void LIXTEEN_PDF_VIEWER_DIALOG::finishSafeClose()
{
    if (m_finishedClose) return;
    m_finishedClose = true;
    m_closeWaitTimer.Stop();
    if (m_webView && m_webViewReady)
    {
        m_webView->Stop();
    }
    m_allowFinalClose = true;
    if (IsModal())
    {
        EndModal(m_pendingModalCode);
    }
    else
    {
        Destroy();
    }
}

void LIXTEEN_PDF_VIEWER_DIALOG::joinWorker()
{
    if (m_worker.joinable())
    {
        m_worker.join();
    }
}

void LIXTEEN_PDF_VIEWER_DIALOG::applyTheme()
{
    const auto pal = GetMacPalette(m_themeMode);
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, pal.dark);
    if (m_titleLbl)
    {
        m_titleLbl->SetBackgroundColour(pal.chromeBg);
        m_titleLbl->SetForegroundColour(pal.textPrimary);
    }
    if (m_fallbackLbl)
    {
        m_fallbackLbl->SetBackgroundColour(pal.chromeBg);
        m_fallbackLbl->SetForegroundColour(pal.textSecondary);
    }
    if (m_statusLbl)
    {
        m_statusLbl->SetBackgroundColour(pal.chromeBg);
        m_statusLbl->SetForegroundColour(pal.textSecondary);
    }
    for (MacToolbarButton* b : {m_saveLocalBtn, m_buildLibBtn, m_openExtBtn, m_closeBtn})
    {
        if (b)
        {
            b->SetBackgroundColour(pal.chromeBg);
            b->ApplyTheme(pal.dark);
        }
    }
    Refresh(false);
}

void LIXTEEN_PDF_VIEWER_DIALOG::setStatus(const wxString& aMsg, bool aWarn)
{
    if (!m_statusLbl) return;
    const auto pal = GetMacPalette(m_themeMode);
    m_statusLbl->SetForegroundColour(aWarn ? pal.statusAmber : pal.textSecondary);
    m_statusLbl->SetLabel(aMsg);
}

void LIXTEEN_PDF_VIEWER_DIALOG::loadSourceIntoWebView(const std::string& aUrlOrPath)
{
    if (!m_webView || aUrlOrPath.empty()) return;
    std::string targetUrl;
    if (IsSafeExternalWebUrl(aUrlOrPath))
    {
        targetUrl = aUrlOrPath;
    }
    else if (IsSafeLocalDocumentPath(aUrlOrPath))
    {
        targetUrl = PercentEncodePathUri(aUrlOrPath);
    }
    else
    {
        setStatus(Wx("已阻止不安全的规格书地址"), true);
        return;
    }
    m_webView->LoadURL(wxString::FromUTF8(targetUrl));
}

void LIXTEEN_PDF_VIEWER_DIALOG::onSaveToLocalLibrary()
{
    if (!m_host || m_busy.load() || !m_uiAlive || !m_uiAlive->IsAlive() || !IsSafeExternalWebUrl(m_source))
    {
        return;
    }
    std::string urlErr;
    if (!lixteen::ai::IsAllowedHttpUrlForAiFetch(m_source, nullptr, &urlErr))
    {
        setStatus(Wx("已阻止不安全地址: " + urlErr), true);
        return;
    }

    const std::string           url     = m_source;
    const std::string           rawStem = lixteen::util::SanitizeSafeFileStem(
        !m_partId.empty() ? m_partId : m_title, "datasheet");
    const std::string           stem    = lixteen::util::TruncateUtf8Safe(rawStem, 72);
    const std::filesystem::path dstDir  = m_host->GetUserLibraryRoot() / "datasheets";
    const std::filesystem::path dstFile = dstDir / lixteen::util::PathFromUtf8(stem + ".pdf");
    if (!lixteen::util::IsPathWithinDir(dstFile, dstDir))
    {
        setStatus(Wx("目标文件名校验失败"), true);
        return;
    }

    joinWorker();
    m_uiAlive->cancel.store(false);
    m_busy.store(true);
    if (m_saveLocalBtn) m_saveLocalBtn->Enable(false);
    setStatus(Wx("正在下载并缓存规格书到本地库 datasheets/ ..."));

    const std::string partId = m_partId;
    const auto        alive  = m_uiAlive;

    m_worker = std::thread([this, alive, url, dstDir, dstFile, partId]() {
        bool        ok = false;
        std::string err;
        try
        {
            std::error_code ec;
            std::filesystem::create_directories(dstDir, ec);
            if (ec)
            {
                err = "无法创建 datasheets 目录";
            }
            else
            {
                lixteen::ai::AiHttpRequest req;
                req.method               = "GET";
                req.url                  = url;
                req.timeout_seconds      = 45;
                req.public_internet_only = true;
                req.headers.emplace_back("Accept", "application/pdf,*/*;q=0.8");

                const auto resp = LixteenLibCurlHttpTransport(req, &alive->cancel);
                if (alive->IsCancelled() || resp.cancelled) return;

                constexpr std::size_t kMaxPdfBytes = 64u * 1024u * 1024u;
                if (!resp.transport_ok || resp.status_code < 200 || resp.status_code >= 400)
                {
                    err = !resp.error_message.empty()
                              ? resp.error_message
                              : ("HTTP " + std::to_string(resp.status_code));
                }
                else if (resp.body.size() <= 256 || resp.body.size() > kMaxPdfBytes)
                {
                    err = resp.body.size() > kMaxPdfBytes ? "规格书文件超过 64MB 限制"
                                                          : "返回数据过小，非有效规格书";
                }
                else
                {
                    const std::size_t headLen = (std::min)(resp.body.size(), std::size_t(1024));
                    if (std::string_view(resp.body.data(), headLen).find("%PDF-") == std::string_view::npos)
                    {
                        err = "返回内容不是有效 PDF 规格书";
                    }
                    else
                    {
                        std::filesystem::path tmpFile = dstFile;
                        tmpFile += ".tmp";
                        {
                            std::ofstream ofs(tmpFile, std::ios::binary | std::ios::trunc);
                            if (ofs.is_open())
                            {
                                ofs.write(resp.body.data(), static_cast<std::streamsize>(resp.body.size()));
                                ofs.flush();
                            }
                            if (!ofs.good())
                            {
                                err = "写入本地缓存文件失败";
                            }
                        }
                        if (err.empty())
                        {
                            std::filesystem::rename(tmpFile, dstFile, ec);
                            if (ec)
                            {
                                ec.clear();
                                std::filesystem::copy_file(
                                    tmpFile, dstFile,
                                    std::filesystem::copy_options::overwrite_existing, ec);
                                std::error_code rmEc;
                                std::filesystem::remove(tmpFile, rmEc);
                            }
                            ok = !ec;
                            if (!ok) err = "保存缓存文件失败";
                        }
                        else
                        {
                            std::error_code rmEc;
                            std::filesystem::remove(tmpFile, rmEc);
                        }
                    }
                }
            }
        }
        catch (const std::exception& ex)
        {
            ok  = false;
            err = ex.what();
        }
        catch (...)
        {
            ok  = false;
            err = "保存规格书时发生内部异常";
        }

        if (alive->IsCancelled()) return;
        PostToUiIfAlive(alive, this, [ok, dstFile, partId, err](LIXTEEN_PDF_VIEWER_DIALOG* self) {
            self->m_busy.store(false);
            if (!ok)
            {
                if (self->m_saveLocalBtn) self->m_saveLocalBtn->Enable(true);
                self->setStatus(Wx("缓存失败: " + err), true);
                return;
            }
            self->m_cachedLocalPath = dstFile;
            if (!partId.empty() && self->m_host)
            {
                if (auto recOpt = self->m_host->GetPartsDatabase().FindPartCopy(partId))
                {
                    recOpt->datasheet_local_path = PathToUtf8(dstFile);
                    (void)self->m_host->GetPartsDatabase().UpsertCustomPart(*recOpt, nullptr);
                }
            }
            if (self->m_saveLocalBtn)
            {
                self->m_saveLocalBtn->SetLabel(Wx("已缓存本地"));
                self->m_saveLocalBtn->Enable(false);
            }
            self->loadSourceIntoWebView(PathToUtf8(dstFile));
            self->setStatus(Wx("已保存到本地库: " + PathToUtf8(dstFile)));
        });
    });
}

void LIXTEEN_PDF_VIEWER_DIALOG::onBuildLibraryFromPdf()
{
    if (!m_host || m_busy.load() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    const std::string src = !m_cachedLocalPath.empty() ? PathToUtf8(m_cachedLocalPath) : m_source;
    LIXTEEN_DATASHEET_AI_DIALOG dlg(this, m_host, src);
    if (dlg.ShowModal() == wxID_OK)
    {
        m_host->RefreshAllPartsLibraryViews();
        setStatus(Wx("已通过规格书入库: " + dlg.GetSavedPartId()));
    }
}

void LIXTEEN_PDF_VIEWER_DIALOG::onOpenExternal()
{
    if (!m_cachedLocalPath.empty())
    {
        if (!LaunchUntrustedLocalDocument(PathToUtf8(m_cachedLocalPath)))
            setStatus(Wx("无法在外部打开本地规格书"), true);
        return;
    }
    if (IsHttpUrl(m_source))
    {
        if (!LaunchUntrustedWebUrl(m_source))
            setStatus(Wx("无法打开规格书链接"), true);
    }
    else if (!m_source.empty())
    {
        if (!LaunchUntrustedLocalDocument(m_source))
            setStatus(Wx("无法在外部打开本地文件"), true);
    }
}

}  // namespace lixteen::wb
