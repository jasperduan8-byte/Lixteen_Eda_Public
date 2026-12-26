#include "kicad_wb/ai_settings/ai_settings_internal.h"
#include <cstdlib>

using namespace lixteen::wb::ai_settings_detail;

void LIXTEEN_AI_SETTINGS_DIALOG::refreshDesktopExeStatus()
{
    refreshAgyCliAndDesktopStatus();
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::selectedAgyTierSlug() const
{
    return lixteen::ai::NormalizeAntigravityModelSlug(m_selectedAgyTier);
}

void LIXTEEN_AI_SETTINGS_DIALOG::paintAgyProgressBar(wxPaintEvent&)
{
    if (!m_agyProgressPanel)
    {
        return;
    }
    wxAutoBufferedPaintDC dc(m_agyProgressPanel);
    const wxSize          sz = m_agyProgressPanel->GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    const lixteen::wb::MacThemePalette pal    = lixteen::wb::GetMacPalette(m_darkTheme);
    const wxColour                     cardBg = m_darkTheme ? pal.subBarBg : pal.surfaceBg;
    dc.SetBackground(wxBrush(cardBg));
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
    if (!gc)
    {
        return;
    }

    const double rightReserve = FromDIP(76);
    const double trackW       = std::max(80.0, static_cast<double>(sz.x) - rightReserve);
    const double trackH       = FromDIP(8);
    const double trackY       = (sz.y - trackH) * 0.5;
    const double radius       = trackH * 0.5;

    gc->SetBrush(gc->CreateBrush(wxBrush(pal.inputBg)));
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
    gc->DrawRoundedRectangle(0.5, trackY, trackW - 1.0, trackH, radius);

    const double frac = std::clamp(m_agyProgressFraction, 0.0, 1.0);
    if (frac > 0.0)
    {
        const double   fillW   = std::max(trackH, (trackW - 1.0) * frac);
        const wxColour fillCol = m_agyProgressPaused ? pal.accentAmber : pal.accent;
        gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(0.5, trackY, std::min(trackW - 1.0, fillW), trackH, radius);
    }

    const wxString rightWx = wxString::FromUTF8(m_agyProgressRightText);
    if (!rightWx.IsEmpty())
    {
        wxFont f = GetFont();
        f.SetWeight(wxFONTWEIGHT_BOLD);
        f.SetPointSize(std::clamp(f.GetPointSize() - 1, 8, 10));
        gc->SetFont(f, m_agyProgressPaused ? pal.accentAmber : pal.textPrimary);
        double tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
        gc->GetTextExtent(rightWx, &tw, &th, &td, &te);
        const double tx = std::max(trackW + FromDIP(6), static_cast<double>(sz.x) - tw);
        gc->DrawText(rightWx, tx, (sz.y - th) * 0.5);
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::refreshAgyCliAndDesktopStatus(bool aPreserveStatusText)
{
    const std::string enteredCli  = m_agyCliCtrl ? SafeUtf8(m_agyCliCtrl->GetValue()) : std::string();
    const std::string resolvedCli = lixteen::ai::FindAntigravityCliExePath(enteredCli);
    const bool        cliFound    = !resolvedCli.empty();

    const std::string enteredDesk  = m_desktopExeCtrl ? SafeUtf8(m_desktopExeCtrl->GetValue()) : std::string();
    const std::string resolvedDesk = lixteen::ai::FindAntigravityDesktopExePath(enteredDesk);
    const bool        deskFound    = !resolvedDesk.empty();

    if (m_desktopExeBadge)
    {
        std::string                badgeTxt;
        lixteen::wb::MacBadgeTone  tone = lixteen::wb::MacBadgeTone::Warning;
        if (cliFound && m_agyLoggedIn)
        {
            badgeTxt = "已登录 · 套餐就绪";
            tone     = lixteen::wb::MacBadgeTone::Success;
        }
        else if (cliFound)
        {
            badgeTxt = "已定位 agy CLI";
            tone     = lixteen::wb::MacBadgeTone::Success;
        }
        else if (deskFound)
        {
            badgeTxt = "待安装 agy CLI";
            tone     = lixteen::wb::MacBadgeTone::Warning;
        }
        else
        {
            badgeTxt = "未检测到 CLI";
            tone     = lixteen::wb::MacBadgeTone::Warning;
        }
        m_desktopExeBadge->SetBadge(wxString::FromUTF8(badgeTxt), tone, true);
    }
    if (!cliFound && m_agyLoggedIn)
    {
        m_agyLoggedIn = false;
        m_agyAccountSummary.clear();
    }
    updateAgyLoginButtonUi();
    if (m_topKeyStatusBadge && m_accessMode == AccessMode::Antigravity)
    {
        m_topKeyStatusBadge->SetBadge(
            wxString::FromUTF8(cliFound ? "Antigravity CLI 就绪" : "待安装 agy CLI"),
            cliFound ? lixteen::wb::MacBadgeTone::Accent : lixteen::wb::MacBadgeTone::Warning,
            true);
    }

    if (m_agyDownloading)
    {
        return;
    }

    if (cliFound)
    {
        if (m_installAgyBtn)
        {
            m_installAgyBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
            m_installAgyBtn->SetLabel(wxString::FromUTF8("已安装 Antigravity CLI"));
        }
        if (m_agyProgressPanel && m_agyProgressPanel->IsShown())
        {
            m_agyProgressPanel->Hide();
            if (m_desktopCard) m_desktopCard->Layout();
        }
    }
    else
    {
        std::uint64_t cachedBytes = 0;
        std::uint64_t totalBytes  = 0;
        std::string   cachedVer;
        const bool    hasCache =
            lixteen::ai::QueryAntigravityCliCachedDownload(&cachedBytes, &totalBytes, &cachedVer);
        if (hasCache && totalBytes > 0)
        {
            const double frac   = std::clamp(static_cast<double>(cachedBytes) / totalBytes, 0.0, 1.0);
            const int    pctInt = std::clamp(static_cast<int>(std::floor(frac * 100.0)), 1, 99);
            m_agyProgressFraction  = frac;
            m_agyProgressPaused    = true;
            m_agyProgressRightText = "暂停 " + std::to_string(pctInt) + "%";
            if (m_installAgyBtn)
            {
                m_installAgyBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
                m_installAgyBtn->SetLabel(
                    wxString::FromUTF8("继续下载 Antigravity CLI (" + std::to_string(pctInt) + "%)"));
            }
            if (m_agyProgressPanel)
            {
                const bool needLayout = !m_agyProgressPanel->IsShown();
                m_agyProgressPanel->Show();
                m_agyProgressPanel->Refresh();
                if (needLayout && m_desktopCard) m_desktopCard->Layout();
            }
            if (!aPreserveStatusText && m_desktopLinkStatus)
            {
                const double doneMb  = static_cast<double>(cachedBytes) / (1024.0 * 1024.0);
                const double totalMb = static_cast<double>(totalBytes) / (1024.0 * 1024.0);
                m_desktopLinkStatus->SetLabel(wxString::Format(
                    wxString::FromUTF8("检测到上次已缓存 %.1f / %.1f MB，点击「继续下载」即可断点续传。"),
                    doneMb, totalMb));
            }
        }
        else
        {
            if (m_installAgyBtn)
            {
                m_installAgyBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
                m_installAgyBtn->SetLabel(wxString::FromUTF8("一键安装 Antigravity CLI"));
            }
            if (m_agyProgressPanel && m_agyProgressPanel->IsShown())
            {
                m_agyProgressPanel->Hide();
                if (m_desktopCard) m_desktopCard->Layout();
            }
        }
    }
    if (m_desktopCard)
    {
        m_desktopCard->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onDetectDesktopClicked(wxCommandEvent&)
{
    const std::string found = lixteen::ai::FindAntigravityDesktopExePath();
    if (found.empty())
    {
        if (m_desktopLinkStatus)
        {
#ifdef _WIN32
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                "未自动找到 Antigravity.exe，请点击「浏览...」手动选择桌面端程序。"));
#elif defined(__APPLE__)
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                "未自动找到 Antigravity.app，请点击「浏览...」手动选择桌面端程序。"));
#else
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                "未自动找到 Antigravity 桌面端，请点击「浏览...」手动选择程序。"));
#endif
        }
    }
    else
    {
        if (m_desktopExeCtrl)
        {
            m_desktopExeCtrl->SetValue(wxString::FromUTF8(found));
        }
        if (m_desktopLinkStatus)
        {
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8("已定位桌面端程序。"));
        }
    }
    refreshDesktopExeStatus();
}

void LIXTEEN_AI_SETTINGS_DIALOG::onBrowseDesktopClicked(wxCommandEvent&)
{
#ifdef _WIN32
    wxFileDialog dlg(this, wxString::FromUTF8("选择 Antigravity 桌面端可执行程序"),
                     wxEmptyString, wxS("Antigravity.exe"),
                     wxString::FromUTF8("Antigravity 桌面端 (*.exe)|*.exe|所有文件 (*.*)|*.*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
#elif defined(__APPLE__)
    wxFileDialog dlg(this, wxString::FromUTF8("选择 Antigravity 桌面端程序 (Antigravity.app)"),
                     wxS("/Applications"), wxS("Antigravity.app"),
                     wxString::FromUTF8("应用程序 (*.app)|*.app|所有文件 (*)|*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
#else
    wxFileDialog dlg(this, wxString::FromUTF8("选择 Antigravity 桌面端可执行程序"),
                     wxEmptyString, wxS("antigravity-app"),
                     wxString::FromUTF8("所有文件 (*)|*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
#endif
    if (dlg.ShowModal() == wxID_OK && m_desktopExeCtrl)
    {
        m_desktopExeCtrl->SetValue(dlg.GetPath());
        refreshDesktopExeStatus();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onLaunchDesktopClicked(wxCommandEvent&)
{
    if (!persistSettings(false))
    {
        return;
    }
    if (m_host)
    {
        m_host->SaveAiEndpointConfig(m_config);
        const bool ok = m_host->LaunchAndLinkAntigravityDesktop("", false);
        if (m_desktopLinkStatus)
        {
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                ok ? "已绑定本机 MCP 并唤起 Antigravity 桌面端。"
                   : "未能自动启动 Antigravity 桌面端，请检查桌面端路径。"));
        }
        if (ok)
        {
            m_runImmediately = false;
            invalidateDialogAndCancelWorkers();
            EndModal(wxID_OK);
        }
        return;
    }

    std::string err;
    const bool  ok = lixteen::ai::LaunchOrFocusAntigravityDesktop(
        m_config.antigravity_desktop_exe, {}, &err);
    if (!ok)
    {
        LixteenShowMessageBox(wxString::FromUTF8(err.empty() ? "启动 Antigravity 桌面端失败。" : err),
                     wxString::FromUTF8("Antigravity 桌面端联动"), wxOK | wxICON_WARNING, this);
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onDetectAgyCliClicked(wxCommandEvent&)
{
    if (m_agyActionBusy)
    {
        return;
    }
    const std::string entered = m_agyCliCtrl ? SafeUtf8(m_agyCliCtrl->GetValue()) : std::string();
    const std::string found   = lixteen::ai::FindAntigravityCliExePath(entered);
    if (found.empty())
    {
        if (m_desktopLinkStatus)
        {
#ifdef _WIN32
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                "未检测到 agy.exe，请点击「一键安装 Antigravity CLI」或「浏览...」手动指定。"));
#else
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                "未检测到 agy，请点击「一键安装 Antigravity CLI」或「浏览...」手动指定。"));
#endif
        }
        refreshAgyCliAndDesktopStatus();
        return;
    }
    if (m_agyCliCtrl && SafeUtf8(m_agyCliCtrl->GetValue()) != found)
    {
        m_agyCliCtrl->SetValue(wxString::FromUTF8(found));
    }
    const auto st = lixteen::ai::CheckAntigravityCliAuthStatus(found, 8000);
    applyAgyAuthStatusOnUi(st, true);
}

void LIXTEEN_AI_SETTINGS_DIALOG::updateAgyLoginButtonUi()
{
    if (!m_loginAgyBtn)
    {
        return;
    }
    if (m_agyLoggedIn)
    {
        m_loginAgyBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
        m_loginAgyBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::Green);
        m_loginAgyBtn->SetStatusDot(true, true);
        m_loginAgyBtn->SetIcon(lixteen::wb::MacIconId::None);
        m_loginAgyBtn->SetLabel(wxString::FromUTF8("已登录"));
        m_loginAgyBtn->SetToolTip(wxString::FromUTF8(
            m_agyAccountSummary.empty()
                ? "当前已登录 Antigravity 账号，点击可切换账号或退出登录"
                : ("当前已登录：" + m_agyAccountSummary + "，点击可切换账号或退出登录")));
    }
    else
    {
        m_loginAgyBtn->SetVariant(lixteen::wb::MacButtonVariant::PrimaryAccent);
        m_loginAgyBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::None);
        m_loginAgyBtn->SetStatusDot(false, false);
        m_loginAgyBtn->SetIcon(lixteen::wb::MacIconId::CommandKey);
        m_loginAgyBtn->SetLabel(wxString::FromUTF8("登录 Antigravity 账号"));
        m_loginAgyBtn->SetToolTip(wxString::FromUTF8("启动 Google Antigravity 账号 OAuth 授权登录"));
    }
    m_loginAgyBtn->ApplyTheme(m_darkTheme);
    if (m_desktopCard)
    {
        m_desktopCard->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::startAsyncAgyAuthProbe(bool aForce)
{
    if (m_agyActionBusy || m_agyDownloading || m_agyAuthProbeInFlight)
    {
        return;
    }
    if (!aForce && m_agyAuthProbedOnce)
    {
        return;
    }
    const std::string entered  = m_agyCliCtrl ? SafeUtf8(m_agyCliCtrl->GetValue()) : std::string();
    const std::string resolved = lixteen::ai::FindAntigravityCliExePath(entered);
    if (resolved.empty())
    {
        m_agyLoggedIn = false;
        m_agyAccountSummary.clear();
        updateAgyLoginButtonUi();
        return;
    }
    m_agyAuthProbeInFlight = true;
    m_agyAuthProbedOnce    = true;
    auto aliveTok = m_dialogAlive;
    auto* self    = this;
    std::thread([self, aliveTok, resolved]() {
        const auto st = lixteen::ai::CheckAntigravityCliAuthStatus(resolved, 6000);
        if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
        {
            wxTheApp->CallAfter([self, aliveTok, st]() {
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                {
                    return;
                }
                self->m_agyAuthProbeInFlight = false;
                self->applyAgyAuthStatusOnUi(st, false);
            });
        }
    }).detach();
}

void LIXTEEN_AI_SETTINGS_DIALOG::applyAgyAuthStatusOnUi(
    const lixteen::ai::AntigravityCliAuthStatus& aStatus,
    bool aShowStatusText)
{
    m_agyLoggedIn = aStatus.authenticated;
    if (aStatus.authenticated)
    {
        const bool needTier = !aStatus.tier_label.empty() &&
                              aStatus.account_label.find(aStatus.tier_label) == std::string::npos;
        m_agyAccountSummary = !aStatus.account_label.empty()
                                  ? (aStatus.account_label + (needTier ? (" (" + aStatus.tier_label + ")") : std::string{}))
                                  : (!aStatus.tier_label.empty() ? ("Antigravity (" + aStatus.tier_label + ")") : "Antigravity 账号");
    }
    else
    {
        m_agyAccountSummary.clear();
    }

    if (m_desktopExeBadge)
    {
        m_desktopExeBadge->SetBadge(
            wxString::FromUTF8(aStatus.authenticated ? "已登录 · 套餐就绪" : "CLI 已安装 · 待登录"),
            aStatus.authenticated ? lixteen::wb::MacBadgeTone::Success : lixteen::wb::MacBadgeTone::Warning,
            true);
    }
    updateAgyLoginButtonUi();
    if (m_desktopLinkStatus && (aShowStatusText || aStatus.authenticated))
    {
        const std::string msg =
            aStatus.authenticated
                ? ("已登录账号：" + m_agyAccountSummary + "（点击「已登录」按钮可切换账号）")
                : ("已定位 CLI (" + aStatus.cli_path + ")，请点击「登录 Antigravity 账号」完成授权。");
        m_desktopLinkStatus->SetLabel(wxString::FromUTF8(msg));
    }
    if (m_desktopCard)
    {
        m_desktopCard->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onBrowseAgyCliClicked(wxCommandEvent&)
{
#ifdef _WIN32
    wxFileDialog dlg(this, wxString::FromUTF8("选择 Antigravity CLI 可执行文件"),
                     wxEmptyString, wxS("agy.exe"),
                     wxString::FromUTF8("Antigravity CLI (*.exe;*.cmd)|*.exe;*.cmd|所有文件 (*.*)|*.*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
#else
    wxString initDir;
    if (const char* home = std::getenv("HOME"); home && *home)
    {
        const wxString localBin = wxString::FromUTF8(home) + wxS("/.local/bin");
        if (wxDirExists(localBin))
        {
            initDir = localBin;
        }
    }
    wxFileDialog dlg(this, wxString::FromUTF8("选择 Antigravity CLI 可执行文件 (agy)"),
                     initDir, wxS("agy"),
                     wxString::FromUTF8("所有文件 (*)|*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
#endif
    if (dlg.ShowModal() == wxID_OK && m_agyCliCtrl)
    {
        m_agyCliCtrl->SetValue(dlg.GetPath());
        refreshAgyCliAndDesktopStatus();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onInstallAgyCliClicked(wxCommandEvent&)
{
    if (m_agyDownloading)
    {
        if (m_agyCancelToken)
        {
            m_agyCancelToken->store(true, std::memory_order_relaxed);
        }
        if (m_installAgyBtn)
        {
            m_installAgyBtn->SetLabel(wxString::FromUTF8("正在暂停..."));
            m_installAgyBtn->Enable(false);
        }
        if (m_desktopLinkStatus)
        {
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8("正在暂停并保存已下载分片缓存，请稍候..."));
        }
        return;
    }
    if (m_agyActionBusy)
    {
        return;
    }

    m_agyCancelToken       = std::make_shared<std::atomic<bool>>(false);
    m_agyActionBusy        = true;
    m_agyDownloading       = true;
    m_agyProgressPaused    = false;
    m_agyProgressFraction  = 0.0;
    m_agyProgressRightText = "0.0%";

    if (m_agyProgressPanel)
    {
        m_agyProgressPanel->Show();
        m_agyProgressPanel->Refresh();
        if (m_desktopCard) m_desktopCard->Layout();
    }

    const std::string proxyUrl = lixteen::ai::DetectWindowsSystemHttpProxyUrl();
    if (m_desktopLinkStatus)
    {
        m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
            "正在准备 8 线程断点续传下载 agy CLI" +
            (proxyUrl.empty() ? "" : ("（已自动继承系统代理 " + proxyUrl + "）")) + "..."));
    }
    if (m_installAgyBtn)
    {
        m_installAgyBtn->SetVariant(lixteen::wb::MacButtonVariant::DangerSoft);
        m_installAgyBtn->SetLabel(wxString::FromUTF8("暂停下载"));
        m_installAgyBtn->Enable(true);
    }
    if (m_loginAgyBtn) m_loginAgyBtn->Enable(false);

    struct AgyProgressMailbox
    {
        std::mutex                                  mtx;
        lixteen::ai::AntigravityCliInstallProgress  latest;
        std::atomic<bool>                           uiPending{false};
    };

    auto mailbox   = std::make_shared<AgyProgressMailbox>();
    auto aliveTok  = m_dialogAlive;
    auto cancelTok = m_agyCancelToken;
    auto* self     = this;
    lixteen::ai::AntigravityCliInstallOptions instOpts;

    std::thread([self, aliveTok, cancelTok, mailbox, instOpts]() {
        std::string installedCli;
        std::string installLog;
        std::string installErr;
        const bool  installOk = lixteen::ai::InstallAntigravityCliWithProgress(
            instOpts,
            &installedCli,
            &installLog,
            &installErr,
            cancelTok.get(),
            [self, aliveTok, mailbox](const lixteen::ai::AntigravityCliInstallProgress& aProg) {
                {
                    std::lock_guard<std::mutex> lk(mailbox->mtx);
                    mailbox->latest = aProg;
                }
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire) || !wxTheApp)
                {
                    return;
                }
                if (!mailbox->uiPending.exchange(true, std::memory_order_acq_rel))
                {
                    wxTheApp->CallAfter([self, aliveTok, mailbox]() {
                        mailbox->uiPending.store(false, std::memory_order_release);
                        if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                        {
                            return;
                        }
                        lixteen::ai::AntigravityCliInstallProgress p;
                        {
                            std::lock_guard<std::mutex> lk(mailbox->mtx);
                            p = mailbox->latest;
                        }
                        self->applyAgyInstallProgressOnUi(p);
                    });
                }
            });

        const bool wasCancelled = cancelTok && cancelTok->load(std::memory_order_relaxed);
        if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
        {
            wxTheApp->CallAfter([self, aliveTok, installOk, installedCli = std::move(installedCli),
                                 installErr = std::move(installErr), wasCancelled]() {
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                {
                    return;
                }
                self->finishAgyInstallOnUi(installOk, installedCli, installErr, wasCancelled);
            });
        }
    }).detach();
}

void LIXTEEN_AI_SETTINGS_DIALOG::applyAgyInstallProgressOnUi(
    const lixteen::ai::AntigravityCliInstallProgress& p)
{
    if (!m_agyDownloading)
    {
        return;
    }
    if (p.phase == "verifying" || p.phase == "installing" || p.phase == "done")
    {
        m_agyProgressFraction  = 1.0;
        m_agyProgressRightText = (p.phase == "done") ? "100%" : "校验中";
    }
    else if (p.total_bytes > 0)
    {
        m_agyProgressFraction =
            std::clamp(static_cast<double>(p.downloaded_bytes) / p.total_bytes, 0.0, 1.0);
        char pctBuf[16]{};
        std::snprintf(pctBuf, sizeof(pctBuf), "%.1f%%", m_agyProgressFraction * 100.0);
        m_agyProgressRightText = pctBuf;
    }
    if (m_agyProgressPanel)
    {
        m_agyProgressPanel->Refresh(false);
    }
    if (m_desktopLinkStatus && !p.status_text.empty())
    {
        m_desktopLinkStatus->SetLabel(wxString::FromUTF8(p.status_text));
    }
    if (m_installAgyBtn && p.phase == "verifying")
    {
        m_installAgyBtn->Enable(false);
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::finishAgyInstallOnUi(
    bool               installOk,
    const std::string& installedCli,
    const std::string& installErr,
    bool               wasCancelled)
{
    m_agyDownloading = false;
    m_agyActionBusy  = false;
    if (m_installAgyBtn)
    {
        m_installAgyBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
        m_installAgyBtn->Enable(true);
    }
    if (m_loginAgyBtn) m_loginAgyBtn->Enable(true);

    if (m_pendingCloseAfterCancel)
    {
        if (!m_agyDownloading && !m_codexDownloading)
        {
            m_pendingCloseAfterCancel = false;
            invalidateDialogAndCancelWorkers();
            EndModal(wxID_CANCEL);
        }
        return;
    }

    if (installOk)
    {
        m_agyProgressFraction  = 1.0;
        m_agyProgressRightText = "100%";
        if (m_agyCliCtrl)
        {
            m_agyCliCtrl->SetValue(wxString::FromUTF8(installedCli));
        }
        m_config.antigravity_cli_exe = installedCli;
        if (m_desktopLinkStatus)
        {
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                "Antigravity CLI 安装并校验成功：" + installedCli + "；如尚未登录，请继续点击「登录 Antigravity 账号」。"));
        }
    }
    else if (m_desktopLinkStatus)
    {
        m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
            wasCancelled
                ? (!installErr.empty() ? installErr : "已暂停下载（断点缓存已保存，点击「继续下载」即可续传）。")
                : ("安装未完成：" + (installErr.empty() ? "请检查网络或代理设置后重试" : installErr))));
    }
    refreshAgyCliAndDesktopStatus(true);
}

void LIXTEEN_AI_SETTINGS_DIALOG::onLoginAgyCliClicked(wxCommandEvent&)
{
    if (m_agyActionBusy)
    {
        return;
    }
    const std::string entered  = m_agyCliCtrl ? SafeUtf8(m_agyCliCtrl->GetValue()) : std::string();
    const std::string resolved = lixteen::ai::FindAntigravityCliExePath(entered);
    if (resolved.empty())
    {
        wxCommandEvent dummy;
        onInstallAgyCliClicked(dummy);
        return;
    }

    if (m_agyLoggedIn)
    {
        lixteen::wb::SequoiaActionDialogSpec spec;
        spec.title             = "切换 Google Antigravity 账号";
        spec.message           = "当前已登录：" +
                                 (m_agyAccountSummary.empty() ? std::string("Antigravity 账号") : m_agyAccountSummary) +
                                 "。\n\n点击「切换账号」将清除当前登录态并重新打开浏览器授权；也可选择「仅退出登录」。";
        spec.icon              = lixteen::wb::SequoiaDialogIcon::SwitchAccount;
        spec.primary_label     = "切换账号";
        spec.primary_variant   = lixteen::wb::MacButtonVariant::PrimaryAccent;
        spec.secondary_label   = "仅退出登录";
        spec.secondary_variant = lixteen::wb::MacButtonVariant::DangerSoft;
        spec.cancel_label      = "取消";
        spec.default_to_cancel = true;
        const auto res         = lixteen::wb::ShowSequoiaActionDialog(this, spec);
        if (res.action == lixteen::wb::SequoiaDialogAction::Cancel)
        {
            return;
        }
        if (res.action == lixteen::wb::SequoiaDialogAction::Secondary)
        {
            m_agyActionBusy = true;
            if (m_installAgyBtn) m_installAgyBtn->Enable(false);
            if (m_loginAgyBtn) m_loginAgyBtn->Enable(false);
            if (m_desktopLinkStatus)
            {
                m_desktopLinkStatus->SetLabel(wxString::FromUTF8("正在退出当前 Antigravity 账号..."));
            }
            auto aliveTok = m_dialogAlive;
            auto* self    = this;
            std::thread([self, aliveTok, resolved]() {
                std::string logoutErr;
                const bool  ok = lixteen::ai::LogoutAntigravityCli(resolved, &logoutErr, 15000);
                if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
                {
                    wxTheApp->CallAfter([self, aliveTok, ok, logoutErr = std::move(logoutErr)]() {
                        if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                        {
                            return;
                        }
                        self->m_agyActionBusy = false;
                        if (self->m_installAgyBtn) self->m_installAgyBtn->Enable(true);
                        if (self->m_loginAgyBtn) self->m_loginAgyBtn->Enable(true);
                        if (ok)
                        {
                            self->m_agyLoggedIn = false;
                            self->m_agyAccountSummary.clear();
                            self->updateAgyLoginButtonUi();
                            if (self->m_desktopExeBadge)
                            {
                                self->m_desktopExeBadge->SetBadge(wxString::FromUTF8("CLI 已安装 · 待登录"),
                                                                  lixteen::wb::MacBadgeTone::Warning, true);
                            }
                            if (self->m_desktopLinkStatus)
                            {
                                self->m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                                    "已退出 Antigravity 账号，点击「登录 Antigravity 账号」可重新登录。"));
                            }
                        }
                        else if (self->m_desktopLinkStatus)
                        {
                            self->m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                                logoutErr.empty() ? "退出登录失败，请稍后重试。" : logoutErr));
                        }
                    });
                }
            }).detach();
            return;
        }
        launchAgyInteractiveLoginWorker(true);
        return;
    }

    launchAgyInteractiveLoginWorker(false);
}

void LIXTEEN_AI_SETTINGS_DIALOG::launchAgyInteractiveLoginWorker(bool aLogoutFirst)
{
    const std::string entered  = m_agyCliCtrl ? SafeUtf8(m_agyCliCtrl->GetValue()) : std::string();
    const std::string resolved = lixteen::ai::FindAntigravityCliExePath(entered);
    if (resolved.empty())
    {
        return;
    }

    m_agyActionBusy = true;
    if (m_desktopLinkStatus)
    {
        m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
            aLogoutFirst
                ? "正在清理旧凭证并启动 agy login 切换账号，请在弹出的浏览器中完成授权..."
                : "正在启动 agy login 进行 Google Antigravity 账号授权，请在弹出的终端或浏览器中完成登录..."));
    }
    if (m_installAgyBtn) m_installAgyBtn->Enable(false);
    if (m_loginAgyBtn) m_loginAgyBtn->Enable(false);

    auto aliveTok = m_dialogAlive;
    auto* self    = this;
    std::thread([self, aliveTok, resolved, aLogoutFirst]() {
        if (aLogoutFirst)
        {
            std::string ignoredErr;
            (void)lixteen::ai::LogoutAntigravityCli(resolved, &ignoredErr, 15000);
        }
        std::string loginStatus;
        std::string loginErr;
        const bool  loginOk =
            lixteen::ai::RunAntigravityCliInteractiveLogin(resolved, &loginStatus, &loginErr, 120000);
        if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
        {
            wxTheApp->CallAfter([self, aliveTok, loginOk, loginStatus = std::move(loginStatus),
                                 loginErr = std::move(loginErr)]() {
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                {
                    return;
                }
                self->finishAgyLoginOnUi(loginOk, loginStatus, loginErr);
            });
        }
    }).detach();
}

void LIXTEEN_AI_SETTINGS_DIALOG::finishAgyLoginOnUi(
    bool               loginOk,
    const std::string& loginStatus,
    const std::string& loginErr)
{
    if (m_installAgyBtn) m_installAgyBtn->Enable(true);
    if (m_loginAgyBtn) m_loginAgyBtn->Enable(true);
    m_agyActionBusy = false;

    if (loginOk)
    {
        m_agyLoggedIn       = true;
        m_agyAccountSummary = loginStatus.empty() ? "Antigravity 账号" : loginStatus;
        updateAgyLoginButtonUi();
        if (m_desktopExeBadge)
        {
            m_desktopExeBadge->SetBadge(wxString::FromUTF8("已登录 · 套餐就绪"),
                                        lixteen::wb::MacBadgeTone::Success, true);
        }
        if (m_desktopLinkStatus)
        {
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                "已登录账号：" + m_agyAccountSummary + "（点击「已登录」按钮可切换账号）"));
        }
    }
    else
    {
        m_agyLoggedIn = false;
        m_agyAccountSummary.clear();
        updateAgyLoginButtonUi();
        if (m_desktopLinkStatus)
        {
            m_desktopLinkStatus->SetLabel(wxString::FromUTF8(
                loginErr.empty() ? "登录尚未完成，请完成浏览器授权后点击「探测」确认状态。" : loginErr));
        }
    }
}

std::string LIXTEEN_AI_SETTINGS_DIALOG::selectedCodexTierSlug() const
{
    return lixteen::ai::NormalizeCodexModelSlug(m_selectedCodexTier);
}

void LIXTEEN_AI_SETTINGS_DIALOG::paintCodexProgressBar(wxPaintEvent&)
{
    if (!m_codexProgressPanel)
    {
        return;
    }
    wxAutoBufferedPaintDC dc(m_codexProgressPanel);
    const wxSize          sz = m_codexProgressPanel->GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    const lixteen::wb::MacThemePalette pal    = lixteen::wb::GetMacPalette(m_darkTheme);
    const wxColour                     cardBg = m_darkTheme ? pal.subBarBg : pal.surfaceBg;
    dc.SetBackground(wxBrush(cardBg));
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
    if (!gc)
    {
        return;
    }

    const double rightReserve = FromDIP(76);
    const double trackW       = std::max(80.0, static_cast<double>(sz.x) - rightReserve);
    const double trackH       = FromDIP(8);
    const double trackY       = (sz.y - trackH) * 0.5;
    const double radius       = trackH * 0.5;

    gc->SetBrush(gc->CreateBrush(wxBrush(pal.inputBg)));
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
    gc->DrawRoundedRectangle(0.5, trackY, trackW - 1.0, trackH, radius);

    const double frac = std::clamp(m_codexProgressFraction, 0.0, 1.0);
    if (frac > 0.0)
    {
        const double   fillW   = std::max(trackH, (trackW - 1.0) * frac);
        const wxColour fillCol = m_codexProgressPaused ? pal.accentAmber : pal.accent;
        gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(0.5, trackY, std::min(trackW - 1.0, fillW), trackH, radius);
    }

    const wxString rightWx = wxString::FromUTF8(m_codexProgressRightText);
    if (!rightWx.IsEmpty())
    {
        wxFont f = GetFont();
        f.SetWeight(wxFONTWEIGHT_BOLD);
        f.SetPointSize(std::clamp(f.GetPointSize() - 1, 8, 10));
        gc->SetFont(f, m_codexProgressPaused ? pal.accentAmber : pal.textPrimary);
        double tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
        gc->GetTextExtent(rightWx, &tw, &th, &td, &te);
        const double tx = std::max(trackW + FromDIP(6), static_cast<double>(sz.x) - tw);
        gc->DrawText(rightWx, tx, (sz.y - th) * 0.5);
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::refreshCodexCliStatus(bool aPreserveStatusText)
{
    const std::string enteredCli  = m_codexCliCtrl ? SafeUtf8(m_codexCliCtrl->GetValue()) : std::string();
    const std::string resolvedCli = lixteen::ai::FindCodexCliExePath(enteredCli);
    const bool        cliFound    = !resolvedCli.empty();

    if (m_codexCliBadge)
    {
        const char* badgeTxt = (cliFound && m_codexLoggedIn)
                                   ? "已登录 · 套餐就绪"
                                   : (cliFound ? "已定位 codex CLI" : "未检测到 CLI");
        m_codexCliBadge->SetBadge(
            wxString::FromUTF8(badgeTxt),
            cliFound ? lixteen::wb::MacBadgeTone::Success : lixteen::wb::MacBadgeTone::Warning,
            true);
    }
    if (!cliFound && m_codexLoggedIn)
    {
        m_codexLoggedIn = false;
        m_codexAccountSummary.clear();
    }
    updateCodexLoginButtonUi();
    if (m_topKeyStatusBadge && m_accessMode == AccessMode::Codex)
    {
        m_topKeyStatusBadge->SetBadge(
            wxString::FromUTF8(cliFound ? "Codex CLI 就绪" : "待安装 codex CLI"),
            cliFound ? lixteen::wb::MacBadgeTone::Accent : lixteen::wb::MacBadgeTone::Warning,
            true);
    }

    if (m_codexDownloading)
    {
        return;
    }

    if (cliFound)
    {
        if (m_installCodexBtn)
        {
            m_installCodexBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
            m_installCodexBtn->SetLabel(wxString::FromUTF8("已安装 Codex CLI"));
        }
        if (m_codexProgressPanel && m_codexProgressPanel->IsShown())
        {
            m_codexProgressPanel->Hide();
            if (m_codexCard) m_codexCard->Layout();
        }
    }
    else
    {
        std::uint64_t cachedBytes = 0;
        std::uint64_t totalBytes  = 0;
        std::string   cachedVer;
        const bool    hasCache =
            lixteen::ai::QueryCodexCliCachedDownload(&cachedBytes, &totalBytes, &cachedVer);
        if (hasCache && totalBytes > 0)
        {
            const double frac   = std::clamp(static_cast<double>(cachedBytes) / totalBytes, 0.0, 1.0);
            const int    pctInt = std::clamp(static_cast<int>(std::floor(frac * 100.0)), 1, 99);
            m_codexProgressFraction  = frac;
            m_codexProgressPaused    = true;
            m_codexProgressRightText = "暂停 " + std::to_string(pctInt) + "%";
            if (m_installCodexBtn)
            {
                m_installCodexBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
                m_installCodexBtn->SetLabel(
                    wxString::FromUTF8("继续下载 Codex CLI (" + std::to_string(pctInt) + "%)"));
            }
            if (m_codexProgressPanel)
            {
                const bool needLayout = !m_codexProgressPanel->IsShown();
                m_codexProgressPanel->Show();
                m_codexProgressPanel->Refresh();
                if (needLayout && m_codexCard) m_codexCard->Layout();
            }
            if (!aPreserveStatusText && m_codexStatusLbl)
            {
                const double doneMb  = static_cast<double>(cachedBytes) / (1024.0 * 1024.0);
                const double totalMb = static_cast<double>(totalBytes) / (1024.0 * 1024.0);
                m_codexStatusLbl->SetLabel(wxString::Format(
                    wxString::FromUTF8("检测到上次已缓存 %.1f / %.1f MB，点击「继续下载」即可断点续传。"),
                    doneMb, totalMb));
            }
        }
        else
        {
            if (m_installCodexBtn)
            {
                m_installCodexBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
                m_installCodexBtn->SetLabel(wxString::FromUTF8("一键安装 Codex CLI"));
            }
            if (m_codexProgressPanel && m_codexProgressPanel->IsShown())
            {
                m_codexProgressPanel->Hide();
                if (m_codexCard) m_codexCard->Layout();
            }
        }
    }
    if (m_codexCard)
    {
        m_codexCard->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onDetectCodexCliClicked(wxCommandEvent&)
{
    if (m_codexActionBusy)
    {
        return;
    }
    const std::string entered = m_codexCliCtrl ? SafeUtf8(m_codexCliCtrl->GetValue()) : std::string();
    const std::string found   = lixteen::ai::FindCodexCliExePath(entered);
    if (found.empty())
    {
        if (m_codexStatusLbl)
        {
#ifdef _WIN32
            m_codexStatusLbl->SetLabel(wxString::FromUTF8(
                "未检测到 codex.exe / codex.cmd，请点击「一键安装 Codex CLI」或「浏览...」手动指定。"));
#else
            m_codexStatusLbl->SetLabel(wxString::FromUTF8(
                "未检测到 codex，请安装 Codex CLI 或点击「浏览...」手动指定。"));
#endif
        }
        refreshCodexCliStatus();
        return;
    }
    if (m_codexCliCtrl && SafeUtf8(m_codexCliCtrl->GetValue()) != found)
    {
        m_codexCliCtrl->SetValue(wxString::FromUTF8(found));
    }
    const auto st = lixteen::ai::CheckCodexCliAuthStatus(found, 8000);
    applyCodexAuthStatusOnUi(st, true);
}

void LIXTEEN_AI_SETTINGS_DIALOG::updateCodexLoginButtonUi()
{
    if (!m_loginCodexBtn)
    {
        return;
    }
    if (m_codexLoggedIn)
    {
        m_loginCodexBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
        m_loginCodexBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::Green);
        m_loginCodexBtn->SetStatusDot(true, true);
        m_loginCodexBtn->SetIcon(lixteen::wb::MacIconId::None);
        m_loginCodexBtn->SetLabel(wxString::FromUTF8("已登录"));
        m_loginCodexBtn->SetToolTip(wxString::FromUTF8(
            m_codexAccountSummary.empty()
                ? "当前已登录 Codex 账号，点击可切换账号或退出登录"
                : ("当前已登录：" + m_codexAccountSummary + "，点击可切换账号或退出登录")));
    }
    else
    {
        m_loginCodexBtn->SetVariant(lixteen::wb::MacButtonVariant::PrimaryAccent);
        m_loginCodexBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::None);
        m_loginCodexBtn->SetStatusDot(false, false);
        m_loginCodexBtn->SetIcon(lixteen::wb::MacIconId::CommandKey);
        m_loginCodexBtn->SetLabel(wxString::FromUTF8("登录 Codex 账号"));
        m_loginCodexBtn->SetToolTip(wxString::FromUTF8("启动 OpenAI ChatGPT / Codex 账号 OAuth 授权登录"));
    }
    m_loginCodexBtn->ApplyTheme(m_darkTheme);
    if (m_codexCard)
    {
        m_codexCard->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::startAsyncCodexAuthProbe(bool aForce)
{
    if (m_codexActionBusy || m_codexDownloading || m_codexAuthProbeInFlight)
    {
        return;
    }
    if (!aForce && m_codexAuthProbedOnce)
    {
        return;
    }
    const std::string entered  = m_codexCliCtrl ? SafeUtf8(m_codexCliCtrl->GetValue()) : std::string();
    const std::string resolved = lixteen::ai::FindCodexCliExePath(entered);
    if (resolved.empty())
    {
        m_codexLoggedIn = false;
        m_codexAccountSummary.clear();
        updateCodexLoginButtonUi();
        return;
    }
    m_codexAuthProbeInFlight = true;
    m_codexAuthProbedOnce    = true;
    auto aliveTok = m_dialogAlive;
    auto* self    = this;
    std::thread([self, aliveTok, resolved]() {
        const auto st = lixteen::ai::CheckCodexCliAuthStatus(resolved, 6000);
        if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
        {
            wxTheApp->CallAfter([self, aliveTok, st]() {
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                {
                    return;
                }
                self->m_codexAuthProbeInFlight = false;
                self->applyCodexAuthStatusOnUi(st, false);
            });
        }
    }).detach();
}

void LIXTEEN_AI_SETTINGS_DIALOG::applyCodexAuthStatusOnUi(
    const lixteen::ai::CodexCliAuthStatus& aStatus,
    bool aShowStatusText)
{
    m_codexLoggedIn = aStatus.authenticated;
    if (aStatus.authenticated)
    {
        const bool needTier = !aStatus.tier_label.empty() &&
                              aStatus.account_label.find(aStatus.tier_label) == std::string::npos;
        m_codexAccountSummary = !aStatus.account_label.empty()
                                    ? (aStatus.account_label + (needTier ? (" (" + aStatus.tier_label + ")") : std::string{}))
                                    : (!aStatus.tier_label.empty() ? ("ChatGPT (" + aStatus.tier_label + ")") : "ChatGPT 账号");
    }
    else
    {
        m_codexAccountSummary.clear();
    }

    if (m_codexCliBadge)
    {
        m_codexCliBadge->SetBadge(
            wxString::FromUTF8(aStatus.authenticated ? "已登录 · 套餐就绪" : "CLI 已安装 · 待登录"),
            aStatus.authenticated ? lixteen::wb::MacBadgeTone::Success : lixteen::wb::MacBadgeTone::Warning,
            true);
    }
    updateCodexLoginButtonUi();
    if (m_codexStatusLbl && (aShowStatusText || aStatus.authenticated))
    {
        const std::string msg =
            aStatus.authenticated
                ? ("已登录账号：" + m_codexAccountSummary + "（点击「已登录」按钮可切换账号）")
                : ("已定位 CLI (" + aStatus.cli_path + ")，请点击「登录 Codex 账号」完成 ChatGPT 订阅授权。");
        m_codexStatusLbl->SetLabel(wxString::FromUTF8(msg));
    }
    if (m_codexCard)
    {
        m_codexCard->Layout();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onBrowseCodexCliClicked(wxCommandEvent&)
{
#ifdef _WIN32
    wxFileDialog dlg(this, wxString::FromUTF8("选择 OpenAI Codex CLI 可执行文件"),
                     wxEmptyString, wxS("codex.exe"),
                     wxString::FromUTF8("Codex CLI (*.exe;*.cmd)|*.exe;*.cmd|所有文件 (*.*)|*.*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
#else
    wxString initDir;
    if (wxDirExists(wxS("/opt/homebrew/bin")))
    {
        initDir = wxS("/opt/homebrew/bin");
    }
    else if (const char* home = std::getenv("HOME"); home && *home)
    {
        const wxString localBin = wxString::FromUTF8(home) + wxS("/.local/bin");
        if (wxDirExists(localBin))
        {
            initDir = localBin;
        }
    }
    wxFileDialog dlg(this, wxString::FromUTF8("选择 OpenAI Codex CLI 可执行文件 (codex)"),
                     initDir, wxS("codex"),
                     wxString::FromUTF8("所有文件 (*)|*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
#endif
    if (dlg.ShowModal() == wxID_OK && m_codexCliCtrl)
    {
        m_codexCliCtrl->SetValue(dlg.GetPath());
        refreshCodexCliStatus();
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::onInstallCodexCliClicked(wxCommandEvent&)
{
    if (m_codexDownloading)
    {
        if (m_codexCancelToken)
        {
            m_codexCancelToken->store(true, std::memory_order_relaxed);
        }
        if (m_installCodexBtn)
        {
            m_installCodexBtn->SetLabel(wxString::FromUTF8("正在暂停..."));
            m_installCodexBtn->Enable(false);
        }
        if (m_codexStatusLbl)
        {
            m_codexStatusLbl->SetLabel(wxString::FromUTF8("正在暂停并保存已下载分片缓存，请稍候..."));
        }
        return;
    }
    if (m_codexActionBusy)
    {
        return;
    }

    m_codexCancelToken       = std::make_shared<std::atomic<bool>>(false);
    m_codexActionBusy        = true;
    m_codexDownloading       = true;
    m_codexProgressPaused    = false;
    m_codexProgressFraction  = 0.0;
    m_codexProgressRightText = "0.0%";

    if (m_codexProgressPanel)
    {
        m_codexProgressPanel->Show();
        m_codexProgressPanel->Refresh();
        if (m_codexCard) m_codexCard->Layout();
    }

    const std::string proxyUrl = lixteen::ai::DetectWindowsSystemHttpProxyUrl();
    if (m_codexStatusLbl)
    {
        m_codexStatusLbl->SetLabel(wxString::FromUTF8(
            "正在准备 8 线程断点续传下载 Codex CLI" +
            (proxyUrl.empty() ? "" : ("（已自动继承系统代理 " + proxyUrl + "）")) + "..."));
    }
    if (m_installCodexBtn)
    {
        m_installCodexBtn->SetVariant(lixteen::wb::MacButtonVariant::DangerSoft);
        m_installCodexBtn->SetLabel(wxString::FromUTF8("暂停下载"));
        m_installCodexBtn->Enable(true);
    }
    if (m_loginCodexBtn) m_loginCodexBtn->Enable(false);

    struct CodexProgressMailbox
    {
        std::mutex                             mtx;
        lixteen::ai::CodexCliInstallProgress   latest;
        std::atomic<bool>                      uiPending{false};
    };

    auto mailbox   = std::make_shared<CodexProgressMailbox>();
    auto aliveTok  = m_dialogAlive;
    auto cancelTok = m_codexCancelToken;
    auto* self     = this;
    lixteen::ai::CodexCliInstallOptions instOpts;

    std::thread([self, aliveTok, cancelTok, mailbox, instOpts]() {
        std::string installedCli;
        std::string installLog;
        std::string installErr;
        const bool  installOk = lixteen::ai::InstallCodexCliWithProgress(
            instOpts,
            &installedCli,
            &installLog,
            &installErr,
            cancelTok.get(),
            [self, aliveTok, mailbox](const lixteen::ai::CodexCliInstallProgress& aProg) {
                {
                    std::lock_guard<std::mutex> lk(mailbox->mtx);
                    mailbox->latest = aProg;
                }
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire) || !wxTheApp)
                {
                    return;
                }
                if (!mailbox->uiPending.exchange(true, std::memory_order_acq_rel))
                {
                    wxTheApp->CallAfter([self, aliveTok, mailbox]() {
                        mailbox->uiPending.store(false, std::memory_order_release);
                        if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                        {
                            return;
                        }
                        lixteen::ai::CodexCliInstallProgress p;
                        {
                            std::lock_guard<std::mutex> lk(mailbox->mtx);
                            p = mailbox->latest;
                        }
                        self->applyCodexInstallProgressOnUi(p);
                    });
                }
            });

        const bool wasCancelled = cancelTok && cancelTok->load(std::memory_order_relaxed);
        if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
        {
            wxTheApp->CallAfter([self, aliveTok, installOk, installedCli = std::move(installedCli),
                                 installErr = std::move(installErr), wasCancelled]() {
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                {
                    return;
                }
                self->finishCodexInstallOnUi(installOk, installedCli, installErr, wasCancelled);
            });
        }
    }).detach();
}

void LIXTEEN_AI_SETTINGS_DIALOG::applyCodexInstallProgressOnUi(
    const lixteen::ai::CodexCliInstallProgress& p)
{
    if (!m_codexDownloading)
    {
        return;
    }
    if (p.phase == "verifying" || p.phase == "installing" || p.phase == "done")
    {
        m_codexProgressFraction  = 1.0;
        m_codexProgressRightText = (p.phase == "done") ? "100%" : "校验中";
    }
    else if (p.total_bytes > 0)
    {
        m_codexProgressFraction =
            std::clamp(static_cast<double>(p.downloaded_bytes) / p.total_bytes, 0.0, 1.0);
        char pctBuf[16]{};
        std::snprintf(pctBuf, sizeof(pctBuf), "%.1f%%", m_codexProgressFraction * 100.0);
        m_codexProgressRightText = pctBuf;
    }
    if (m_codexProgressPanel)
    {
        m_codexProgressPanel->Refresh(false);
    }
    if (m_codexStatusLbl && !p.status_text.empty())
    {
        m_codexStatusLbl->SetLabel(wxString::FromUTF8(p.status_text));
    }
    if (m_installCodexBtn && p.phase == "verifying")
    {
        m_installCodexBtn->Enable(false);
    }
}

void LIXTEEN_AI_SETTINGS_DIALOG::finishCodexInstallOnUi(
    bool               installOk,
    const std::string& installedCli,
    const std::string& installErr,
    bool               wasCancelled)
{
    m_codexDownloading = false;
    m_codexActionBusy  = false;
    if (m_installCodexBtn)
    {
        m_installCodexBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
        m_installCodexBtn->Enable(true);
    }
    if (m_loginCodexBtn) m_loginCodexBtn->Enable(true);

    if (m_pendingCloseAfterCancel)
    {
        if (!m_agyDownloading && !m_codexDownloading)
        {
            m_pendingCloseAfterCancel = false;
            invalidateDialogAndCancelWorkers();
            EndModal(wxID_CANCEL);
        }
        return;
    }

    if (installOk)
    {
        m_codexProgressFraction  = 1.0;
        m_codexProgressRightText = "100%";
        if (m_codexCliCtrl)
        {
            m_codexCliCtrl->SetValue(wxString::FromUTF8(installedCli));
        }
        m_config.codex_cli_exe = installedCli;
        if (m_codexStatusLbl)
        {
            m_codexStatusLbl->SetLabel(wxString::FromUTF8(
                "OpenAI Codex CLI 安装并校验成功：" + installedCli + "；如尚未登录，请继续点击「登录 Codex 账号」。"));
        }
    }
    else if (m_codexStatusLbl)
    {
        m_codexStatusLbl->SetLabel(wxString::FromUTF8(
            wasCancelled
                ? (!installErr.empty() ? installErr : "已暂停下载（断点缓存已保存，点击「继续下载」即可续传）。")
                : ("安装未完成：" + (installErr.empty() ? "请检查网络或代理设置后重试" : installErr))));
    }
    refreshCodexCliStatus(true);
}

void LIXTEEN_AI_SETTINGS_DIALOG::onLoginCodexCliClicked(wxCommandEvent&)
{
    if (m_codexActionBusy)
    {
        return;
    }
    const std::string entered  = m_codexCliCtrl ? SafeUtf8(m_codexCliCtrl->GetValue()) : std::string();
    const std::string resolved = lixteen::ai::FindCodexCliExePath(entered);
    if (resolved.empty())
    {
        wxCommandEvent dummy;
        onInstallCodexCliClicked(dummy);
        return;
    }

    if (m_codexLoggedIn)
    {
        lixteen::wb::SequoiaActionDialogSpec spec;
        spec.title             = "切换 OpenAI Codex 账号";
        spec.message           = "当前已登录：" +
                                 (m_codexAccountSummary.empty() ? std::string("ChatGPT / Codex 账号") : m_codexAccountSummary) +
                                 "。\n\n点击「切换账号」将清除当前登录态并重新打开浏览器授权；也可选择「仅退出登录」。";
        spec.icon              = lixteen::wb::SequoiaDialogIcon::SwitchAccount;
        spec.primary_label     = "切换账号";
        spec.primary_variant   = lixteen::wb::MacButtonVariant::PrimaryAccent;
        spec.secondary_label   = "仅退出登录";
        spec.secondary_variant = lixteen::wb::MacButtonVariant::DangerSoft;
        spec.cancel_label      = "取消";
        spec.default_to_cancel = true;
        const auto res         = lixteen::wb::ShowSequoiaActionDialog(this, spec);
        if (res.action == lixteen::wb::SequoiaDialogAction::Cancel)
        {
            return;
        }
        if (res.action == lixteen::wb::SequoiaDialogAction::Secondary)
        {
            m_codexActionBusy = true;
            if (m_installCodexBtn) m_installCodexBtn->Enable(false);
            if (m_loginCodexBtn) m_loginCodexBtn->Enable(false);
            if (m_codexStatusLbl)
            {
                m_codexStatusLbl->SetLabel(wxString::FromUTF8("正在退出当前 Codex 账号..."));
            }
            auto aliveTok = m_dialogAlive;
            auto* self    = this;
            std::thread([self, aliveTok, resolved]() {
                std::string logoutErr;
                const bool  ok = lixteen::ai::LogoutCodexCli(resolved, &logoutErr, 15000);
                if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
                {
                    wxTheApp->CallAfter([self, aliveTok, ok, logoutErr = std::move(logoutErr)]() {
                        if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                        {
                            return;
                        }
                        self->m_codexActionBusy = false;
                        if (self->m_installCodexBtn) self->m_installCodexBtn->Enable(true);
                        if (self->m_loginCodexBtn) self->m_loginCodexBtn->Enable(true);
                        if (ok)
                        {
                            self->m_codexLoggedIn = false;
                            self->m_codexAccountSummary.clear();
                            self->updateCodexLoginButtonUi();
                            if (self->m_codexCliBadge)
                            {
                                self->m_codexCliBadge->SetBadge(wxString::FromUTF8("CLI 已安装 · 待登录"),
                                                                lixteen::wb::MacBadgeTone::Warning, true);
                            }
                            if (self->m_codexStatusLbl)
                            {
                                self->m_codexStatusLbl->SetLabel(wxString::FromUTF8(
                                    "已退出 Codex 账号，点击「登录 Codex 账号」可重新登录。"));
                            }
                        }
                        else if (self->m_codexStatusLbl)
                        {
                            self->m_codexStatusLbl->SetLabel(wxString::FromUTF8(
                                logoutErr.empty() ? "退出登录失败，请稍后重试。" : logoutErr));
                        }
                    });
                }
            }).detach();
            return;
        }
        launchCodexInteractiveLoginWorker(true);
        return;
    }

    launchCodexInteractiveLoginWorker(false);
}

void LIXTEEN_AI_SETTINGS_DIALOG::launchCodexInteractiveLoginWorker(bool aLogoutFirst)
{
    const std::string entered  = m_codexCliCtrl ? SafeUtf8(m_codexCliCtrl->GetValue()) : std::string();
    const std::string resolved = lixteen::ai::FindCodexCliExePath(entered);
    if (resolved.empty())
    {
        return;
    }

    m_codexActionBusy = true;
    if (m_codexStatusLbl)
    {
        m_codexStatusLbl->SetLabel(wxString::FromUTF8(
            aLogoutFirst
                ? "正在清理旧凭证并启动 codex login 切换账号，请在弹出的浏览器中完成授权..."
                : "正在启动 codex login 进行 OpenAI ChatGPT / Codex 账号授权，请在弹出的终端或浏览器中完成登录..."));
    }
    if (m_installCodexBtn) m_installCodexBtn->Enable(false);
    if (m_loginCodexBtn) m_loginCodexBtn->Enable(false);

    auto aliveTok = m_dialogAlive;
    auto* self    = this;
    std::thread([self, aliveTok, resolved, aLogoutFirst]() {
        if (aLogoutFirst)
        {
            std::string ignoredErr;
            (void)lixteen::ai::LogoutCodexCli(resolved, &ignoredErr, 15000);
        }
        std::string loginStatus;
        std::string loginErr;
        const bool  loginOk =
            lixteen::ai::RunCodexCliInteractiveLogin(resolved, &loginStatus, &loginErr, 180000);
        if (aliveTok && aliveTok->load(std::memory_order_acquire) && wxTheApp)
        {
            wxTheApp->CallAfter([self, aliveTok, loginOk, loginStatus = std::move(loginStatus),
                                 loginErr = std::move(loginErr)]() {
                if (!aliveTok || !aliveTok->load(std::memory_order_acquire))
                {
                    return;
                }
                self->finishCodexLoginOnUi(loginOk, loginStatus, loginErr);
            });
        }
    }).detach();
}

void LIXTEEN_AI_SETTINGS_DIALOG::finishCodexLoginOnUi(
    bool               loginOk,
    const std::string& loginStatus,
    const std::string& loginErr)
{
    if (m_installCodexBtn) m_installCodexBtn->Enable(true);
    if (m_loginCodexBtn) m_loginCodexBtn->Enable(true);
    m_codexActionBusy = false;

    if (loginOk)
    {
        m_codexLoggedIn       = true;
        m_codexAccountSummary = loginStatus.empty() ? "ChatGPT 账号" : loginStatus;
        updateCodexLoginButtonUi();
        if (m_codexCliBadge)
        {
            m_codexCliBadge->SetBadge(wxString::FromUTF8("已登录 · 套餐就绪"),
                                      lixteen::wb::MacBadgeTone::Success, true);
        }
        if (m_codexStatusLbl)
        {
            m_codexStatusLbl->SetLabel(wxString::FromUTF8(
                "已登录账号：" + m_codexAccountSummary + "（点击「已登录」按钮可切换账号）"));
        }
        // Re-sync Codex models & effort segments in case login refreshed models_cache.json
        syncAgyAndRoutingUi();
    }
    else
    {
        m_codexLoggedIn = false;
        m_codexAccountSummary.clear();
        updateCodexLoginButtonUi();
        if (m_codexStatusLbl)
        {
            m_codexStatusLbl->SetLabel(wxString::FromUTF8(
                loginErr.empty() ? "登录尚未完成，请完成浏览器授权后点击「探测」确认状态。" : loginErr));
        }
    }
}

