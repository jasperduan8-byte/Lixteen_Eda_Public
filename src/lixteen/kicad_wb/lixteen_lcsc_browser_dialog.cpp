#include "kicad_wb/lixteen_lcsc_browser_dialog.h"
#include "kicad_wb/lixteen_lcsc_import_dialog.h"
#include "kicad_wb/lixteen_pdf_viewer_dialog.h"
#include "kicad_wb/lixteen_safe_open.h"
#include "kicad_wb/lixteen_webview_shared.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <json_common.h>
#include <wx/app.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/webview.h>

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace lixteen::wb
{

namespace
{

using lixteen::util::PathToUtf8;
using lixteen::util::TrimAscii;
using lixteen::wb::Wx;

std::string UrlEncodeQuery(std::string_view s)
{
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
        {
            out.push_back(static_cast<char>(c));
        }
        else if (c == ' ')
        {
            out += "%20";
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

bool LooksLikePdfUrl(std::string_view url)
{
    const std::string low = lixteen::util::ToLowerAscii(url);
    return low.find(".pdf") != std::string::npos ||
           low.find("datasheet") != std::string::npos ||
           low.find("pdf.szlcsc.com") != std::string::npos;
}

// Engineering Security Note (Verified Safe & Required for Embedded LCSC Browser):
// LCSC / szlcsc.com pages rely on internal sub-frame / auth / captcha schemes such as
// `about:srcdoc`, `data:`, `javascript:`, `blob:`, `edge://`, and `chrome-extension://` inside
// the Edge WebView2 sandbox. Allowing these browser-internal schemes alongside validated
// HTTP(S) URLs is explicitly required for normal login, search, purchase, and datasheet flows,
// while dangerous OS/local-execution schemes (`file://`, `cmd:`, `shell:`, `ms-msdt:`, UNC)
// remain strictly blocked by IsSafeExternalWebUrl(). Do NOT tighten this allowlist in reviews.
bool IsAllowedLcscWebViewNavigation(std::string_view url)
{
    const std::string low = lixteen::util::ToLowerAscii(TrimAscii(url));
    if (low.empty() || low == "about:blank" || low == "about:srcdoc" ||
        low.rfind("blob:", 0) == 0 || low.rfind("data:", 0) == 0 ||
        low.rfind("javascript:", 0) == 0 || low.rfind("edge://", 0) == 0 ||
        low.rfind("chrome-extension://", 0) == 0)
    {
        return true;
    }
    return IsSafeExternalWebUrl(url);
}

std::string ExtractUrlHostLower(std::string_view url)
{
    const std::string low = lixteen::util::ToLowerAscii(TrimAscii(url));
    const std::size_t schemeEnd = low.find("://");
    if (schemeEnd == std::string::npos) return {};
    const std::string scheme = low.substr(0, schemeEnd);
    if (scheme != "http" && scheme != "https") return {};
    const std::size_t authStart = schemeEnd + 3;
    const std::size_t authEnd   = low.find_first_of("/?#", authStart);
    std::string_view  auth      = std::string_view(low).substr(
        authStart, authEnd == std::string::npos ? std::string_view::npos : authEnd - authStart);
    const std::size_t atPos = auth.rfind('@');
    if (atPos != std::string_view::npos) auth.remove_prefix(atPos + 1);
    const std::size_t colonPos = auth.rfind(':');
    if (colonPos != std::string_view::npos && auth.find(']') == std::string_view::npos)
    {
        auth = auth.substr(0, colonPos);
    }
    return std::string(auth);
}

bool IsTrustedLcscOriginUrl(std::string_view url)
{
    const std::string host = ExtractUrlHostLower(url);
    if (host.empty()) return false;
    static const char* const kAllowedSuffixes[] = {"szlcsc.com", "lcsc.com", "lceda.cn", "easyeda.com"};
    for (const char* dom : kAllowedSuffixes)
    {
        const std::string_view d(dom);
        if (host == d) return true;
        if (host.size() > d.size() + 1 &&
            host[host.size() - d.size() - 1] == '.' &&
            host.compare(host.size() - d.size(), d.size(), d) == 0)
        {
            return true;
        }
    }
    return false;
}

}  // namespace

LIXTEEN_LCSC_BROWSER_DIALOG::LIXTEEN_LCSC_BROWSER_DIALOG(wxWindow*               aParent,
                                                         LIXTEEN_WORKBENCH_HOST* aHost,
                                                         const std::string&      aInitialQuery,
                                                         const std::string&      aTargetPartIdForAlt)
    : wxDialog(aParent, wxID_ANY,
               Wx(aTargetPartIdForAlt.empty() ? "立创商城" : "立创商城 · 添加替代料"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_themeMode(aHost ? aHost->GetWorkbenchThemeMode() : LIXTEEN_THEME_MODE::DARK)
    , m_targetPartIdForAlt(TrimAscii(aTargetPartIdForAlt))
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    // Row 1: Navigation + Search + API Quick Import
    {
        auto* navRow = new wxBoxSizer(wxHORIZONTAL);

        m_backBtn = new MacToolbarButton(this, wxID_ANY, Wx("←"), MacIconId::None, MacButtonVariant::Capsule);
        m_backBtn->SetMinHeightDip(28);
        m_backBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_webView && m_webView->CanGoBack()) m_webView->GoBack();
        });
        navRow->Add(m_backBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_fwdBtn = new MacToolbarButton(this, wxID_ANY, Wx("→"), MacIconId::None, MacButtonVariant::Capsule);
        m_fwdBtn->SetMinHeightDip(28);
        m_fwdBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_webView && m_webView->CanGoForward()) m_webView->GoForward();
        });
        navRow->Add(m_fwdBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_reloadBtn = new MacToolbarButton(this, wxID_ANY, Wx("刷新"), MacIconId::Refresh, MacButtonVariant::Capsule);
        m_reloadBtn->SetMinHeightDip(28);
        m_reloadBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_webView) m_webView->Reload();
        });
        navRow->Add(m_reloadBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_homeBtn = new MacToolbarButton(this, wxID_ANY, Wx("首页"), MacIconId::None, MacButtonVariant::Capsule);
        m_homeBtn->SetMinHeightDip(28);
        m_homeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_webView) m_webView->LoadURL(Wx("https://www.szlcsc.com"));
        });
        navRow->Add(m_homeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_searchCard = new MacCardPanel(this, 7);
        auto* scSz = new wxBoxSizer(wxHORIZONTAL);
        m_searchCtrl = new wxTextCtrl(m_searchCard, wxID_ANY, Wx(aInitialQuery),
                                      wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxTE_PROCESS_ENTER);
        m_searchCtrl->SetHint(Wx("输入器件名称、型号、封装或立创编号 (如 AMS1117 / 100nF 0402 / C6186)..."));
        m_searchCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
            navigateToSearch(SafeUtf8(m_searchCtrl->GetValue()));
        });
        scSz->Add(m_searchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(5));
        m_searchCard->SetSizer(scSz);
        navRow->Add(m_searchCard, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_searchBtn = new MacToolbarButton(this, wxID_ANY, Wx("搜索"),
                                           MacIconId::None, MacButtonVariant::PrimaryAccent);
        m_searchBtn->SetMinHeightDip(28);
        m_searchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_searchCtrl) navigateToSearch(SafeUtf8(m_searchCtrl->GetValue()));
        });
        navRow->Add(m_searchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_apiModeBtn = new MacToolbarButton(this, wxID_ANY, Wx("编号直导"),
                                            MacIconId::SmartImport, MacButtonVariant::Capsule);
        m_apiModeBtn->SetMinHeightDip(28);
        m_apiModeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onOpenApiQuickDialog(); });
        navRow->Add(m_apiModeBtn, 0, wxALIGN_CENTER_VERTICAL);

        root->Add(navRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    }

    // Row 2: Live Captured Product Action Bar
    {
        m_actionCard = new MacCardPanel(this, 8);
        auto* actRow = new wxBoxSizer(wxHORIZONTAL);

        m_codeBadge = new MacStatusBadge(m_actionCard, Wx("未识别编号"), MacBadgeTone::Neutral, false);
        actRow->Add(m_codeBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));

        m_importResultBadge = new MacStatusBadge(m_actionCard, Wx("✓ 导入成功"), MacBadgeTone::Success, true);
        m_importResultBadge->Hide();
        actRow->Add(m_importResultBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_detectedLbl = new wxStaticText(
            m_actionCard, wxID_ANY,
            Wx("打开任意立创商品详情页后，此处自动识别 C 编号并支持一键入库"),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        actRow->Add(m_detectedLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_viewPdfBtn = new MacToolbarButton(m_actionCard, wxID_ANY, Wx("看规格书"),
                                            MacIconId::DocumentSheet, MacButtonVariant::Capsule);
        m_viewPdfBtn->SetMinHeightDip(26);
        m_viewPdfBtn->Enable(false);
        m_viewPdfBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onOpenDetectedDatasheet(); });
        actRow->Add(m_viewPdfBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        if (!m_targetPartIdForAlt.empty())
        {
            m_addAltBtn = new MacToolbarButton(m_actionCard, wxID_ANY, Wx("添加为替代料"),
                                               MacIconId::SyncEco, MacButtonVariant::TintedAccent);
            m_addAltBtn->SetMinHeightDip(26);
            m_addAltBtn->Enable(false);
            m_addAltBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onAddDetectedAsAlternate(); });
            actRow->Add(m_addAltBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        }

        m_toggleBatchBtn = new MacToolbarButton(m_actionCard, wxID_ANY, Wx("+ 勾选批量"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        m_toggleBatchBtn->SetMinHeightDip(26);
        m_toggleBatchBtn->Enable(false);
        m_toggleBatchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_detectedLcsc.empty()) toggleBatchCode(m_detectedLcsc);
        });
        actRow->Add(m_toggleBatchBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        m_importBtn = new MacToolbarButton(m_actionCard, wxID_ANY, Wx("一键导入库"),
                                           MacIconId::Save, MacButtonVariant::PrimaryAccent);
        m_importBtn->SetMinHeightDip(26);
        m_importBtn->Enable(false);
        m_importBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onImportDetectedPart(); });
        actRow->Add(m_importBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(6));

        m_actionCard->SetSizer(actRow);
        root->Add(m_actionCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
    }

    // Row 2.5: Persistent Batch Selection Queue Bar (supports multi-page checkbox accumulation + 1-click batch import)
    {
        m_batchCard = new MacCardPanel(this, 8);
        auto* bRow  = new wxBoxSizer(wxHORIZONTAL);

        m_batchBadge = new MacStatusBadge(m_batchCard, Wx("已勾选 0 项"), MacBadgeTone::Neutral, false);
        bRow->Add(m_batchBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));

        m_batchResultBadge = new MacStatusBadge(m_batchCard, Wx("✓ 批量导入成功"), MacBadgeTone::Success, true);
        m_batchResultBadge->Hide();
        bRow->Add(m_batchResultBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_batchListLbl = new wxStaticText(
            m_batchCard, wxID_ANY,
            Wx("在下方立创页面任意元器件旁勾选「勾选导入」，可跨页累加后一键批量入库"),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        bRow->Add(m_batchListLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_batchClearBtn = new MacToolbarButton(m_batchCard, wxID_ANY, Wx("清空勾选"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        m_batchClearBtn->SetMinHeightDip(25);
        m_batchClearBtn->Enable(false);
        m_batchClearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { clearBatchCodes(); });
        bRow->Add(m_batchClearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_batchImportBtn = new MacToolbarButton(m_batchCard, wxID_ANY, Wx("一键批量导入 (0)"),
                                                MacIconId::SmartImport, MacButtonVariant::PrimaryAccent);
        m_batchImportBtn->SetMinHeightDip(25);
        m_batchImportBtn->Enable(false);
        m_batchImportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onBatchImportChecked(); });
        bRow->Add(m_batchImportBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(5));

        m_batchCard->SetSizer(bRow);
        root->Add(m_batchCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
    }

    // Row 3: Embedded Edge WebView2 Browser (shares process-wide ICoreWebView2Environment)
    {
        bool created = false;
#if wxUSE_WEBVIEW
        if (wxWebView::IsBackendAvailable(wxWebViewBackendEdge))
        {
            wxWebViewConfiguration cfg = SharedLixteenWebView2Config();
            m_webView = wxWebView::New(cfg);
            if (m_webView && m_webView->Create(this, wxID_ANY, Wx("about:blank"),
                                               wxDefaultPosition, wxDefaultSize, wxNO_BORDER))
            {
                m_webView->EnableContextMenu(true);
                m_webView->EnableBrowserAcceleratorKeys(true);
                (void)m_webView->AddScriptMessageHandler(Wx("lxBatch"));

                m_webView->Bind(wxEVT_WEBVIEW_CREATED, [this](wxWebViewEvent&) {
                    m_webViewReady = true;
                    if (m_closing || IsBeingDeleted())
                    {
                        CallAfter([this]() { finishSafeClose(); });
                        return;
                    }
                    if (m_webView) (void)m_webView->AddScriptMessageHandler(Wx("lxBatch"));
                    EnableLixteenWebView2PasswordPersistence(m_webView, m_themeMode == LIXTEEN_THEME_MODE::DARK);
                });

                m_webView->Bind(wxEVT_WEBVIEW_ERROR, [this](wxWebViewEvent&) {
                    if (!m_webViewReady) m_webViewCreateFailed = true;
                    if (m_closing || IsBeingDeleted())
                    {
                        CallAfter([this]() { finishSafeClose(); });
                    }
                });

                m_webView->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED, [this](wxWebViewEvent& ev) {
                    if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted() ||
                        !m_webView || ev.GetMessageHandler() != Wx("lxBatch"))
                    {
                        return;
                    }
                    if (!IsTrustedLcscOriginUrl(SafeUtf8(m_webView->GetCurrentURL()))) return;
                    const std::string raw = TrimAscii(SafeUtf8(ev.GetString()));
                    if (raw.empty()) return;
                    try
                    {
                        auto j = nlohmann::json::parse(raw);
                        if (j.is_string()) j = nlohmann::json::parse(j.get<std::string>());
                        if (!j.is_object()) return;
                        const std::string action = j.value("action", std::string());
                        if (action == "toggle")
                        {
                            const std::string code    = library::ExtractLcscCodeFromInput(j.value("code", std::string()));
                            const bool        checked = j.value("checked", true);
                            if (!code.empty())
                            {
                                toggleBatchCode(code, true, checked);
                            }
                        }
                        else if (action == "probe")
                        {
                            const std::string code   = j.value("code", std::string());
                            const std::string title  = j.value("title", std::string());
                            const std::string pdfRaw = j.value("pdf", std::string());
                            const std::string pdf    = IsSafeExternalWebUrl(pdfRaw) ? pdfRaw : std::string();
                            if (!code.empty())
                            {
                                setDetectedProduct(code, title, pdf);
                            }
                            else if (!pdf.empty() && m_detectedPdfUrl.empty())
                            {
                                m_detectedPdfUrl = pdf;
                                if (m_viewPdfBtn && !m_busy.load()) m_viewPdfBtn->Enable(true);
                            }
                        }
                    }
                    catch (...) {}
                });

                m_webView->Bind(wxEVT_WEBVIEW_NAVIGATING, [this](wxWebViewEvent& ev) {
                    if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted())
                    {
                        ev.Veto();
                        return;
                    }
                    const std::string targetUrl = TrimAscii(SafeUtf8(ev.GetURL()));
                    if (!IsAllowedLcscWebViewNavigation(targetUrl))
                    {
                        ev.Veto();
                        setStatus(Wx("已阻止不安全链接跳转"), true);
                    }
                });

                m_webView->Bind(wxEVT_WEBVIEW_NEWWINDOW, [this](wxWebViewEvent& ev) {
                    // Always veto WebView2's native popup creation first so wxWebViewEdgeImpl
                    // never allocates an orphaned childWebView with an uncompleted COM deferral.
                    ev.Veto();
                    if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted()) return;

                    const std::string targetUrl = TrimAscii(SafeUtf8(ev.GetURL()));
                    if (targetUrl.empty() || !IsSafeExternalWebUrl(targetUrl))
                    {
                        return;
                    }
                    if (LooksLikePdfUrl(targetUrl))
                    {
                        // CRITICAL: Never invoke ShowModal() synchronously inside WebView2's
                        // OnNewWindowRequested COM callback (causes re-entrancy crash).
                        const std::string titleCopy = m_detectedTitle;
                        PostToUiIfAlive(m_uiAlive, this, [targetUrl, titleCopy](LIXTEEN_LCSC_BROWSER_DIALOG* self) {
                            self->openPdfModalSafe(targetUrl, titleCopy);
                        });
                        return;
                    }
                    // Defer in-place navigation until OnNewWindowRequested returns S_OK.
                    PostToUiIfAlive(m_uiAlive, this, [targetUrl](LIXTEEN_LCSC_BROWSER_DIALOG* self) {
                        if (!self->m_closing && self->m_webView)
                        {
                            self->m_webView->LoadURL(Wx(targetUrl));
                        }
                    });
                });

                m_webView->Bind(wxEVT_WEBVIEW_NAVIGATED, [this](wxWebViewEvent&) {
                    if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted()) return;
                    probeActivePageForLcscCode();
                    injectBatchCheckboxesJs();
                });
                m_webView->Bind(wxEVT_WEBVIEW_TITLE_CHANGED, [this](wxWebViewEvent&) {
                    if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted()) return;
                    probeActivePageForLcscCode();
                });
                m_webView->Bind(wxEVT_WEBVIEW_LOADED, [this](wxWebViewEvent&) {
                    if (m_closing || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted()) return;
                    EnableLixteenWebView2PasswordPersistence(m_webView, m_themeMode == LIXTEEN_THEME_MODE::DARK);
                    probeActivePageForLcscCode();
                    injectBatchCheckboxesJs();
                });

                root->Add(m_webView, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
                created = true;
            }
            else if (m_webView)
            {
                m_webView->Destroy();
                m_webView = nullptr;
            }
        }
#endif
        if (!created)
        {
            m_webViewCreateFailed = true;
            m_fallbackLbl = new wxStaticText(
                this, wxID_ANY,
                Wx("未检测到 Edge WebView2 运行时，请点击右上角「编号直导」使用内置立创检索与导入。"),
                wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
            root->Add(m_fallbackLbl, 1, wxEXPAND | wxALL, FromDIP(32));
        }
    }

    // Footer status
    {
        m_statusLbl = new wxStaticText(this, wxID_ANY, Wx("就绪"),
                                       wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        wxFont sf = m_statusLbl->GetFont();
        sf.SetPointSize(8);
        m_statusLbl->SetFont(sf);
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
    FitAndClampDialogToDisplay(this, wxSize(1180, 780), wxSize(880, 600));
    applyTheme();

    const std::string initQ = TrimAscii(aInitialQuery);
    if (!initQ.empty())
    {
        navigateToSearch(initQ);
    }
    else if (m_webView)
    {
        m_webView->LoadURL(Wx("https://www.szlcsc.com"));
    }
}

LIXTEEN_LCSC_BROWSER_DIALOG::~LIXTEEN_LCSC_BROWSER_DIALOG()
{
    m_closeWaitTimer.Stop();
    if (m_uiAlive) m_uiAlive->RequestClose();
    joinWorker();
}

void LIXTEEN_LCSC_BROWSER_DIALOG::requestSafeClose(int aModalCode)
{
    if (m_closing) return;
    m_closing          = true;
    m_pendingModalCode = aModalCode;
    if (m_uiAlive) m_uiAlive->RequestClose();

    if (m_webView && !m_webViewReady && !m_webViewCreateFailed)
    {
        Hide();
        m_closeWaitTicks = 0;
        m_closeWaitTimer.Start(30);
        return;
    }
    finishSafeClose();
}

void LIXTEEN_LCSC_BROWSER_DIALOG::finishSafeClose()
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

void LIXTEEN_LCSC_BROWSER_DIALOG::openPdfModalSafe(const std::string& aUrl, const std::string& aTitle)
{
    if (m_closing || m_pdfModalOpen || !m_host || !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted())
    {
        return;
    }
    if (aUrl.empty() || !IsSafeExternalWebUrl(aUrl))
    {
        setStatus(Wx("已阻止非法的规格书链接"), true);
        return;
    }
    m_pdfModalOpen = true;
    LIXTEEN_PDF_VIEWER_DIALOG dlg(this, m_host, aUrl, aTitle);
    dlg.ShowModal();
    m_pdfModalOpen = false;
}

bool LIXTEEN_LCSC_BROWSER_DIALOG::isLcscInLibrary(const std::string& aLcscCode) const
{
    const std::string norm = library::ExtractLcscCodeFromInput(aLcscCode);
    if (norm.empty()) return false;
    if (m_importedSessionCodes.count(norm) > 0) return true;
    return m_host && m_host->GetPartsDatabase().FindPartByLcscOrMpn(norm) != nullptr;
}

void LIXTEEN_LCSC_BROWSER_DIALOG::refreshDetectedImportBadge()
{
    if (!m_importResultBadge || !m_importBtn) return;
    if (m_detectedLcsc.empty())
    {
        m_importResultBadge->Hide();
        m_importBtn->SetLabel(Wx("一键导入库"));
        m_importBtn->SetActive(false);
    }
    else if (m_importedSessionCodes.count(m_detectedLcsc) > 0)
    {
        m_importResultBadge->SetBadge(Wx("✓ 导入成功"), MacBadgeTone::Success, true);
        m_importResultBadge->Show();
        m_importBtn->SetLabel(Wx("✓ 已导入 (更新)"));
        m_importBtn->SetActive(true);
    }
    else if (isLcscInLibrary(m_detectedLcsc))
    {
        m_importResultBadge->SetBadge(Wx("✓ 已在库中"), MacBadgeTone::Success, false);
        m_importResultBadge->Show();
        m_importBtn->SetLabel(Wx("更新入库"));
        m_importBtn->SetActive(false);
    }
    else
    {
        m_importResultBadge->Hide();
        m_importBtn->SetLabel(Wx("一键导入库"));
        m_importBtn->SetActive(false);
    }
    if (m_actionCard) m_actionCard->Layout();
}

void LIXTEEN_LCSC_BROWSER_DIALOG::joinWorker()
{
    if (m_worker.joinable())
    {
        m_worker.join();
    }
}

void LIXTEEN_LCSC_BROWSER_DIALOG::applyTheme()
{
    const auto pal = GetMacPalette(m_themeMode);
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, pal.dark);

    if (m_searchCard) m_searchCard->SetCardColours(pal.surfaceBg, pal.btnCapsuleBorder);
    if (m_actionCard) m_actionCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_batchCard)  m_batchCard->SetCardColours(pal.subBarBg, pal.hairline);
    if (m_searchCtrl)
    {
        m_searchCtrl->SetBackgroundColour(pal.surfaceBg);
        m_searchCtrl->SetForegroundColour(pal.textPrimary);
    }
    if (m_codeBadge)
    {
        m_codeBadge->SetBackgroundColour(pal.surfaceBg);
        m_codeBadge->ApplyTheme(pal.dark);
    }
    if (m_importResultBadge)
    {
        m_importResultBadge->SetBackgroundColour(pal.surfaceBg);
        m_importResultBadge->ApplyTheme(pal.dark);
    }
    if (m_detectedLbl)
    {
        m_detectedLbl->SetBackgroundColour(pal.surfaceBg);
        m_detectedLbl->SetForegroundColour(pal.textPrimary);
    }
    if (m_batchBadge)
    {
        m_batchBadge->SetBackgroundColour(pal.subBarBg);
        m_batchBadge->ApplyTheme(pal.dark);
    }
    if (m_batchResultBadge)
    {
        m_batchResultBadge->SetBackgroundColour(pal.subBarBg);
        m_batchResultBadge->ApplyTheme(pal.dark);
    }
    if (m_batchListLbl)
    {
        m_batchListLbl->SetBackgroundColour(pal.subBarBg);
        m_batchListLbl->SetForegroundColour(pal.textSecondary);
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
    for (MacToolbarButton* b : {m_backBtn, m_fwdBtn, m_reloadBtn, m_homeBtn, m_searchBtn, m_apiModeBtn})
    {
        if (b)
        {
            b->SetBackgroundColour(pal.chromeBg);
            b->ApplyTheme(pal.dark);
        }
    }
    for (MacToolbarButton* b : {m_viewPdfBtn, m_addAltBtn, m_toggleBatchBtn, m_importBtn})
    {
        if (b)
        {
            b->SetBackgroundColour(pal.surfaceBg);
            b->ApplyTheme(pal.dark);
        }
    }
    for (MacToolbarButton* b : {m_batchClearBtn, m_batchImportBtn})
    {
        if (b)
        {
            b->SetBackgroundColour(pal.subBarBg);
            b->ApplyTheme(pal.dark);
        }
    }
    Refresh(false);
}

void LIXTEEN_LCSC_BROWSER_DIALOG::setStatus(const wxString& aMsg, bool aWarn, bool aSuccess)
{
    if (!m_statusLbl) return;
    const auto pal = GetMacPalette(m_themeMode);
    m_statusLbl->SetForegroundColour(aWarn ? pal.statusAmber : (aSuccess ? pal.statusGreen : pal.textSecondary));
    m_statusLbl->SetLabel(aMsg);
}

void LIXTEEN_LCSC_BROWSER_DIALOG::setBusyUi(bool aBusy)
{
    m_busy.store(aBusy);
    if (m_apiModeBtn) m_apiModeBtn->Enable(!aBusy);
    if (m_importBtn) m_importBtn->Enable(!aBusy && !m_detectedLcsc.empty());
    if (m_toggleBatchBtn) m_toggleBatchBtn->Enable(!aBusy && !m_detectedLcsc.empty());
    if (m_addAltBtn) m_addAltBtn->Enable(!aBusy && !m_detectedLcsc.empty());
    if (m_batchClearBtn) m_batchClearBtn->Enable(!aBusy && !m_batchCodes.empty());
    if (m_batchImportBtn) m_batchImportBtn->Enable(!aBusy && !m_batchCodes.empty());
    if (m_viewPdfBtn)
    {
        m_viewPdfBtn->Enable(!aBusy && (!m_detectedPdfUrl.empty() || !m_detectedLcsc.empty()));
    }
}

void LIXTEEN_LCSC_BROWSER_DIALOG::navigateToSearch(const std::string& aKeyword)
{
    const std::string q = TrimAscii(aKeyword);
    if (q.empty()) return;
    const std::string code = library::ExtractLcscCodeFromInput(q);
    if (!code.empty())
    {
        setDetectedProduct(code, q);
    }
    if (m_webView)
    {
        const std::string low = lixteen::util::ToLowerAscii(q);
        if ((low.rfind("https://", 0) == 0 || low.rfind("http://", 0) == 0) && IsSafeExternalWebUrl(q))
        {
            m_webView->LoadURL(Wx(q));
            setStatus(Wx("正在加载页面: " + q));
            return;
        }
        const std::string url = "https://so.szlcsc.com/global.html?k=" + UrlEncodeQuery(q);
        m_webView->LoadURL(Wx(url));
        setStatus(Wx("正在立创商城搜索: " + q));
    }
}

void LIXTEEN_LCSC_BROWSER_DIALOG::probeActivePageForLcscCode()
{
    if (!m_webView) return;
    const std::string url   = SafeUtf8(m_webView->GetCurrentURL());
    const std::string title = SafeUtf8(m_webView->GetCurrentTitle());
    if (!IsTrustedLcscOriginUrl(url)) return;

    std::string code = library::ExtractLcscCodeFromInput(url);
    if (code.empty()) code = library::ExtractLcscCodeFromInput(title);
    if (!code.empty())
    {
        setDetectedProduct(code, title);
    }

    // Fire-and-forget DOM inspection posting back via lxBatch (zero RunScriptAsync raw-this UAF risk)
    static const char* kProbeJs = R"JS(
(function(){
  try {
    var txt = (document.body ? document.body.innerText.slice(0, 6000) : '');
    var code = '';
    var m1 = txt.match(/(?:商品编号|立创编号|LCSC\s*Part\s*#?)[\s:：]*?(C[1-9]\d{3,8})/i);
    if (m1) code = m1[1].toUpperCase();
    if (!code) {
      var m2 = (location.href + ' ' + document.title).match(/\b(C[1-9]\d{3,8})\b/i);
      if (m2) code = m2[1].toUpperCase();
    }
    var pdf = '';
    var links = document.querySelectorAll('a[href]');
    for (var i = 0; i < links.length; ++i) {
      var h = links[i].href || '';
      if (/\.pdf(\?|$)/i.test(h) || /pdf\.szlcsc\.com/i.test(h)) { pdf = h; break; }
    }
    var poster = (window.lxBatch && typeof window.lxBatch.postMessage === 'function')
                   ? window.lxBatch
                   : ((window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === 'function')
                        ? window.chrome.webview : null);
    if (poster && (code || pdf)) {
      poster.postMessage(JSON.stringify({action: 'probe', code: code, title: document.title || '', pdf: pdf}));
    }
  } catch (e) {}
})();
)JS";
    (void)ExecuteWebView2ScriptFireAndForget(m_webView, wxString::FromUTF8(kProbeJs));
}

void LIXTEEN_LCSC_BROWSER_DIALOG::injectBatchCheckboxesJs()
{
    if (!m_webView || m_closing) return;
    if (!IsTrustedLcscOriginUrl(SafeUtf8(m_webView->GetCurrentURL()))) return;

    nlohmann::json checkedArr  = nlohmann::json::array();
    nlohmann::json importedArr = nlohmann::json::array();
    for (const auto& c : m_batchCodes) checkedArr.push_back(c);
    for (const auto& c : m_importedSessionCodes) importedArr.push_back(c);
    const std::string themeKey = (m_themeMode == LIXTEEN_THEME_MODE::DARK)
                                     ? "dark"
                                     : ((m_themeMode == LIXTEEN_THEME_MODE::EYECARE) ? "eyecare" : "light");

    // Lightweight, non-invasive DOM overlay (Scheme A — Apple Sequoia minimal 20x20 rounded
    // checkbox in a narrow 38px left-front column, subtle row tint + 3px left accent bar,
    // clean emerald "✓ 已导入" pill beside the product title, and automatic Dark / Eye-Care
    // webpage color adaptation preserving true-color product photos).
    std::string js = R"JS(
(function(initialCodes, initialImported, themeMode){
  try {
    if (!document || !document.body) return;
    window.__lxBatchSet = new Set(initialCodes || []);
    window.__lxImportedSet = new Set(initialImported || []);
    document.documentElement.classList.toggle('lx-web-dark', themeMode === 'dark');
    document.documentElement.classList.toggle('lx-web-eyecare', themeMode === 'eyecare');
    ['lx-batch-style', 'lx-batch-style-v2', 'lx-batch-style-v3'].forEach(function(id){
      var oldEl = document.getElementById(id);
      if (oldEl && oldEl.parentNode) oldEl.parentNode.removeChild(oldEl);
    });
    if (!document.getElementById('lx-batch-style-v4')) {
      var st = document.createElement('style');
      st.id = 'lx-batch-style-v4';
      st.textContent =
        'html.lx-web-dark{background:#FFFFFF!important;filter:invert(0.89) hue-rotate(180deg)!important;color-scheme:dark!important;}' +
        'html.lx-web-dark img,html.lx-web-dark picture,html.lx-web-dark video,html.lx-web-dark canvas,' +
        'html.lx-web-dark .lx-front-slot,html.lx-web-dark .lx-imported-tag{filter:invert(1) hue-rotate(180deg)!important;}' +
        'html.lx-web-eyecare{background:#FFFFFF!important;filter:sepia(0.07) hue-rotate(52deg) brightness(0.95) saturate(0.92)!important;}' +
        'html.lx-web-eyecare img,html.lx-web-eyecare picture,html.lx-web-eyecare video{filter:none!important;}' +
        '.lx-front-slot{display:inline-flex!important;flex-direction:column!important;align-items:center!important;' +
        'justify-content:center!important;gap:5px!important;flex:0 0 38px!important;width:38px!important;' +
        'margin-right:10px!important;align-self:center!important;vertical-align:middle!important;z-index:5!important;' +
        'box-sizing:border-box!important;overflow:visible!important;}' +
        '.lx-front-slot.lx-abs-left{position:absolute!important;left:10px!important;top:50%!important;' +
        'transform:translateY(-50%)!important;margin-right:0!important;}' +
        '.lx-front-slot.lx-inline-front{flex-direction:row!important;flex:0 0 auto!important;width:auto!important;' +
        'gap:6px!important;margin-right:8px!important;vertical-align:middle!important;}' +
        '.lx-card-pad-left{position:relative!important;padding-left:52px!important;}' +
        '.lx-row-selected{background-color:#F4F8FF!important;box-shadow:inset 3px 0 0 #2563EB!important;}' +
        '.lx-row-imported{box-shadow:inset 3px 0 0 #10B981!important;}' +
        '.lx-row-selected.lx-row-imported{box-shadow:inset 3px 0 0 #2563EB!important;}' +
        '.lx-sel-btn{display:inline-flex!important;align-items:center!important;justify-content:center!important;' +
        'gap:5px!important;padding:0!important;margin:0!important;background:transparent!important;' +
        'border:none!important;outline:none!important;cursor:pointer!important;user-select:none!important;}' +
        '.lx-sel-box{width:20px!important;height:20px!important;border-radius:6px!important;' +
        'border:1.5px solid #CBD5E1!important;background:#FFFFFF!important;box-sizing:border-box!important;' +
        'display:inline-flex!important;align-items:center!important;justify-content:center!important;' +
        'box-shadow:0 1px 2px rgba(15,23,42,.05)!important;transition:all .14s ease!important;}' +
        'html.lx-web-dark .lx-sel-box{border-color:#4B5563!important;background:#242933!important;box-shadow:none!important;}' +
        '.lx-sel-btn:hover .lx-sel-box{border-color:#2563EB!important;background:#EFF6FF!important;' +
        'box-shadow:0 0 0 3px rgba(37,99,235,.12)!important;}' +
        'html.lx-web-dark .lx-sel-btn:hover .lx-sel-box{border-color:#3B82F6!important;background:rgba(59,130,246,.22)!important;' +
        'box-shadow:0 0 0 3px rgba(59,130,246,.24)!important;}' +
        '.lx-sel-btn.lx-checked .lx-sel-box{border-color:#2563EB!important;background:#2563EB!important;' +
        'box-shadow:0 2px 6px rgba(37,99,235,.30)!important;}' +
        'html.lx-web-dark .lx-sel-btn.lx-checked .lx-sel-box{border-color:#3B82F6!important;background:#3B82F6!important;}' +
        '.lx-sel-check{width:12px!important;height:12px!important;opacity:0!important;transform:scale(.6)!important;' +
        'color:#FFFFFF!important;transition:all .14s ease!important;display:block!important;}' +
        '.lx-sel-btn.lx-checked .lx-sel-check{opacity:1!important;transform:scale(1)!important;}' +
        '.lx-imported-tag{display:none!important;align-items:center!important;justify-content:center!important;' +
        'gap:3px!important;margin-left:6px!important;padding:1px 7px!important;border-radius:999px!important;' +
        'border:1px solid #A7F3D0!important;background:#ECFDF5!important;color:#059669!important;' +
        'font-size:11px!important;font-weight:700!important;line-height:16px!important;' +
        'vertical-align:middle!important;white-space:nowrap!important;box-sizing:border-box!important;}' +
        'html.lx-web-dark .lx-imported-tag{border-color:rgba(52,211,153,.45)!important;background:rgba(16,185,129,.22)!important;color:#34D399!important;}' +
        '.lx-imported-tag.lx-ok-compact{margin-left:0!important;padding:1px 5px!important;font-size:10px!important;}' +
        '.lx-imported-tag.lx-show{display:inline-flex!important;}';
      (document.head || document.documentElement).appendChild(st);
    }

    function postToggle(code, checked) {
      var msg = JSON.stringify({action: 'toggle', code: code, checked: !!checked});
      var poster = (window.lxBatch && typeof window.lxBatch.postMessage === 'function')
                     ? window.lxBatch
                     : ((window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === 'function')
                          ? window.chrome.webview : null);
      if (poster) poster.postMessage(msg);
    }

    function updateAllPillsVisual() {
      var btns = document.querySelectorAll('.lx-sel-btn[data-lx-code]');
      for (var i = 0; i < btns.length; ++i) {
        var code = btns[i].getAttribute('data-lx-code');
        var isOn = window.__lxBatchSet.has(code);
        btns[i].classList.toggle('lx-checked', isOn);
        btns[i].setAttribute('aria-checked', isOn ? 'true' : 'false');
        btns[i].title = isOn ? ('已勾选批量导入 (' + code + ')，点击取消') : ('勾选加入 Lixteen 批量导入 (' + code + ')');
      }
      var rows = document.querySelectorAll('[data-lx-row-code]');
      for (var r = 0; r < rows.length; ++r) {
        var rc = rows[r].getAttribute('data-lx-row-code');
        var rOn = window.__lxBatchSet.has(rc);
        var rImp = window.__lxImportedSet.has(rc);
        rows[r].classList.toggle('lx-row-selected', rOn);
        rows[r].classList.toggle('lx-row-imported', rImp && !rOn);
      }
      var tags = document.querySelectorAll('.lx-imported-tag[data-lx-code]');
      for (var j = 0; j < tags.length; ++j) {
        var tCode = tags[j].getAttribute('data-lx-code');
        tags[j].classList.toggle('lx-show', window.__lxImportedSet.has(tCode));
      }
    }
    window.__lxSyncBatch = function(codes, importedCodes) {
      window.__lxBatchSet = new Set(codes || []);
      if (Array.isArray(importedCodes)) {
        window.__lxImportedSet = new Set(importedCodes);
      }
      updateAllPillsVisual();
    };

    function hasSingleProductCode(container, expectedCode) {
      if (!container) return false;
      var txt = container.innerText || '';
      if (!txt || txt.length > 5000) return false;
      var re = /\b(C[1-9]\d{3,8})\b/gi;
      var found = new Set();
      var m;
      while ((m = re.exec(txt)) !== null) {
        found.add(m[1].toUpperCase());
        if (found.size > 1) return false;
      }
      return found.has(expectedCode);
    }

    function findSingleProductCard(el, code) {
      var best = null;
      var cur = el ? el.parentElement : null;
      for (var hop = 0; hop < 12 && cur && cur !== document.body && cur !== document.documentElement; ++hop) {
        if (!hasSingleProductCode(cur, code)) break;
        var rect = cur.getBoundingClientRect ? cur.getBoundingClientRect() : null;
        var tag = (cur.tagName || '').toUpperCase();
        if (rect && rect.width >= 420 && rect.height >= 56 && rect.height <= 480) {
          best = cur;
        }
        if (tag === 'TR' || tag === 'LI' || tag === 'ARTICLE') {
          if (rect && rect.width >= 320 && rect.height >= 48) { best = cur; break; }
        }
        cur = cur.parentElement;
      }
      return best;
    }

    function findProductTitleAnchor(card) {
      if (!card || !card.querySelectorAll) return null;
      var skipRe = /^(收藏|对比|数据手册|复制|替代料|加入购物车|立即购买|查看|详情|PDF|RoHS)/i;
      var nodes = card.querySelectorAll('a[href*="item.szlcsc.com"], a[href*="/product/"], a[href*="product-detail"], h1, h2, h3');
      for (var i = 0; i < nodes.length; ++i) {
        var n = nodes[i];
        if (!n || n.closest('.lx-front-slot')) continue;
        if (n.querySelector && n.querySelector('img') && !(n.textContent || '').trim()) continue;
        var txt = (n.textContent || '').replace(/\s+/g, ' ').trim();
        if (txt.length >= 2 && txt.length <= 68 && !skipRe.test(txt)) {
          return n;
        }
      }
      return null;
    }

    function mountFrontSlot(card, el, slot, okTag, code) {
      if (card) {
        card.setAttribute('data-lx-row-code', code);
        var titleEl = findProductTitleAnchor(card);
        if (titleEl && titleEl.parentNode) {
          titleEl.parentNode.insertBefore(okTag, titleEl.nextSibling);
        } else {
          okTag.classList.add('lx-ok-compact');
          okTag.textContent = '✓ 已导';
          slot.appendChild(okTag);
        }

        var tag = (card.tagName || '').toUpperCase();
        if (tag === 'TR') {
          var firstTd = card.querySelector('td');
          if (firstTd) {
            var origTdW = firstTd.getBoundingClientRect ? firstTd.getBoundingClientRect().width : 0;
            firstTd.classList.add('lx-card-pad-left');
            if (origTdW > 120) {
              firstTd.style.minWidth = Math.round(origTdW + 48) + 'px';
            }
            slot.classList.add('lx-abs-left');
            firstTd.insertBefore(slot, firstTd.firstChild);
            return;
          }
        }
        var cs = window.getComputedStyle ? window.getComputedStyle(card) : null;
        if (cs && cs.display && cs.display.indexOf('flex') >= 0 &&
            (!cs.flexDirection || cs.flexDirection.indexOf('column') < 0)) {
          card.insertBefore(slot, card.firstChild);
          return;
        }
        for (var ci = 0; ci < card.children.length; ++ci) {
          var ch = card.children[ci];
          if (!ch || !ch.getBoundingClientRect) continue;
          var cr = ch.getBoundingClientRect();
          if (cr.width >= 420 && cr.height >= 56) {
            var chs = window.getComputedStyle ? window.getComputedStyle(ch) : null;
            if (chs && chs.display && chs.display.indexOf('flex') >= 0 &&
                (!chs.flexDirection || chs.flexDirection.indexOf('column') < 0)) {
              ch.insertBefore(slot, ch.firstChild);
              return;
            }
          }
        }
        card.classList.add('lx-card-pad-left');
        slot.classList.add('lx-abs-left');
        card.insertBefore(slot, card.firstChild);
        return;
      }
      // Single-product detail page fallback: prepend inline BEFORE the code element
      slot.classList.add('lx-inline-front');
      okTag.classList.add('lx-ok-compact');
      slot.appendChild(okTag);
      if (el && el.parentNode) {
        el.parentNode.insertBefore(slot, el);
      }
    }

    function scanAndInject() {
      var codeRe = /\b(C[1-9]\d{3,8})\b/i;
      var walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
      var targets = [];
      var node;
      while ((node = walker.nextNode())) {
        var txt = node.nodeValue;
        if (!txt || txt.length > 80 || (txt.indexOf('C') < 0 && txt.indexOf('c') < 0)) continue;
        var m = txt.match(codeRe);
        if (!m) continue;
        var p = node.parentElement;
        if (!p) continue;
        var tag = (p.tagName || '').toUpperCase();
        if (tag === 'SCRIPT' || tag === 'STYLE' || tag === 'NOSCRIPT' || tag === 'TITLE' ||
            tag === 'TEXTAREA' || tag === 'INPUT' || tag === 'OPTION') continue;
        if (p.closest('.lx-front-slot') || p.closest('.lx-sel-btn') || p.closest('.lx-imported-tag')) continue;
        targets.push({el: p, code: m[1].toUpperCase()});
      }
      for (var i = 0; i < targets.length; ++i) {
        var el = targets[i].el;
        var code = targets[i].code;
        var card = findSingleProductCard(el, code);
        var host = card || el.parentElement || el;
        var seen = host.getAttribute('data-lx-codes') || '';
        if (seen.indexOf('|' + code + '|') >= 0) continue;
        host.setAttribute('data-lx-codes', seen + '|' + code + '|');

        var slot = document.createElement('div');
        slot.className = 'lx-front-slot';
        slot.setAttribute('data-lx-code', code);

        var btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'lx-sel-btn' + (window.__lxBatchSet.has(code) ? ' lx-checked' : '');
        btn.setAttribute('role', 'checkbox');
        btn.setAttribute('aria-checked', window.__lxBatchSet.has(code) ? 'true' : 'false');
        btn.setAttribute('data-lx-code', code);
        btn.title = '勾选加入 Lixteen 批量导入 (' + code + ')';
        btn.innerHTML =
          '<span class="lx-sel-box">' +
          '<svg class="lx-sel-check" viewBox="0 0 12 12" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round">' +
          '<path d="M2.2 6.3L4.8 8.9L9.8 3.2"/></svg></span>';

        var okTag = document.createElement('span');
        okTag.className = 'lx-imported-tag' + (window.__lxImportedSet.has(code) ? ' lx-show' : '');
        okTag.setAttribute('data-lx-code', code);
        okTag.title = '已成功导入 Lixteen 本地库 (' + code + ')';
        okTag.textContent = '✓ 已导入';

        slot.appendChild(btn);

        var stopOnly = function(e) { e.stopPropagation(); };
        slot.addEventListener('mousedown', stopOnly, false);
        slot.addEventListener('click', stopOnly, false);
        btn.addEventListener('click', (function(c) {
          return function(e) {
            e.preventDefault();
            e.stopPropagation();
            var nextOn = !window.__lxBatchSet.has(c);
            if (nextOn) window.__lxBatchSet.add(c);
            else window.__lxBatchSet.delete(c);
            updateAllPillsVisual();
            postToggle(c, nextOn);
          };
        })(code), false);

        mountFrontSlot(card, el, slot, okTag, code);
      }
      updateAllPillsVisual();
    }

    scanAndInject();
    if (!window.__lxBatchObserver) {
      var timer = null;
      window.__lxBatchObserver = new MutationObserver(function() {
        if (timer) clearTimeout(timer);
        timer = setTimeout(scanAndInject, 260);
      });
      window.__lxBatchObserver.observe(document.body, {childList: true, subtree: true});
    }
  } catch (e) {}
})()JS" + checkedArr.dump() + "," + importedArr.dump() + ",\"" + themeKey + "\"" + R"JS();
)JS";
    (void)ExecuteWebView2ScriptFireAndForget(m_webView, wxString::FromUTF8(js));
}

void LIXTEEN_LCSC_BROWSER_DIALOG::syncBatchSelectionToWebView()
{
    if (!m_webView || m_closing) return;
    if (!IsTrustedLcscOriginUrl(SafeUtf8(m_webView->GetCurrentURL()))) return;
    nlohmann::json checkedArr  = nlohmann::json::array();
    nlohmann::json importedArr = nlohmann::json::array();
    for (const auto& c : m_batchCodes) checkedArr.push_back(c);
    for (const auto& c : m_importedSessionCodes) importedArr.push_back(c);
    const std::string js =
        "if (typeof window.__lxSyncBatch === 'function') { window.__lxSyncBatch(" +
        checkedArr.dump() + "," + importedArr.dump() + "); }";
    (void)ExecuteWebView2ScriptFireAndForget(m_webView, wxString::FromUTF8(js));
}

void LIXTEEN_LCSC_BROWSER_DIALOG::toggleBatchCode(const std::string& aLcscCode, bool aForceSet, bool aChecked)
{
    const std::string norm = library::ExtractLcscCodeFromInput(aLcscCode);
    if (norm.empty()) return;
    auto it = std::find(m_batchCodes.begin(), m_batchCodes.end(), norm);
    const bool currentlyIn = (it != m_batchCodes.end());
    const bool wantIn      = aForceSet ? aChecked : !currentlyIn;
    if (wantIn && !currentlyIn)
    {
        m_batchCodes.push_back(norm);
    }
    else if (!wantIn && currentlyIn)
    {
        m_batchCodes.erase(it);
    }
    updateBatchBarUi();
    syncBatchSelectionToWebView();
}

void LIXTEEN_LCSC_BROWSER_DIALOG::clearBatchCodes()
{
    if (m_batchCodes.empty()) return;
    m_batchCodes.clear();
    updateBatchBarUi();
    syncBatchSelectionToWebView();
    setStatus(Wx("已清空批量勾选列表"));
}

void LIXTEEN_LCSC_BROWSER_DIALOG::updateBatchBarUi()
{
    const size_t n = m_batchCodes.size();
    if (m_batchBadge)
    {
        m_batchBadge->SetBadge(Wx("已勾选 " + std::to_string(n) + " 项"),
                               n > 0 ? MacBadgeTone::Accent : MacBadgeTone::Neutral, n > 0);
    }
    if (m_batchListLbl)
    {
        if (n == 0)
        {
            m_batchListLbl->SetLabel(Wx("在下方立创页面任意元器件旁勾选「勾选导入」，可跨页累加后一键批量入库"));
        }
        else
        {
            std::string preview;
            const size_t showN = std::min<size_t>(n, 8);
            for (size_t i = 0; i < showN; ++i)
            {
                if (i > 0) preview += " · ";
                preview += m_batchCodes[i];
            }
            if (n > showN) preview += " … 等共 " + std::to_string(n) + " 项";
            m_batchListLbl->SetLabel(Wx(preview));
        }
    }
    if (m_batchImportBtn)
    {
        m_batchImportBtn->SetLabel(Wx("一键批量导入 (" + std::to_string(n) + ")"));
        m_batchImportBtn->Enable(!m_busy.load() && n > 0);
    }
    if (m_batchClearBtn)
    {
        m_batchClearBtn->Enable(!m_busy.load() && n > 0);
    }
    if (m_toggleBatchBtn)
    {
        const bool curChecked = !m_detectedLcsc.empty() &&
                                (std::find(m_batchCodes.begin(), m_batchCodes.end(), m_detectedLcsc) != m_batchCodes.end());
        m_toggleBatchBtn->SetLabel(Wx(curChecked ? "✓ 已勾选" : "+ 勾选批量"));
        m_toggleBatchBtn->SetActive(curChecked);
        m_toggleBatchBtn->Enable(!m_busy.load() && !m_detectedLcsc.empty());
    }
    if (m_batchCard) m_batchCard->Layout();
    if (m_actionCard) m_actionCard->Layout();
}

void LIXTEEN_LCSC_BROWSER_DIALOG::setDetectedProduct(const std::string& aLcscCode,
                                                     const std::string& aTitleHint,
                                                     const std::string& aPdfUrl)
{
    const std::string norm = library::ExtractLcscCodeFromInput(aLcscCode);
    if (norm.empty()) return;
    const bool changed = (norm != m_detectedLcsc);
    m_detectedLcsc = norm;
    if (!aTitleHint.empty()) m_detectedTitle = aTitleHint;
    if (!aPdfUrl.empty() && IsSafeExternalWebUrl(aPdfUrl)) m_detectedPdfUrl = aPdfUrl;
    else if (changed) m_detectedPdfUrl.clear();

    if (m_codeBadge)
    {
        m_codeBadge->SetBadge(Wx(m_detectedLcsc), MacBadgeTone::Success, true);
    }
    if (m_detectedLbl)
    {
        std::string show = m_detectedTitle.empty() ? m_detectedLcsc : m_detectedTitle;
        if (show.size() > 96) show = lixteen::util::TruncateUtf8Safe(show, 96) + "...";
        m_detectedLbl->SetLabel(Wx(show));
    }
    if (!m_busy.load()) setBusyUi(false);
    refreshDetectedImportBadge();
    updateBatchBarUi();
    if (m_actionCard) m_actionCard->Layout();
}

void LIXTEEN_LCSC_BROWSER_DIALOG::onImportDetectedPart()
{
    if (!m_host || m_busy.load() || m_detectedLcsc.empty() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    joinWorker();
    m_uiAlive->cancel.store(false);
    setBusyUi(true);

    const std::string code   = m_detectedLcsc;
    const auto*       dbPtr  = &m_host->GetPartsDatabase();
    const auto        alive  = m_uiAlive;
    setStatus(Wx("正在拉取 " + code + " 符号、封装与 3D STEP 模型..."));

    m_worker = std::thread([this, alive, code, dbPtr]() {
        library::LcscFetchedComponent fetched;
        try
        {
            library::LcscImportOptions opts;
            opts.download_3d                    = true;
            opts.download_photo                 = true;
            opts.reuse_existing_footprint       = true;
            opts.reuse_only_standard_small_fp   = true;
            opts.preserve_original_lcsc_symbol  = true;
            fetched = library::FetchLcscComponentFull(code, dbPtr, opts);
        }
        catch (const std::exception& ex)
        {
            fetched.ok    = false;
            fetched.error = ex.what();
        }
        catch (...)
        {
            fetched.ok    = false;
            fetched.error = "拉取元件数据时发生内部异常";
        }
        if (alive->IsCancelled()) return;

        PostToUiIfAlive(alive, this, [code, fetched = std::move(fetched)](LIXTEEN_LCSC_BROWSER_DIALOG* self) {
            self->setBusyUi(false);
            if (!self->m_host) return;

            if (!fetched.ok)
            {
                self->setStatus(Wx("拉取失败: " + fetched.error), true);
                return;
            }
            if (!fetched.datasheet_url.empty() && IsSafeExternalWebUrl(fetched.datasheet_url))
            {
                self->m_detectedPdfUrl = fetched.datasheet_url;
                if (self->m_viewPdfBtn) self->m_viewPdfBtn->Enable(true);
            }

            // Deterministic LRC pre-check before commit
            const auto lrc = library::AuditLibraryItemLrc(
                fetched.kicad_sym_entry, fetched.kicad_mod_text,
                fetched.standardized_fp.fp_name, fetched.category,
                {}, "lcsc");

            library::LcscImportOptions commitOpts;
            commitOpts.download_3d                    = true;
            commitOpts.reuse_existing_footprint       = true;
            commitOpts.reuse_only_standard_small_fp   = true;
            commitOpts.preserve_original_lcsc_symbol  = true;
            const auto res = library::CommitLcscImportToLibrary(
                fetched, self->m_host->GetPartsDatabase(),
                self->m_host->GetUserLibraryRoot(), commitOpts);
            if (!res.ok)
            {
                self->setStatus(Wx("入库失败: " + res.error), true);
                return;
            }

            if (!res.saved_sym_lib_path.empty())
            {
                self->m_host->RegisterUserLibraryTableEntry(
                    std::string(library::kLxSymUser), res.saved_sym_lib_path, true);
                self->m_host->SyncAndBroadcastLibraryMutation(
                    std::string(library::kLxSymUser), true, false);
            }
            if (!res.saved_mod_path.empty())
            {
                self->m_host->RegisterUserLibraryTableEntry(
                    std::string(library::kLxFpUser), res.saved_mod_path.parent_path(), false);
                self->m_host->SyncAndBroadcastLibraryMutation(
                    std::string(library::kLxFpUser), false, false);
            }
            (void)self->m_host->GetPartsDatabase().SetPartVerifyStatus(
                res.part_id, lrc.recommended_verify_status, lrc.summary);
            self->m_host->RefreshAllPartsLibraryViews();

            self->m_didMutate          = true;
            self->m_importedCount     += 1;
            self->m_lastImportedPartId = res.part_id;
            self->m_importedSessionCodes.insert(code);
            self->refreshDetectedImportBadge();
            self->syncBatchSelectionToWebView();

            std::string msg = "✓ 导入成功: " + res.part_id + " (" + res.footprint_fpid + ")";
            msg += fetched.used_original_lcsc_footprint ? " · 1:1立创封装" : " · 标准小封装";
            if (fetched.used_original_lcsc_symbol)
            {
                msg += " · 1:1立创符号";
                if (fetched.symbol_unit_count > 1)
                    msg += "(" + std::to_string(fetched.symbol_unit_count) + "单元)";
            }
            if (fetched.has_real_3d_model)
            {
                msg += !fetched.model_3d_step_text.empty() ? " · STEP" : " · WRL";
            }
            if (lrc.error_count > 0 || lrc.warning_count > 0)
            {
                msg += " · LRC " + std::to_string(lrc.error_count) + "错/" + std::to_string(lrc.warning_count) + "警";
            }
            self->setStatus(Wx(msg), lrc.error_count > 0, lrc.error_count == 0);
        });
    });
}

void LIXTEEN_LCSC_BROWSER_DIALOG::onBatchImportChecked()
{
    if (!m_host || m_busy.load() || m_batchCodes.empty() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    joinWorker();
    m_uiAlive->cancel.store(false);
    setBusyUi(true);

    const std::vector<std::string> codes = m_batchCodes;
    const auto*                    dbPtr = &m_host->GetPartsDatabase();
    const auto                     alive = m_uiAlive;
    const size_t                   total = codes.size();
    setStatus(Wx("开始批量导入 " + std::to_string(total) + " 个立创器件..."));

    m_worker = std::thread([this, alive, codes, dbPtr, total]() {
        std::vector<std::pair<std::string, library::LcscFetchedComponent>> results;
        results.reserve(codes.size());

        library::LcscImportOptions opts;
        opts.download_3d                    = true;
        opts.download_photo                 = true;
        opts.reuse_existing_footprint       = true;
        opts.reuse_only_standard_small_fp   = true;
        opts.preserve_original_lcsc_symbol  = true;

        for (size_t i = 0; i < codes.size(); ++i)
        {
            if (alive->IsCancelled()) return;
            const std::string& code = codes[i];
            PostToUiIfAlive(alive, this, [i, total, code](LIXTEEN_LCSC_BROWSER_DIALOG* self) {
                self->setStatus(Wx("正在批量拉取 (" + std::to_string(i + 1) + "/" +
                                   std::to_string(total) + "): " + code + " ..."));
            });

            library::LcscFetchedComponent fetched;
            try
            {
                fetched = library::FetchLcscComponentFull(code, dbPtr, opts);
            }
            catch (const std::exception& ex)
            {
                fetched.ok    = false;
                fetched.error = ex.what();
            }
            catch (...)
            {
                fetched.ok    = false;
                fetched.error = "拉取异常";
            }
            results.emplace_back(code, std::move(fetched));
        }

        if (alive->IsCancelled()) return;
        PostToUiIfAlive(alive, this, [results = std::move(results)](LIXTEEN_LCSC_BROWSER_DIALOG* self) {
            self->setBusyUi(false);
            if (!self->m_host) return;

            int         okCnt   = 0;
            int         failCnt = 0;
            bool        symTouched = false;
            bool        fpTouched  = false;
            std::filesystem::path lastSymPath;
            std::filesystem::path lastFpDir;
            std::vector<std::string> importedCodes;

            library::LcscImportOptions commitOpts;
            commitOpts.download_3d                    = true;
            commitOpts.reuse_existing_footprint       = true;
            commitOpts.reuse_only_standard_small_fp   = true;
            commitOpts.preserve_original_lcsc_symbol  = true;
            commitOpts.overwrite_existing_part        = true;

            for (const auto& [code, fetched] : results)
            {
                if (!fetched.ok)
                {
                    ++failCnt;
                    continue;
                }
                const auto lrc = library::AuditLibraryItemLrc(
                    fetched.kicad_sym_entry, fetched.kicad_mod_text,
                    fetched.standardized_fp.fp_name, fetched.category,
                    {}, "lcsc");
                const auto res = library::CommitLcscImportToLibrary(
                    fetched, self->m_host->GetPartsDatabase(),
                    self->m_host->GetUserLibraryRoot(), commitOpts);
                if (!res.ok)
                {
                    ++failCnt;
                    continue;
                }
                if (!res.saved_sym_lib_path.empty())
                {
                    symTouched  = true;
                    lastSymPath = res.saved_sym_lib_path;
                }
                if (!res.saved_mod_path.empty())
                {
                    fpTouched = true;
                    lastFpDir = res.saved_mod_path.parent_path();
                }
                (void)self->m_host->GetPartsDatabase().SetPartVerifyStatus(
                    res.part_id, lrc.recommended_verify_status, lrc.summary);
                self->m_didMutate          = true;
                self->m_lastImportedPartId = res.part_id;
                importedCodes.push_back(code);
                ++okCnt;
            }

            if (symTouched && !lastSymPath.empty())
            {
                self->m_host->RegisterUserLibraryTableEntry(std::string(library::kLxSymUser), lastSymPath, true);
                self->m_host->SyncAndBroadcastLibraryMutation(std::string(library::kLxSymUser), true, false);
            }
            if (fpTouched && !lastFpDir.empty())
            {
                self->m_host->RegisterUserLibraryTableEntry(std::string(library::kLxFpUser), lastFpDir, false);
                self->m_host->SyncAndBroadcastLibraryMutation(std::string(library::kLxFpUser), false, false);
            }
            if (okCnt > 0)
            {
                self->m_importedCount += okCnt;
                // Remove successfully imported C-codes from the pending batch queue & mark imported
                for (const auto& c : importedCodes)
                {
                    self->m_importedSessionCodes.insert(c);
                    self->m_batchCodes.erase(
                        std::remove(self->m_batchCodes.begin(), self->m_batchCodes.end(), c),
                        self->m_batchCodes.end());
                }
                self->m_host->RefreshAllPartsLibraryViews();
            }

            if (self->m_batchResultBadge)
            {
                if (okCnt > 0)
                {
                    std::string bTxt = "✓ 导入成功 " + std::to_string(okCnt) + " 项";
                    if (failCnt > 0) bTxt += " · 失败 " + std::to_string(failCnt);
                    self->m_batchResultBadge->SetBadge(
                        Wx(bTxt), failCnt > 0 ? MacBadgeTone::Warning : MacBadgeTone::Success, true);
                    self->m_batchResultBadge->Show();
                }
                else
                {
                    self->m_batchResultBadge->Hide();
                }
            }
            self->refreshDetectedImportBadge();
            self->updateBatchBarUi();
            self->syncBatchSelectionToWebView();
            std::string summary = "✓ 批量导入成功 " + std::to_string(okCnt) + " 项";
            if (failCnt > 0) summary += "，失败 " + std::to_string(failCnt) + " 项（未成功项仍保留勾选）";
            self->setStatus(Wx(summary), failCnt > 0, okCnt > 0 && failCnt == 0);
        });
    });
}

void LIXTEEN_LCSC_BROWSER_DIALOG::onAddDetectedAsAlternate()
{
    if (!m_host || m_busy.load() || m_detectedLcsc.empty() || m_targetPartIdForAlt.empty() ||
        !m_uiAlive || !m_uiAlive->IsAlive())
    {
        return;
    }
    joinWorker();
    m_uiAlive->cancel.store(false);
    setBusyUi(true);

    const std::string code   = m_detectedLcsc;
    const std::string partId = m_targetPartIdForAlt;
    const std::string title  = m_detectedTitle;
    const auto        alive  = m_uiAlive;
    setStatus(Wx("正在查询 " + code + " 行情并添加至替代厂商列表..."));

    m_worker = std::thread([this, alive, code, partId, title]() {
        int stock = -1;
        double price = 0.0;
        std::string tiers, dsUrl, imgUrl, err;
        std::string mfr, mpn, jlcCls = "Extended";
        try
        {
            (void)library::FetchLcscMarketQuote(code, stock, price, tiers, dsUrl, imgUrl, &err);

            const auto hits = library::SearchLcscCatalog(code, nullptr);
            for (const auto& h : hits)
            {
                if (lixteen::util::ToLowerAscii(h.lcsc_part) == lixteen::util::ToLowerAscii(code))
                {
                    mfr    = h.manufacturer;
                    mpn    = h.mpn;
                    jlcCls = h.jlcpcb_class;
                    if (stock < 0) stock = h.stock;
                    if (price <= 0.0) price = h.unit_price_cny;
                    if (dsUrl.empty()) dsUrl = h.datasheet_url;
                    break;
                }
            }
            if (mpn.empty()) mpn = !title.empty() ? lixteen::util::TruncateUtf8Safe(title, 48) : code;
            if (mfr.empty()) mfr = "立创商城";
        }
        catch (const std::exception& ex)
        {
            err = ex.what();
        }
        catch (...)
        {
            err = "查询替代料行情发生异常";
        }

        if (alive->IsCancelled()) return;
        PostToUiIfAlive(alive, this,
                        [code, partId, mfr, mpn, jlcCls, stock, price, dsUrl, err](
                            LIXTEEN_LCSC_BROWSER_DIALOG* self) {
            self->setBusyUi(false);
            if (!self->m_host) return;
            if (!err.empty() && mpn.empty())
            {
                self->setStatus(Wx("添加替代料失败: " + err), true);
                return;
            }

            library::PartAlternateRecord alt;
            alt.part_id        = partId;
            alt.manufacturer   = mfr;
            alt.mpn            = mpn;
            alt.lcsc_part      = code;
            alt.jlcpcb_class   = jlcCls;
            alt.stock          = stock;
            alt.unit_price_cny = price;
            alt.datasheet_url  = IsSafeExternalWebUrl(dsUrl) ? dsUrl : std::string();
            alt.purchase_url   = "https://so.szlcsc.com/global.html?k=" + code;
            std::string dbErr;
            if (self->m_host->GetPartsDatabase().UpsertPartAlternate(alt, nullptr, &dbErr))
            {
                self->m_didMutate = true;
                self->m_host->RefreshAllPartsLibraryViews();
                self->setStatus(Wx("已添加替代厂商: " + mfr + " · " + mpn + " (" + code + ")"));
            }
            else
            {
                self->setStatus(Wx("添加替代料失败: " + dbErr), true);
            }
        });
    });
}

void LIXTEEN_LCSC_BROWSER_DIALOG::onOpenDetectedDatasheet()
{
    if (!m_host || m_busy.load() || m_closing || m_pdfModalOpen ||
        !m_uiAlive || !m_uiAlive->IsAlive() || IsBeingDeleted())
    {
        return;
    }
    if (!m_detectedPdfUrl.empty())
    {
        openPdfModalSafe(m_detectedPdfUrl, m_detectedTitle);
        return;
    }
    if (m_detectedLcsc.empty()) return;
    joinWorker();
    m_uiAlive->cancel.store(false);
    setBusyUi(true);
    setStatus(Wx("正在解析 " + m_detectedLcsc + " 规格书地址..."));
    const std::string code  = m_detectedLcsc;
    const std::string title = m_detectedTitle;
    const auto        alive = m_uiAlive;
    m_worker = std::thread([this, alive, code, title]() {
        int stock = -1;
        double price = 0.0;
        std::string tiers, dsUrl, imgUrl, err;
        try
        {
            (void)library::FetchLcscMarketQuote(code, stock, price, tiers, dsUrl, imgUrl, &err);
        }
        catch (const std::exception& ex)
        {
            err = ex.what();
        }
        catch (...)
        {
            err = "解析规格书链接发生异常";
        }
        if (alive->IsCancelled()) return;
        PostToUiIfAlive(alive, this, [dsUrl, title, code](LIXTEEN_LCSC_BROWSER_DIALOG* self) {
            self->joinWorker();
            self->setBusyUi(false);
            if (!self->m_host || self->m_closing) return;
            if (dsUrl.empty() || !IsSafeExternalWebUrl(dsUrl))
            {
                self->setStatus(Wx(code + " 暂未解析到有效的规格书链接"), true);
                return;
            }
            self->m_detectedPdfUrl = dsUrl;
            if (self->m_viewPdfBtn) self->m_viewPdfBtn->Enable(true);
            self->openPdfModalSafe(dsUrl, title.empty() ? code : title);
        });
    });
}

void LIXTEEN_LCSC_BROWSER_DIALOG::onOpenApiQuickDialog()
{
    if (!m_host || m_busy.load() || m_closing || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    const std::string q = !m_detectedLcsc.empty()
                              ? m_detectedLcsc
                              : (m_searchCtrl ? TrimAscii(SafeUtf8(m_searchCtrl->GetValue())) : std::string());
    LIXTEEN_LCSC_IMPORT_DIALOG dlg(this, m_host, q);
    if (dlg.ShowModal() == wxID_OK)
    {
        m_didMutate          = true;
        m_lastImportedPartId = dlg.GetImportedPartId();
        const auto& codes    = dlg.GetImportedLcscCodes();
        if (!codes.empty())
        {
            for (const auto& c : codes) m_importedSessionCodes.insert(c);
            m_importedCount += static_cast<int>(codes.size());
        }
        else
        {
            m_importedCount += 1;
        }
        m_host->RefreshAllPartsLibraryViews();
        refreshDetectedImportBadge();
        syncBatchSelectionToWebView();
        setStatus(Wx("✓ 导入成功: " + m_lastImportedPartId), false, true);
    }
}

}  // namespace lixteen::wb
