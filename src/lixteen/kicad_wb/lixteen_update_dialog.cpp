#include "kicad_wb/lixteen_update_dialog.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/version.h"

#include <lixteen_theme_bridge.h>

#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/weakref.h>
#include <wx/utils.h>

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <utility>

namespace lixteen::wb
{
namespace detail
{

class MacProgressBar : public wxControl
{
public:
    explicit MacProgressBar(wxWindow* aParent)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &MacProgressBar::onPaint, this);
    }

    void SetProgress(int aPercent, bool aIndeterminate = false)
    {
        const int clamped  = std::clamp(aPercent, 0, 100);
        const bool changed = (m_percent != clamped || m_indeterminate != aIndeterminate);
        m_percent          = clamped;
        m_indeterminate    = aIndeterminate;
        if (changed)
        {
            Refresh(false);
        }
    }

    void ApplyTheme()
    {
        Refresh(false);
    }

protected:
    wxSize DoGetBestSize() const override
    {
        return wxSize(FromDIP(360), FromDIP(8));
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }

        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        dc.SetBrush(wxBrush(pal.chromeBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.x, sz.y);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
        {
            return;
        }

        const double h   = static_cast<double>(sz.y);
        const double w   = static_cast<double>(sz.x);
        const double rad = h * 0.5;

        gc->SetBrush(gc->CreateBrush(wxBrush(pal.pillSlotBg)));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(0.0, 0.0, w, h, rad);

        const double frac = m_indeterminate ? 0.35 : (static_cast<double>(m_percent) / 100.0);
        const double fw   = std::max(0.0, w * frac);
        if (fw >= 2.0)
        {
            gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentBlue)));
            const double x0 = m_indeterminate ? w * 0.25 : 0.0;
            gc->DrawRoundedRectangle(x0, 0.0, std::min(fw, w - x0), h, rad);
        }
    }

    int  m_percent       = 0;
    bool m_indeterminate = false;
};

} // namespace detail

namespace
{

std::string FormatMegabytes(std::uint64_t aBytes)
{
    const double mb = static_cast<double>(aBytes) / (1024.0 * 1024.0);
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << mb << " MB";
    return oss.str();
}

std::string FormatSpeed(double aBytesPerSec)
{
    if (aBytesPerSec < 1024.0)
    {
        return {};
    }
    std::ostringstream oss;
    if (aBytesPerSec >= 1024.0 * 1024.0)
    {
        oss << std::fixed << std::setprecision(1) << (aBytesPerSec / (1024.0 * 1024.0)) << " MB/s";
    }
    else
    {
        oss << std::fixed << std::setprecision(0) << (aBytesPerSec / 1024.0) << " KB/s";
    }
    return oss.str();
}

} // namespace

LixteenUpdateDialog::LixteenUpdateDialog(wxWindow* aParent, Options aOptions)
    : wxDialog(aParent,
               wxID_ANY,
               wxString::FromUTF8("检查软件更新"),
               wxDefaultPosition,
               wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE),
      m_options(std::move(aOptions)),
      m_cancelToken(std::make_shared<std::atomic<bool>>(false))
{
    if (m_options.current_version.empty())
    {
        m_options.current_version = std::string(lixteen::kVersion);
    }
    if (m_options.current_hotfix_rev < 0)
    {
        m_options.current_hotfix_rev =
            lixteen::update::DetectCurrentProcessHotfixRev(m_options.current_version);
    }

    SetClientSize(wxSize(FromDIP(520), FromDIP(390)));
    SetEscapeId(wxID_CANCEL);
    LixteenApplyAppWindowIcon(this);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Header row
    auto* headerRow = new wxBoxSizer(wxHORIZONTAL);
    auto* iconCtrl  = new wxStaticBitmap(this, wxID_ANY, RenderLixteenBrandBitmap(FromDIP(48)));
    headerRow->Add(iconCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(14));

    auto* titleCol = new wxBoxSizer(wxVERTICAL);
    auto* topLine  = new wxBoxSizer(wxHORIZONTAL);
    m_titleLbl     = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("ViaLeap 软件更新"));
    LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    topLine->Add(m_titleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    m_statusBadge = new MacStatusBadge(
        this, wxString::FromUTF8("检查中"), MacBadgeTone::Neutral, true);
    topLine->Add(m_statusBadge, 0, wxALIGN_CENTER_VERTICAL);
    titleCol->Add(topLine, 0, wxBOTTOM, FromDIP(4));

    const std::string curVerDisp =
        m_options.current_hotfix_rev > 0
            ? ("v" + m_options.current_version + " (热补丁 #" +
               std::to_string(m_options.current_hotfix_rev) + ")")
            : ("v" + m_options.current_version);
    m_subtitleLbl = new wxStaticText(
        this, wxID_ANY,
        wxString::FromUTF8("当前版本 " + curVerDisp + " · 正式稳定版通道"));
    titleCol->Add(m_subtitleLbl, 0);
    headerRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL);
    root->Add(headerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(18));

    // Notes card
    m_notesCard = new MacCardPanel(this, 10);
    auto* cardSizer = new wxBoxSizer(wxVERTICAL);
    m_notesCtrl     = new wxTextCtrl(
        m_notesCard, wxID_ANY, wxEmptyString,
        wxDefaultPosition, wxDefaultSize,
        wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxBORDER_NONE);
    cardSizer->Add(m_notesCtrl, 1, wxEXPAND | wxALL, FromDIP(12));
    m_notesCard->SetSizer(cardSizer);
    root->Add(m_notesCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

    // Progress indicator + status text
    auto* progCol = new wxBoxSizer(wxVERTICAL);
    m_progressBar = new detail::MacProgressBar(this);
    m_progressLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("正在连接更新服务器..."));
    progCol->Add(m_progressBar, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    progCol->Add(m_progressLbl, 0, wxEXPAND);
    root->Add(progCol, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    // Footer buttons
    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    m_skipBtn    = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("跳过此版本"),
        MacIconId::None, MacButtonVariant::Ghost);
    m_skipBtn->SetUseParentBg(true);
    m_skipBtn->SetMinHeightDip(30);
    btnRow->Add(m_skipBtn, 0);
    m_websiteBtn = new MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("前往官网下载"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_websiteBtn->SetUseParentBg(true);
    m_websiteBtn->SetMinHeightDip(30);
    m_websiteBtn->SetToolTip("https://eda.lixteen.com/#download");
    m_websiteBtn->Hide();
    btnRow->Add(m_websiteBtn, 0);
    m_websiteBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (!wxLaunchDefaultBrowser("https://eda.lixteen.com/#download"))
        {
            m_progressLbl->SetLabel(wxString::FromUTF8("无法打开浏览器，请复制上方网址手动访问。"));
            Layout();
        }
    });
    btnRow->AddStretchSpacer(1);

    m_laterBtn = new MacToolbarButton(
        this, wxID_CANCEL, wxString::FromUTF8("稍后提醒"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_laterBtn->SetUseParentBg(true);
    m_laterBtn->SetMinHeightDip(30);
    btnRow->Add(m_laterBtn, 0, wxRIGHT, FromDIP(8));

    m_primaryBtn = new MacToolbarButton(
        this, wxID_OK, wxString::FromUTF8("立即更新并重启"),
        MacIconId::None, MacButtonVariant::PrimaryAccent);
    m_primaryBtn->SetUseParentBg(true);
    m_primaryBtn->SetMinHeightDip(30);
    btnRow->Add(m_primaryBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxALL, FromDIP(16));

    m_skipBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_options.on_skip_version && !m_checkResult.manifest.version.empty())
        {
            m_options.on_skip_version(lixteen::update::FormatUpdateReleaseKey(
                m_checkResult.manifest.version, m_checkResult.manifest.hotfix_rev));
        }
        requestCancelWorker();
        EndModal(wxID_IGNORE);
    });

    m_laterBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        requestCancelWorker();
        EndModal(wxID_CANCEL);
    });

    m_primaryBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_state == State::UpdateAvailable)
        {
            startDownloadAsync();
        }
        else if (m_state == State::UpToDate)
        {
            EndModal(wxID_OK);
        }
        else if (m_state == State::Error)
        {
            startCheckAsync();
        }
    });

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) {
        requestCancelWorker();
        EndModal(wxID_CANCEL);
    });

    SetSizer(root);
    ApplyCurrentTheme();
    CenterOnParent();

    if (m_options.initial_check.has_value())
    {
        applyCheckResult(*m_options.initial_check);
    }
    else
    {
        startCheckAsync();
    }
}

LixteenUpdateDialog::~LixteenUpdateDialog()
{
    requestCancelWorker();
    if (m_workerThread.joinable())
    {
        m_workerThread.join();
    }
}

void LixteenUpdateDialog::ApplyCurrentTheme()
{
    const LIXTEEN_UI_PALETTE& pal  = LixteenGetActiveUiPalette();
    const bool                dark = (pal.mode == LIXTEEN_THEME_MODE::DARK);

    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, dark);

    if (m_titleLbl)
    {
        m_titleLbl->SetForegroundColour(pal.textPrimary);
        m_titleLbl->SetBackgroundColour(pal.chromeBg);
    }
    if (m_subtitleLbl)
    {
        m_subtitleLbl->SetForegroundColour(pal.textSecondary);
        m_subtitleLbl->SetBackgroundColour(pal.chromeBg);
    }
    if (m_statusBadge)
    {
        m_statusBadge->SetBackgroundColour(pal.chromeBg);
        m_statusBadge->ApplyTheme(dark);
    }
    if (m_notesCard)
    {
        m_notesCard->SetCardColours(pal.surfaceBg, pal.hairline);
    }
    if (m_notesCtrl)
    {
        m_notesCtrl->SetBackgroundColour(pal.surfaceBg);
        m_notesCtrl->SetForegroundColour(pal.textPrimary);
    }
    if (m_progressBar)
    {
        m_progressBar->ApplyTheme();
    }
    if (m_progressLbl)
    {
        m_progressLbl->SetForegroundColour(pal.textSecondary);
        m_progressLbl->SetBackgroundColour(pal.chromeBg);
    }
    for (MacToolbarButton* btn : {m_skipBtn, m_websiteBtn, m_laterBtn, m_primaryBtn})
    {
        if (btn)
        {
            btn->ApplyTheme(dark);
        }
    }

    SyncWindowSubtreeExplorerTheme(this, dark);
    LixteenApplyUiFontToWindowTree(this);
    Refresh();
}

void LixteenUpdateDialog::requestCancelWorker()
{
    if (m_cancelToken)
    {
        m_cancelToken->store(true, std::memory_order_relaxed);
    }
}

void LixteenUpdateDialog::setState(State aState)
{
    m_state = aState;
    const bool checking = (aState == State::Checking);
    const bool busy     = (aState == State::Downloading || aState == State::Verifying ||
                           aState == State::ReadyToRestart);
    const bool avail    = (aState == State::UpdateAvailable);

    m_skipBtn->Show(avail);
    m_websiteBtn->Show(aState == State::Error);
    m_laterBtn->SetLabel(wxString::FromUTF8(busy ? "取消" : "关闭"));
    m_laterBtn->Enable(aState != State::ReadyToRestart);

    if (checking)
    {
        m_primaryBtn->Hide();
        m_progressBar->Show();
        m_progressBar->SetProgress(0, true);
    }
    else if (avail)
    {
        m_skipBtn->SetLabel(wxString::FromUTF8(m_checkResult.is_hotfix ? "跳过此补丁" : "跳过此版本"));
        m_primaryBtn->Show();
        m_primaryBtn->Enable(true);
        m_primaryBtn->SetLabel(
            wxString::FromUTF8(m_checkResult.is_hotfix ? "立即安装补丁并重启" : "立即更新并重启"));
        m_progressBar->Hide();
    }
    else if (busy)
    {
        m_primaryBtn->Show();
        m_primaryBtn->Enable(false);
        m_primaryBtn->SetLabel(wxString::FromUTF8("正在更新..."));
        m_progressBar->Show();
    }
    else if (aState == State::UpToDate)
    {
        m_primaryBtn->Show();
        m_primaryBtn->Enable(true);
        m_primaryBtn->SetLabel(wxString::FromUTF8("确定"));
        m_progressBar->Hide();
    }
    else
    {
        m_primaryBtn->Show();
        m_primaryBtn->Enable(true);
        m_primaryBtn->SetLabel(wxString::FromUTF8("重试检查"));
        m_progressBar->Hide();
    }

    Layout();
}

void LixteenUpdateDialog::showUpdateFailure(const char* aStage, const std::string& aReason)
{
    m_statusBadge->SetBadge(wxString::FromUTF8(aStage), MacBadgeTone::Danger, true);
    const std::string message =
        "请前往 ViaLeap 官网下载最新安装包，手动完成更新。\n"
        "https://eda.lixteen.com/#download\n"
        "原因：" + aReason;
    m_notesCtrl->ChangeValue(wxString::FromUTF8(message));
    m_notesCtrl->ShowPosition(0);
    m_progressLbl->SetLabel(wxString::FromUTF8("手动安装前，请先保存工程并关闭 ViaLeap。"));
    setState(State::Error);
}

void LixteenUpdateDialog::applyCheckResult(const lixteen::update::UpdateCheckResult& aResult)
{
    m_checkResult = aResult;
    if (m_options.on_check_completed)
    {
        m_options.on_check_completed(aResult);
    }
    if (!aResult.ok)
    {
        showUpdateFailure("检查失败", aResult.error_message);
        return;
    }

    if (!aResult.update_available)
    {
        const std::string verInfo = aResult.manifest.version.empty()
                                        ? m_options.current_version
                                        : aResult.manifest.version;
        const std::string curVerDisp =
            m_options.current_hotfix_rev > 0
                ? ("v" + m_options.current_version + " (热补丁 #" +
                   std::to_string(m_options.current_hotfix_rev) + ")")
                : ("v" + m_options.current_version);
        if (!aResult.error_message.empty())
        {
            m_statusBadge->SetBadge(wxString::FromUTF8("暂无本机安装包"), MacBadgeTone::Neutral, true);
            std::string text = "当前已安装 ViaLeap " + curVerDisp + "。\n\n" + aResult.error_message;
            if (!aResult.manifest.notes.empty())
            {
                text += "\n\n上游新版本 (v" + verInfo + ") 说明：\n" + aResult.manifest.notes;
            }
            m_notesCtrl->SetValue(wxString::FromUTF8(text));
            m_progressLbl->SetLabel(wxString::FromUTF8("官方更新源暂未发布适用当前平台的安装包"));
            setState(State::UpToDate);
            return;
        }
        m_statusBadge->SetBadge(wxString::FromUTF8("已是最新"), MacBadgeTone::Success, true);
        std::string text = "当前已安装 ViaLeap " + curVerDisp + "，已是最新正式版本。";
        const auto curSemVer    = lixteen::update::ParseSemVer(m_options.current_version);
        const auto remoteSemVer = lixteen::update::ParseSemVer(aResult.manifest.version);
        const bool sameInstalledRelease =
            curSemVer.valid && remoteSemVer.valid &&
            lixteen::update::CompareSemVer(curSemVer, remoteSemVer) == 0 &&
            aResult.manifest.hotfix_rev <= m_options.current_hotfix_rev;
        const std::string notesText =
            (sameInstalledRelease && !aResult.manifest.notes.empty())
                ? aResult.manifest.notes
                : (verInfo == std::string(lixteen::kVersion) ? std::string(lixteen::kReleaseNotes) : std::string{});
        if (!notesText.empty())
        {
            text += "\n\n当前版本 (" + curVerDisp + ") 说明：\n" + notesText;
        }
        m_notesCtrl->SetValue(wxString::FromUTF8(text));
        m_progressLbl->SetLabel(wxString::FromUTF8("已核对正式稳定版更新清单"));
        setState(State::UpToDate);
        return;
    }

    const auto&       m = aResult.manifest;
    const std::string curVerDisp =
        m_options.current_hotfix_rev > 0
            ? ("v" + m_options.current_version + " (热补丁 #" +
               std::to_string(m_options.current_hotfix_rev) + ")")
            : ("v" + m_options.current_version);
    const std::string targetVerDisp =
        m.hotfix_rev > 0
            ? ("v" + m.version + " 热补丁 #" + std::to_string(m.hotfix_rev))
            : ("v" + m.version);
    m_statusBadge->SetBadge(wxString::FromUTF8(targetVerDisp), MacBadgeTone::Accent, true);
    if (aResult.is_hotfix)
    {
        m_subtitleLbl->SetLabel(wxString::FromUTF8(
            "当前版本 " + curVerDisp + " → 热补丁 #" + std::to_string(m.hotfix_rev) +
            " · 安装包 " + FormatMegabytes(m.size)));
    }
    else
    {
        m_subtitleLbl->SetLabel(wxString::FromUTF8(
            "当前版本 " + curVerDisp + " → 新版本 " + targetVerDisp +
            " · 安装包 " + FormatMegabytes(m.size)));
    }
    std::string noteBody = aResult.is_hotfix
                               ? ("发现同版本热补丁更新 ViaLeap " + targetVerDisp)
                               : ("发现可用新版本 ViaLeap " + targetVerDisp);
    if (!m.published_at.empty())
    {
        noteBody += " (" + m.published_at + ")";
    }
    noteBody += aResult.is_hotfix ? "\n\n热补丁修复内容：\n" : "\n\n更新内容：\n";
    const std::string& displayNotes =
        (aResult.is_hotfix && !m.hotfix_notes.empty()) ? m.hotfix_notes : m.notes;
    noteBody += displayNotes.empty() ? "包含界面优化、稳定性提升与问题修复。" : displayNotes;
    m_notesCtrl->SetValue(wxString::FromUTF8(noteBody));
    std::error_code cachedEc;
    const auto      cachedPath =
        lixteen::update::ResolveCachedInstallerPath(m, m_options.cache_dir);
    const bool hasCachedInstaller =
        !m_options.cache_dir.empty() &&
        std::filesystem::exists(cachedPath, cachedEc) &&
        std::filesystem::file_size(cachedPath, cachedEc) == m.size;
    if (aResult.is_hotfix)
    {
        m_progressLbl->SetLabel(wxString::FromUTF8(
            hasCachedInstaller
                ? "热补丁安装包已下载就绪，点击“立即安装补丁并重启”立即应用"
                : "点击“立即安装补丁并重启”将自动下载校验并无缝应用热补丁"));
    }
    else
    {
        m_progressLbl->SetLabel(wxString::FromUTF8(
            hasCachedInstaller
                ? "安装包已下载就绪，点击“立即更新并重启”立即安装升级"
                : "点击“立即更新并重启”将自动下载校验并无缝升级"));
    }
    setState(State::UpdateAvailable);
}

void LixteenUpdateDialog::startCheckAsync()
{
    if (m_workerActive.load(std::memory_order_relaxed))
    {
        return;
    }
    if (m_workerThread.joinable())
    {
        m_workerThread.join();
    }

    if (m_cancelToken)
    {
        m_cancelToken->store(false, std::memory_order_relaxed);
    }
    m_workerActive.store(true, std::memory_order_relaxed);
    m_statusBadge->SetBadge(wxString::FromUTF8("检查中"), MacBadgeTone::Neutral, true);
    m_notesCtrl->SetValue(wxString::FromUTF8("正在从官方更新通道获取版本信息..."));
    m_progressLbl->SetLabel(wxString::FromUTF8("正在连接更新服务器..."));
    setState(State::Checking);

    wxWeakRef<LixteenUpdateDialog> weakSelf(this);
    const std::string curVer       = m_options.current_version;
    const int         curHotfixRev = m_options.current_hotfix_rev;
    const std::string overrideUrl  = m_options.manifest_url_override;

    m_workerThread = std::thread([weakSelf, curVer, curHotfixRev, overrideUrl]() {
        const auto res = lixteen::update::CheckForUpdates(curVer, overrideUrl, 8000, curHotfixRev);
        wxTheApp->CallAfter([weakSelf, res]() {
            LixteenUpdateDialog* dlg = weakSelf.get();
            if (!dlg)
            {
                return;
            }
            dlg->m_workerActive.store(false, std::memory_order_relaxed);
            dlg->applyCheckResult(res);
        });
    });
}

void LixteenUpdateDialog::startDownloadAsync()
{
    if (m_workerActive.load(std::memory_order_relaxed))
    {
        return;
    }
    if (m_workerThread.joinable())
    {
        m_workerThread.join();
    }

    if (m_cancelToken)
    {
        m_cancelToken->store(false, std::memory_order_relaxed);
    }
    m_workerActive.store(true, std::memory_order_relaxed);
    m_statusBadge->SetBadge(wxString::FromUTF8("核对最新"), MacBadgeTone::Accent, true);
    m_progressLbl->SetLabel(wxString::FromUTF8("正在核对线上最新版本并准备下载..."));
    m_progressBar->SetProgress(0, false);
    setState(State::Downloading);

    wxWeakRef<LixteenUpdateDialog> weakSelf(this);
    const auto        manifest     = m_checkResult.manifest;
    const auto        cacheDir     = m_options.cache_dir;
    const auto        cancelToken  = m_cancelToken;
    const std::string curVer       = m_options.current_version;
    const int         curHotfixRev = m_options.current_hotfix_rev;
    const std::string overrideUrl  = m_options.manifest_url_override;

    m_workerThread = std::thread([weakSelf, manifest, cacheDir, cancelToken, curVer, curHotfixRev, overrideUrl]() {
        // Re-check live manifest right before download so a stale/deferred dialog always
        // jumps straight to the newest published release or hotfix instead of installing an older step.
        auto targetManifest = manifest;
        if (!cancelToken || !cancelToken->load(std::memory_order_relaxed))
        {
            const auto freshCheck =
                lixteen::update::CheckForUpdates(curVer, overrideUrl, 5000, curHotfixRev);
            if (!freshCheck.ok || !freshCheck.update_available)
            {
                wxTheApp->CallAfter([weakSelf, freshCheck, cancelToken]() {
                    if (auto* dlg = weakSelf.get())
                    {
                        dlg->m_workerActive.store(false, std::memory_order_relaxed);
                        if (!cancelToken || !cancelToken->load(std::memory_order_relaxed))
                            dlg->applyCheckResult(freshCheck);
                    }
                });
                return;
            }
            // A corrected installer can be republished under the same release number.
            if (freshCheck.manifest.sha256 != targetManifest.sha256 ||
                freshCheck.manifest.manifest_signature != targetManifest.manifest_signature)
            {
                targetManifest = freshCheck.manifest;
                wxTheApp->CallAfter([weakSelf, freshCheck, cancelToken]() {
                    LixteenUpdateDialog* dlg = weakSelf.get();
                    if (!dlg || (cancelToken && cancelToken->load(std::memory_order_relaxed)))
                    {
                        return;
                    }
                    dlg->m_checkResult = freshCheck;
                    const auto&       fm = freshCheck.manifest;
                    const std::string fmDisp =
                        fm.hotfix_rev > 0
                            ? ("v" + fm.version + " 热补丁 #" + std::to_string(fm.hotfix_rev))
                            : ("v" + fm.version);
                    dlg->m_statusBadge->SetBadge(
                        wxString::FromUTF8(fmDisp), MacBadgeTone::Accent, true);
                    dlg->m_subtitleLbl->SetLabel(wxString::FromUTF8(
                        "当前版本 v" + dlg->m_options.current_version + " → 最新版 " +
                        fmDisp + " · 安装包 " + FormatMegabytes(fm.size)));
                    std::string noteBody = freshCheck.is_hotfix
                                               ? ("发现更新的热补丁 ViaLeap " + fmDisp)
                                               : ("发现更新的正式版本 ViaLeap " + fmDisp);
                    if (!fm.published_at.empty())
                    {
                        noteBody += " (" + fm.published_at + ")";
                    }
                    noteBody += freshCheck.is_hotfix ? "\n\n热补丁修复内容：\n" : "\n\n更新内容：\n";
                    const std::string& fmNotes =
                        (freshCheck.is_hotfix && !fm.hotfix_notes.empty()) ? fm.hotfix_notes : fm.notes;
                    noteBody += fmNotes.empty() ? "包含界面优化、稳定性提升与问题修复。" : fmNotes;
                    dlg->m_notesCtrl->SetValue(wxString::FromUTF8(noteBody));
                    dlg->m_progressLbl->SetLabel(wxString::FromUTF8(
                        "已自动切换至最新版本 " + fmDisp + "，正在下载 0%..."));
                    dlg->Layout();
                });
            }
        }

        if (cancelToken && cancelToken->load(std::memory_order_relaxed))
        {
            wxTheApp->CallAfter([weakSelf]() {
                if (LixteenUpdateDialog* dlg = weakSelf.get())
                {
                    dlg->m_workerActive.store(false, std::memory_order_relaxed);
                    dlg->m_statusBadge->SetBadge(wxString::FromUTF8("已取消"), MacBadgeTone::Neutral, true);
                    dlg->m_progressLbl->SetLabel(wxString::FromUTF8("更新下载已取消"));
                    dlg->setState(State::UpdateAvailable);
                }
            });
            return;
        }

        wxTheApp->CallAfter([weakSelf, cancelToken, ver = targetManifest.version, rev = targetManifest.hotfix_rev]() {
            LixteenUpdateDialog* dlg = weakSelf.get();
            if (!dlg || (cancelToken && cancelToken->load(std::memory_order_relaxed)))
            {
                return;
            }
            const std::string verDisp =
                rev > 0 ? ("v" + ver + " 热补丁 #" + std::to_string(rev)) : ("v" + ver);
            dlg->m_statusBadge->SetBadge(wxString::FromUTF8("下载中"), MacBadgeTone::Accent, true);
            dlg->m_progressLbl->SetLabel(
                wxString::FromUTF8("正在下载 " + verDisp + " 安装包 0%..."));
        });

        const auto res = lixteen::update::DownloadAndVerifyInstaller(
            targetManifest,
            cacheDir,
            [weakSelf, cancelToken](const lixteen::update::DownloadProgress& prog) {
                wxTheApp->CallAfter([weakSelf, prog, cancelToken]() {
                    LixteenUpdateDialog* dlg = weakSelf.get();
                    if (!dlg || (cancelToken && cancelToken->load(std::memory_order_relaxed)))
                    {
                        return;
                    }
                    dlg->m_progressBar->SetProgress(prog.percent, false);
                    const std::string spdTxt = FormatSpeed(prog.speed_bytes_per_sec);
                    dlg->m_progressLbl->SetLabel(wxString::FromUTF8(
                        "正在多线程并行下载并校验 " + std::to_string(prog.percent) + "% (" +
                        FormatMegabytes(prog.downloaded_bytes) + " / " +
                        FormatMegabytes(prog.total_bytes) + ")" +
                        (spdTxt.empty() ? std::string() : (" · " + spdTxt))));
                });
            },
            cancelToken.get());

        wxTheApp->CallAfter([weakSelf, res, targetManifest]() {
            LixteenUpdateDialog* dlg = weakSelf.get();
            if (!dlg)
            {
                return;
            }
            dlg->m_workerActive.store(false, std::memory_order_relaxed);
            if (!res.ok)
            {
                dlg->showUpdateFailure("下载失败", res.error_message);
                return;
            }

            dlg->m_statusBadge->SetBadge(wxString::FromUTF8("校验通过"), MacBadgeTone::Success, true);
            dlg->m_progressBar->SetProgress(100, false);
            dlg->m_progressLbl->SetLabel(wxString::FromUTF8("SHA-256 校验通过，正在打开安装进度条并准备自动重启..."));
            dlg->setState(State::ReadyToRestart);

            std::string launchErr;
            if (dlg->m_options.on_apply_update_and_restart &&
                dlg->m_options.on_apply_update_and_restart(targetManifest, res.installer_path, &launchErr))
            {
                dlg->EndModal(wxID_OK);
            }
            else
            {
                dlg->showUpdateFailure("启动失败", launchErr.empty() ? "无法启动更新安装程序。" : launchErr);
            }
        });
    });
}

} // namespace lixteen::wb
