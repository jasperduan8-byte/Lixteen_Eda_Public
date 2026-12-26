#include "kicad_wb/cloud/lixteen_cloud_account_panel.h"

#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_settings_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/str.h"

#include <confirm.h>
#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <lixteen_ui_fonts.h>
#include <wx/dcbuffer.h>
#include <lixteen_theme_bridge.h>
#include <wx/display.h>
#include <wx/scrolwin.h>
#include <wx/eventfilter.h>
#include <wx/filedlg.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/weakref.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#elif defined(__WXOSX__)
#include "kicad_wb/lixteen_macos_embed.h"
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>

namespace lixteen::wb
{
namespace
{

using namespace lixteen::cloud;
wxDEFINE_EVENT(EVT_ACCOUNT_CONTENT_RESIZED, wxCommandEvent);

/// macOS Sequoia System Settings 28x28 rounded-square tinted icon tile (used in Apple Account list rows).
class AppleRowIconBadge : public wxControl
{
public:
    AppleRowIconBadge(wxWindow* aParent, MacIconId aIcon, const wxColour& aBg)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_icon(aIcon)
        , m_bg(aBg)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        const wxSize sz(FromDIP(28), FromDIP(28));
        SetMinSize(sz);
        SetMaxSize(sz);
        Bind(wxEVT_PAINT, &AppleRowIconBadge::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

protected:
    wxSize DoGetBestSize() const override { return wxSize(FromDIP(28), FromDIP(28)); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        const wxColour        pbg = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
        dc.SetBackground(wxBrush(pbg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(gc->CreateBrush(wxBrush(m_bg)));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(7));

        const double ico = FromDIP(15);
        DrawMacVectorIcon(*gc, m_icon, (sz.x - ico) * 0.5, (sz.y - ico) * 0.5, ico,
                          wxColour(255, 255, 255), 1.65);
    }

    MacIconId m_icon = MacIconId::UserAccount;
    wxColour  m_bg;
};

wxPanel* MakeSubRow(wxWindow* aParent, const wxColour& aBg, wxBoxSizer*& aOutRow)
{
    auto* p = new wxPanel(aParent, wxID_ANY);
    p->SetBackgroundColour(aBg);
    aOutRow = new wxBoxSizer(wxHORIZONTAL);
    p->SetSizer(aOutRow);
    return p;
}

LixteenPasswordBox* MakePasswordInput(wxWindow* aParent, const wxString& aHint, int aMinWidthDip = 180)
{
    return new LixteenPasswordBox(aParent, aHint, aMinWidthDip);
}

MacCardPanel* CreateSectionCard(wxWindow*       aParent,
                                wxBoxSizer*     aParentBody,
                                const wxString& aTitle,
                                wxBoxSizer*&    aOutContent,
                                wxWindow*       aRightAccessory = nullptr,
                                int             aPadDip         = 14)
{
    const MacThemePalette pal  = GetMacPalette(LixteenGetActiveThemeMode());
    auto*                 card = new MacCardPanel(aParent, 12);
    card->SetCardColours(pal.cardBg, pal.hairline);

    auto* wrap = new wxBoxSizer(wxVERTICAL);
    if (!aTitle.IsEmpty() || aRightAccessory)
    {
        auto* hdr  = new wxBoxSizer(wxHORIZONTAL);
        auto* tLbl = new wxStaticText(card, wxID_ANY, aTitle);
        LixteenSetWindowFontRole(tLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
        tLbl->SetForegroundColour(pal.textSecondary);
        hdr->Add(tLbl, 1, wxALIGN_CENTER_VERTICAL);
        if (aRightAccessory)
        {
            hdr->Add(aRightAccessory, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, aParent->FromDIP(8));
        }
        wrap->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, aParent->FromDIP(aPadDip));
        wrap->AddSpacer(aParent->FromDIP(8));

        auto* sep = new wxPanel(card, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        sep->SetBackgroundColour(pal.hairline);
        wrap->Add(sep, 0, wxEXPAND | wxLEFT | wxRIGHT, aParent->FromDIP(aPadDip));
    }

    aOutContent = new wxBoxSizer(wxVERTICAL);
    wrap->Add(aOutContent, 0, wxEXPAND | wxALL, aParent->FromDIP(aPadDip));
    card->SetSizer(wrap);

    aParentBody->Add(card, 0, wxEXPAND | wxBOTTOM, aParent->FromDIP(12));
    return card;
}

void AddToggleRow(wxWindow*       aCard,
                  wxBoxSizer*     aCardSz,
                  const wxString& aTitle,
                  const wxString& aDesc,
                  wxWindow*       aCtrl,
                  bool            aTopDivider = true)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    if (aTopDivider)
    {
        auto* div = new wxPanel(aCard, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        div->SetBackgroundColour(pal.hairline);
        aCardSz->Add(div, 0, wxEXPAND | wxTOP | wxBOTTOM, aCard->FromDIP(8));
    }
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* col = new wxBoxSizer(wxVERTICAL);
    auto* t   = new wxStaticText(aCard, wxID_ANY, aTitle);
    LixteenSetWindowFontRole(t, LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD);
    t->SetForegroundColour(pal.textPrimary);
    col->Add(t, 0, wxEXPAND);
    if (!aDesc.IsEmpty())
    {
        auto* d = new wxStaticText(aCard, wxID_ANY, aDesc);
        d->SetName(wxS("LixteenMacMuted"));
        LixteenSetWindowFontRole(d, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        d->SetForegroundColour(pal.textSecondary);
        d->Wrap(aCard->FromDIP(420));
        col->Add(d, 0, wxEXPAND | wxTOP, aCard->FromDIP(4));
    }
    row->Add(col, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, aCard->FromDIP(12));
    if (aCtrl)
    {
        row->Add(aCtrl, 0, wxALIGN_CENTER_VERTICAL);
    }
    aCardSz->Add(row, 0, wxEXPAND);
}

void AddAppleListRow(wxWindow*       aCard,
                     wxBoxSizer*     aCardSz,
                     MacIconId       aIcon,
                     const wxColour& aBadgeBg,
                     const wxString& aTitle,
                     const wxString& aSubtitle,
                     wxSizer*        aRightActions,
                     bool            aTopDivider = true)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    if (aTopDivider)
    {
        auto* div = new wxPanel(aCard, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        div->SetBackgroundColour(pal.hairline);
        aCardSz->Add(div, 0, wxEXPAND | wxTOP | wxBOTTOM, aCard->FromDIP(9));
    }
    auto* row   = new wxBoxSizer(wxHORIZONTAL);
    auto* badge = new AppleRowIconBadge(aCard, aIcon, aBadgeBg);
    row->Add(badge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, aCard->FromDIP(11));

    auto* col = new wxBoxSizer(wxVERTICAL);
    auto* t   = new wxStaticText(aCard, wxID_ANY, aTitle);
    LixteenSetWindowFontRole(t, LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD);
    t->SetForegroundColour(pal.textPrimary);
    col->Add(t, 0, wxEXPAND);
    if (!aSubtitle.IsEmpty())
    {
        auto* d = new wxStaticText(aCard, wxID_ANY, aSubtitle);
        d->SetName(wxS("LixteenMacMuted"));
        LixteenSetWindowFontRole(d, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        d->SetForegroundColour(pal.textSecondary);
        col->Add(d, 0, wxEXPAND | wxTOP, aCard->FromDIP(3));
    }
    row->Add(col, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, aCard->FromDIP(10));
    if (aRightActions)
    {
        row->Add(aRightActions, 0, wxALIGN_CENTER_VERTICAL);
    }
    aCardSz->Add(row, 0, wxEXPAND);
}

std::string SafeWxToUtf8(const wxString& aStr)
{
    const wxScopedCharBuffer buf = aStr.ToUTF8();
    return buf ? std::string(buf.data(), buf.length()) : std::string();
}

struct ScopedBoolFlag
{
    bool* ptr  = nullptr;
    bool  prev = false;
    explicit ScopedBoolFlag(bool* aPtr) : ptr(aPtr)
    {
        if (ptr)
        {
            prev = *ptr;
            *ptr = true;
        }
    }
    ~ScopedBoolFlag()
    {
        if (ptr) *ptr = prev;
    }
};

/// Process-local in-memory non-secret draft for guest login/register/OTP flows.
/// Never written to disk and never stores plaintext passwords; cleared immediately
/// once sign-in succeeds or the user signs out.
struct GuestAuthDraftState
{
    bool                                  valid = false;
    int                                   mode  = 0;
    std::string                           origin;
    std::string                           reg_name;
    std::string                           email;
    std::string                           otp;
    std::string                           two_factor_cookie;
    std::chrono::steady_clock::time_point otp_cooldown_until{};
};

GuestAuthDraftState& GetGuestAuthDraft()
{
    static GuestAuthDraftState s_draft;
    return s_draft;
}

}  // namespace

LixteenCloudAccountPanel::LixteenCloudAccountPanel(wxWindow*               aParent,
                                                   LIXTEEN_WORKBENCH_HOST* aHost,
                                                   ToastCallback           aOnToast,
                                                   bool                    aCompactPopover,
                                                   std::function<void()>   aOnOpenFullSettings,
                                                   std::function<void()>   aOnRequestClose,
                                                   bool*                   aSuppressBlurFlag,
                                                   std::function<void()>   aOnAccountStateChanged,
                                                   std::function<void()>   aOnCloudPulled)
    : wxScrolledWindow(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER)
    , m_host(aHost)
    , m_onToast(std::move(aOnToast))
    , m_compactPopover(aCompactPopover)
    , m_onOpenFullSettings(std::move(aOnOpenFullSettings))
    , m_onRequestClose(std::move(aOnRequestClose))
    , m_suppressBlurFlag(aSuppressBlurFlag)
    , m_onAccountStateChanged(std::move(aOnAccountStateChanged))
    , m_onCloudPulled(std::move(aOnCloudPulled))
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    SetBackgroundColour(m_compactPopover ? pal.chromeBg : pal.surfaceBg);
    SetForegroundColour(pal.textPrimary);
    SetScrollRate(0, FromDIP(16));

    m_cooldownTimer = new wxTimer(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&)
    {
        if (m_otpCooldownSec > 0) --m_otpCooldownSec;
        const wxString txt = (m_otpCooldownSec > 0)
                                 ? wxString::Format(wxString::FromUTF8("重发 (%ds)"), m_otpCooldownSec)
                                 : wxString::FromUTF8("发送验证码");
        if (m_sendOtpBtn)
        {
            m_sendOtpBtn->SetLabel(txt);
            m_sendOtpBtn->Enable(!m_busy && m_otpCooldownSec == 0);
        }
        if (m_sendChgOtpBtn)
        {
            m_sendChgOtpBtn->SetLabel(txt);
            m_sendChgOtpBtn->Enable(!m_busy && m_otpCooldownSec == 0);
        }
        if (m_otpCooldownSec <= 0 && m_cooldownTimer)
        {
            m_cooldownTimer->Stop();
        }
    });

    buildUi();
    RefreshFromHost();
    restoreGuestDraftIfNeeded();
}

LixteenCloudAccountPanel::~LixteenCloudAccountPanel()
{
    saveGuestDraft();
    if (m_alive) m_alive->store(false);
    if (m_cooldownTimer) m_cooldownTimer->Stop();
    joinRpcThread();
}

bool LixteenCloudAccountPanel::ShouldDismissOnBlur() const
{
    // Unauthenticated login / OTP / register / forgot / 2FA screen MUST NEVER close
    // on blur or Esc — only clicking the explicit '×' button or completing sign-in closes it.
    if (!m_host || !m_host->IsCloudAccountSignedIn())
        return false;
    if (m_busy)
        return false;
    if (m_chgPwdPanel && m_chgPwdPanel->IsShown())
        return false;
    if (m_profileEditorPanel && m_profileEditorPanel->IsShown())
        return false;
    if (m_serverRowPanel && m_serverRowPanel->IsShown())
        return false;
    return true;
}

void LixteenCloudAccountPanel::saveGuestDraft() const
{
    if (m_host && m_host->IsCloudAccountSignedIn())
        return;

    GuestAuthDraftState& d = GetGuestAuthDraft();
    d.origin               = m_originInput ? SafeWxToUtf8(m_originInput->GetValue()) : "";
    d.reg_name             = m_regNameInput ? SafeWxToUtf8(m_regNameInput->GetValue()) : "";
    d.email                = m_emailInput ? SafeWxToUtf8(m_emailInput->GetValue()) : "";
    d.otp                  = m_otpInput ? SafeWxToUtf8(m_otpInput->GetValue()) : "";
    d.two_factor_cookie    = m_twoFactorCookie;
    d.mode                 = static_cast<int>(m_guestMode);
    if (m_otpCooldownSec > 0)
    {
        d.otp_cooldown_until =
            std::chrono::steady_clock::now() + std::chrono::seconds(m_otpCooldownSec);
    }
    else
    {
        d.otp_cooldown_until = {};
    }
    d.valid = !d.reg_name.empty() || !d.email.empty() || !d.otp.empty() ||
              !d.two_factor_cookie.empty() || d.mode != 0 || m_otpCooldownSec > 0;
}

void LixteenCloudAccountPanel::restoreGuestDraftIfNeeded()
{
    if (m_host && m_host->IsCloudAccountSignedIn())
        return;

    const GuestAuthDraftState& d = GetGuestAuthDraft();
    if (!d.valid)
        return;

    if (m_originInput && !d.origin.empty())
        m_originInput->ChangeValue(wxString::FromUTF8(d.origin));
    if (m_regNameInput && !d.reg_name.empty())
        m_regNameInput->ChangeValue(wxString::FromUTF8(d.reg_name));
    if (m_emailInput && !d.email.empty())
        m_emailInput->ChangeValue(wxString::FromUTF8(d.email));
    if (m_otpInput && !d.otp.empty())
        m_otpInput->ChangeValue(wxString::FromUTF8(d.otp));
    m_twoFactorCookie = d.two_factor_cookie;

    const int clampedMode = std::clamp(d.mode, 0, static_cast<int>(GuestMode::TwoFactor));
    m_guestMode           = static_cast<GuestMode>(clampedMode);
    if (m_guestModeSeg && clampedMode >= 0 && clampedMode <= 3)
    {
        m_guestModeSeg->SetSelectedIndex(clampedMode);
    }

    if (d.otp_cooldown_until != std::chrono::steady_clock::time_point{})
    {
        const auto now = std::chrono::steady_clock::now();
        if (d.otp_cooldown_until > now)
        {
            const auto rem = std::chrono::duration_cast<std::chrono::seconds>(
                                 d.otp_cooldown_until - now)
                                 .count();
            if (rem > 0)
            {
                startOtpCooldown(static_cast<int>(rem));
            }
        }
    }

    updateGuestFormVisibility();
}

void LixteenCloudAccountPanel::clearGuestDraft()
{
    GetGuestAuthDraft() = GuestAuthDraftState{};
}

void LixteenCloudAccountPanel::joinRpcThread()
{
    if (m_rpcThread.joinable())
    {
        if (m_rpcThread.get_id() == std::this_thread::get_id())
            m_rpcThread.detach();
        else
            m_rpcThread.join();
    }
}

void LixteenCloudAccountPanel::notifyAccountChanged()
{
    if (m_onAccountStateChanged)
    {
        m_onAccountStateChanged();
    }
}

void LixteenCloudAccountPanel::relayoutCards()
{
    for (wxWindow* w : std::initializer_list<wxWindow*>{
             m_appleHeroPanel, m_guestPanel, m_guestCard, m_accountListCard, m_signedInPanel,
             m_profileEditorPanel, m_chgPwdPanel, m_serverRowPanel, m_e2eePanel, m_signOutCard})
    {
        if (w)
        {
            w->InvalidateBestSize();
            w->Layout();
        }
    }
    InvalidateBestSize();
    Layout();
    FitInside();
    Refresh(false);
    if (m_compactPopover)
    {
        wxCommandEvent resized(EVT_ACCOUNT_CONTENT_RESIZED);
        GetEventHandler()->ProcessEvent(resized);
    }
}

void LixteenCloudAccountPanel::buildGuestFormInto(wxWindow*   aParent,
                                                  wxBoxSizer* aTargetSizer,
                                                  int         aLabelW,
                                                  int         aInputMin)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    m_guestPanel = new wxPanel(aParent, wxID_ANY);
    m_guestPanel->SetBackgroundColour(pal.cardBg);
    auto* gSz = new wxBoxSizer(wxVERTICAL);

    // Both the flyout and the settings page use the same themed sign-in header.
    auto* identity = new wxPanel(m_guestPanel, wxID_ANY);
    identity->SetName(wxS("LixteenSkipTheme"));
    identity->SetMinSize(FromDIP(wxSize(-1, LixteenScaleUiDip(48))));
    identity->SetBackgroundStyle(wxBG_STYLE_PAINT);
    identity->Bind(wxEVT_PAINT, [identity](wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(identity);
        const auto& colors = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(identity->GetParent()->GetBackgroundColour()));
        dc.Clear();
        const auto size = identity->GetClientSize();
        const int mark = identity->FromDIP(32);
        dc.DrawBitmap(RenderLixteenBrandBitmap(mark), 0, (size.y - mark) / 2, true);
        dc.SetFont(LixteenScaleFontForMemoryDC(
            identity, dc, LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_BOLD)));
        dc.SetTextForeground(colors.textPrimary);
        const auto title = wxString::FromUTF8("ViaLeap  跃迁");
        const auto extent = dc.GetTextExtent(title);
        dc.DrawText(title, mark + identity->FromDIP(9), (size.y - extent.y) / 2);
        const int left = mark + extent.x + identity->FromDIP(26);
        const int right = size.x - identity->FromDIP(12);
        if (right - left > identity->FromDIP(40))
        {
            const int mid = size.y / 2;
            dc.SetPen(wxPen(colors.hairline, identity->FromDIP(1)));
            dc.DrawLine(left, mid, right - identity->FromDIP(28), mid);
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.SetBrush(wxBrush(colors.dark ? wxColour(255, 218, 38) : wxColour(240, 187, 0)));
            dc.DrawCircle(right - identity->FromDIP(28), mid, identity->FromDIP(5));
        }
    });
    gSz->Add(identity, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    m_guestModeSeg = new MacSegmentedControl(
        m_guestPanel, wxID_ANY,
        {{MacIconId::None, wxString::FromUTF8("密码登录"), wxEmptyString},
         {MacIconId::None, wxString::FromUTF8("验证码登录"), wxEmptyString},
         {MacIconId::None, wxString::FromUTF8("注册账号"), wxEmptyString},
         {MacIconId::None, wxString::FromUTF8("忘记密码"), wxEmptyString}});
    m_guestModeSeg->SetSegmentMetricsDip(m_compactPopover ? LixteenScaleUiDip(84) : 92, 28);
    m_guestModeSeg->SetAccentHighlight(true);
    m_guestModeSeg->SetOnChanged([this](int aIdx)
    {
        m_guestMode = static_cast<GuestMode>(std::clamp(aIdx, 0, 3));
        m_twoFactorCookie.clear();
        if (m_pwdInput) m_pwdInput->SetRevealed(false);
        if (m_confirmPwdInput) m_confirmPwdInput->SetRevealed(false);
        setInlineNotice("", false);
        updateGuestFormVisibility();
    });
    gSz->Add(m_guestModeSeg, 0, wxBOTTOM, FromDIP(12));

    // Sub-mode banner (Register Email Verify / 2FA)
    wxBoxSizer* subRowSz = nullptr;
    m_subModeBar         = MakeSubRow(m_guestPanel, pal.cardBg, subRowSz);
    m_subModeTitle       = new wxStaticText(m_subModeBar, wxID_ANY, wxEmptyString);
    m_subModeTitle->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.6));
    m_subModeTitle->SetForegroundColour(pal.accent);
    auto* backBtn = new MacToolbarButton(m_subModeBar, wxID_ANY, wxString::FromUTF8("返回登录"),
                                         MacIconId::None, MacButtonVariant::Capsule);
    backBtn->SetUseParentBg(true);
    backBtn->SetMinHeightDip(24);
    backBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        m_guestMode = GuestMode::LoginPassword;
        m_guestModeSeg->SetSelectedIndex(0);
        m_twoFactorCookie.clear();
        setInlineNotice("", false);
        updateGuestFormVisibility();
    });
    subRowSz->Add(m_subModeTitle, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    subRowSz->Add(backBtn, 0, wxALIGN_CENTER_VERTICAL);
    gSz->Add(m_subModeBar, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    m_subModeBar->Hide();

    // Optional Nickname row (shown on Register mode)
    wxBoxSizer* rnSz = nullptr;
    m_regNameRow     = MakeSubRow(m_guestPanel, pal.cardBg, rnSz);
    auto* rnLbl      = new wxStaticText(m_regNameRow, wxID_ANY, wxString::FromUTF8("昵称(可选)"));
    rnLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
    rnLbl->SetForegroundColour(pal.textPrimary);
    rnLbl->SetMinSize(wxSize(aLabelW, -1));
    m_regNameInput = MakeSequoiaTextInput(m_regNameRow, wxEmptyString,
                                          wxString::FromUTF8("显示昵称（最多 24 字，可随时修改）"), aInputMin);
    m_regNameInput->SetMaxLength(static_cast<unsigned long>(kCloudProfileNameMaxLength));
    rnSz->Add(rnLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    rnSz->Add(m_regNameInput, 1, wxALIGN_CENTER_VERTICAL);
    gSz->Add(m_regNameRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    m_regNameRow->Hide();

    // Email row
    wxBoxSizer* emailSz = nullptr;
    m_emailRow          = MakeSubRow(m_guestPanel, pal.cardBg, emailSz);
    auto* emailLbl      = new wxStaticText(m_emailRow, wxID_ANY, wxString::FromUTF8("邮箱地址"));
    emailLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
    emailLbl->SetForegroundColour(pal.textPrimary);
    emailLbl->SetMinSize(wxSize(aLabelW, -1));
    m_emailInput = MakeSequoiaTextInput(m_emailRow, wxEmptyString, wxString::FromUTF8("name@example.com"), aInputMin);
    emailSz->Add(emailLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    emailSz->Add(m_emailInput, 1, wxALIGN_CENTER_VERTICAL);
    gSz->Add(m_emailRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Password row
    wxBoxSizer* pwdSz = nullptr;
    m_pwdRow          = MakeSubRow(m_guestPanel, pal.cardBg, pwdSz);
    m_pwdLabel        = new wxStaticText(m_pwdRow, wxID_ANY, wxString::FromUTF8("登录密码"));
    m_pwdLabel->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
    m_pwdLabel->SetForegroundColour(pal.textPrimary);
    m_pwdLabel->SetMinSize(wxSize(aLabelW, -1));
    m_pwdInput = MakePasswordInput(m_pwdRow, wxString::FromUTF8("输入登录密码"), aInputMin);
    pwdSz->Add(m_pwdLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    pwdSz->Add(m_pwdInput, 1, wxALIGN_CENTER_VERTICAL);
    gSz->Add(m_pwdRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Confirm password row
    wxBoxSizer* cpwdSz = nullptr;
    m_confirmPwdRow    = MakeSubRow(m_guestPanel, pal.cardBg, cpwdSz);
    auto* cpwdLbl      = new wxStaticText(m_confirmPwdRow, wxID_ANY, wxString::FromUTF8("确认密码"));
    cpwdLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
    cpwdLbl->SetForegroundColour(pal.textPrimary);
    cpwdLbl->SetMinSize(wxSize(aLabelW, -1));
    m_confirmPwdInput = MakePasswordInput(m_confirmPwdRow, wxString::FromUTF8("再次输入密码"), aInputMin);
    cpwdSz->Add(cpwdLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    cpwdSz->Add(m_confirmPwdInput, 1, wxALIGN_CENTER_VERTICAL);
    gSz->Add(m_confirmPwdRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // OTP row
    wxBoxSizer* otpSz = nullptr;
    m_otpRow          = MakeSubRow(m_guestPanel, pal.cardBg, otpSz);
    m_otpLabel        = new wxStaticText(m_otpRow, wxID_ANY, wxString::FromUTF8("验证码"));
    m_otpLabel->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
    m_otpLabel->SetForegroundColour(pal.textPrimary);
    m_otpLabel->SetMinSize(wxSize(aLabelW, -1));
    m_otpInput   = MakeSequoiaTextInput(m_otpRow, wxEmptyString, wxString::FromUTF8("6 位数字"), 96);
    m_sendOtpBtn = new MacToolbarButton(m_otpRow, wxID_ANY, wxString::FromUTF8("发送验证码"),
                                        MacIconId::None, MacButtonVariant::Capsule);
    m_sendOtpBtn->SetUseParentBg(true);
    m_sendOtpBtn->SetMinHeightDip(28);
    m_sendOtpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSendOtpClicked(); });
    otpSz->Add(m_otpLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    otpSz->Add(m_otpInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    otpSz->Add(m_sendOtpBtn, 0, wxALIGN_CENTER_VERTICAL);
    gSz->Add(m_otpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Submit row
    auto* subActRow = new wxBoxSizer(wxHORIZONTAL);
    if (!m_compactPopover)
    {
        auto* srvToggleGuest = new MacToolbarButton(m_guestPanel, wxID_ANY, wxString::FromUTF8("服务器地址"),
                                                    MacIconId::None, MacButtonVariant::Capsule);
        srvToggleGuest->SetUseParentBg(true);
        srvToggleGuest->SetMinHeightDip(28);
        srvToggleGuest->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (m_serverRowPanel)
            {
                m_serverRowPanel->Show(!m_serverRowPanel->IsShown());
                relayoutCards();
            }
        });
        subActRow->Add(srvToggleGuest, 0, wxALIGN_CENTER_VERTICAL);
        subActRow->AddStretchSpacer(1);
    }
    else
    {
        if (m_onOpenFullSettings)
        {
            auto* openSetBtn = new MacToolbarButton(m_guestPanel, wxID_ANY, wxString::FromUTF8("账号设置..."),
                                                    MacIconId::SettingsGear, MacButtonVariant::Capsule);
            openSetBtn->SetUseParentBg(true);
            openSetBtn->SetMinHeightDip(28);
            openSetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
            {
                if (m_onOpenFullSettings) m_onOpenFullSettings();
            });
            subActRow->Add(openSetBtn, 0, wxALIGN_CENTER_VERTICAL);
        }
        subActRow->AddStretchSpacer(1);
    }
    m_authSubmitBtn = new MacToolbarButton(
        m_guestPanel, wxID_ANY, wxString::FromUTF8("登录 ViaLeap 账号"),
        MacIconId::UserAccount, MacButtonVariant::PrimaryAccent);
    m_authSubmitBtn->SetUseParentBg(true);
    m_authSubmitBtn->SetMinHeightDip(30);
    m_authSubmitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onPrimaryAuthSubmit(); });
    subActRow->Add(m_authSubmitBtn, 0, wxALIGN_CENTER_VERTICAL);
    gSz->Add(subActRow, 0, wxEXPAND | wxTOP, FromDIP(4));

    m_guestPanel->SetSizer(gSz);
    aTargetSizer->Add(m_guestPanel, 0, wxEXPAND);
}

void LixteenCloudAccountPanel::buildProfileEditorInto(wxWindow*   aParent,
                                                      wxBoxSizer* aTargetSizer,
                                                      int         aInputMin)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    m_profileEditorPanel      = new wxPanel(aParent, wxID_ANY);
    m_profileEditorPanel->SetBackgroundColour(pal.subBarBg);
    auto* peSz = new wxBoxSizer(wxVERTICAL);

    auto* pePreviewRow   = new wxBoxSizer(wxHORIZONTAL);
    m_draftAvatarPreview = new LixteenCloudAvatarWidget(m_profileEditorPanel, 44);
    m_draftAvatarPreview->SetOnClick([this]() { onPickAvatarPhotoClicked(); });

    m_uploadAvatarBtn = new MacToolbarButton(m_profileEditorPanel, wxID_ANY, wxString::FromUTF8("上传头像图片"),
                                             MacIconId::AdGraphicImage, MacButtonVariant::Capsule);
    m_uploadAvatarBtn->SetUseParentBg(true);
    m_uploadAvatarBtn->SetMinHeightDip(26);
    m_uploadAvatarBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onPickAvatarPhotoClicked(); });

    m_resetAvatarBtn = new MacToolbarButton(m_profileEditorPanel, wxID_ANY, wxString::FromUTF8("恢复默认"),
                                            MacIconId::None, MacButtonVariant::Capsule);
    m_resetAvatarBtn->SetUseParentBg(true);
    m_resetAvatarBtn->SetMinHeightDip(26);
    m_resetAvatarBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        m_profileAvatarDraft.clear();
        updateProfileDraftPreview();
    });

    pePreviewRow->Add(m_draftAvatarPreview, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    pePreviewRow->Add(m_uploadAvatarBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    pePreviewRow->Add(m_resetAvatarBtn, 0, wxALIGN_CENTER_VERTICAL);
    peSz->Add(pePreviewRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    auto* presetHint = new wxStaticText(
        m_profileEditorPanel, wxID_ANY,
        wxString::FromUTF8("精选渐变色标（与 Lixteen Browser / Lixteen Web 头像实时互通）："));
    presetHint->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.6));
    presetHint->SetForegroundColour(pal.textSecondary);
    peSz->Add(presetHint, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    m_presetPicker = new LixteenAvatarPresetPicker(m_profileEditorPanel);
    m_presetPicker->SetOnSelected([this](const std::string& aPresetId)
    {
        m_profileAvatarDraft = aPresetId;
        updateProfileDraftPreview();
    });
    peSz->Add(m_presetPicker, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    m_profileNameInput = MakeSequoiaTextInput(
        m_profileEditorPanel, wxEmptyString,
        wxString::FromUTF8("输入云端自定义昵称（最多 24 字，与浏览器同步）"), aInputMin);
    m_profileNameInput->SetMaxLength(static_cast<unsigned long>(kCloudProfileNameMaxLength));
    m_profileNameInput->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updateProfileDraftPreview(); });
    peSz->Add(m_profileNameInput, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    auto* peActRow   = new wxBoxSizer(wxHORIZONTAL);
    m_saveProfileBtn = new MacToolbarButton(m_profileEditorPanel, wxID_ANY, wxString::FromUTF8("保存并同步头像与昵称"),
                                            MacIconId::Save, MacButtonVariant::PrimaryAccent);
    m_saveProfileBtn->SetUseParentBg(true);
    m_saveProfileBtn->SetMinHeightDip(28);
    m_saveProfileBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSaveProfileClicked(); });

    auto* cancelProfBtn = new MacToolbarButton(m_profileEditorPanel, wxID_ANY, wxString::FromUTF8("取消"),
                                               MacIconId::None, MacButtonVariant::Capsule);
    cancelProfBtn->SetUseParentBg(true);
    cancelProfBtn->SetMinHeightDip(28);
    cancelProfBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        m_profileEditorPanel->Hide();
        if (m_editProfileBtn)
        {
            m_editProfileBtn->SetLabel(wxString::FromUTF8(m_compactPopover ? "改资料" : "编辑资料 ›"));
        }
        relayoutCards();
    });
    peActRow->Add(m_saveProfileBtn, 0, wxRIGHT, FromDIP(8));
    peActRow->Add(cancelProfBtn, 0);
    peSz->Add(peActRow, 0, wxEXPAND | wxALL, FromDIP(10));

    m_profileEditorPanel->SetSizer(peSz);
    aTargetSizer->Add(m_profileEditorPanel, 0, wxEXPAND | wxTOP, FromDIP(10));
    m_profileEditorPanel->Hide();
}

void LixteenCloudAccountPanel::buildChangePasswordInto(wxWindow* aParent, wxBoxSizer* aTargetSizer)
{
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    m_chgPwdPanel             = new wxPanel(aParent, wxID_ANY);
    m_chgPwdPanel->SetBackgroundColour(pal.subBarBg);
    auto* cpSz = new wxBoxSizer(wxVERTICAL);

    auto* cpTopRow  = new wxBoxSizer(wxHORIZONTAL);
    auto* cpBackBtn = new MacToolbarButton(m_chgPwdPanel, wxID_ANY, wxString::FromUTF8("← 收起改密"),
                                           MacIconId::None, MacButtonVariant::Capsule);
    cpBackBtn->SetUseParentBg(true);
    cpBackBtn->SetMinHeightDip(24);
    cpBackBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_curPwdInput) m_curPwdInput->SetRevealed(false);
        if (m_newPwdInput) m_newPwdInput->SetRevealed(false);
        if (m_newPwdConfirm) m_newPwdConfirm->SetRevealed(false);
        m_chgPwdPanel->Hide();
        relayoutCards();
    });
    cpTopRow->Add(cpBackBtn, 0, wxALIGN_CENTER_VERTICAL);
    cpSz->Add(cpTopRow, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    m_chgPwdMethodSeg = new MacSegmentedControl(
        m_chgPwdPanel, wxID_ANY,
        {{MacIconId::None, wxString::FromUTF8("邮箱验证码验证"), wxEmptyString},
         {MacIconId::None, wxString::FromUTF8("当前密码验证"), wxEmptyString}});
    m_chgPwdMethodSeg->SetSegmentMetricsDip(m_compactPopover ? 132 : 128, 26);
    m_chgPwdMethodSeg->SetAccentHighlight(true);
    m_chgPwdMethodSeg->SetOnChanged([this](int aIdx)
    {
        const bool byOtp = (aIdx == 0);
        if (m_chgOtpRow) m_chgOtpRow->Show(byOtp);
        if (m_curPwdRow) m_curPwdRow->Show(!byOtp);
        relayoutCards();
    });
    cpSz->Add(m_chgPwdMethodSeg, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10));

    wxBoxSizer* chgOtpSz = nullptr;
    m_chgOtpRow          = MakeSubRow(m_chgPwdPanel, pal.subBarBg, chgOtpSz);
    m_chgOtpInput        = MakeSequoiaTextInput(m_chgOtpRow, wxEmptyString, wxString::FromUTF8("6 位改密验证码"), 110);
    m_sendChgOtpBtn      = new MacToolbarButton(m_chgOtpRow, wxID_ANY, wxString::FromUTF8("发送验证码"),
                                                MacIconId::None, MacButtonVariant::Capsule);
    m_sendChgOtpBtn->SetUseParentBg(true);
    m_sendChgOtpBtn->SetMinHeightDip(28);
    m_sendChgOtpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSendChangePwdOtpClicked(); });
    chgOtpSz->Add(m_chgOtpInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    chgOtpSz->Add(m_sendChgOtpBtn, 0, wxALIGN_CENTER_VERTICAL);
    cpSz->Add(m_chgOtpRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

    wxBoxSizer* curPwdSz = nullptr;
    m_curPwdRow          = MakeSubRow(m_chgPwdPanel, pal.subBarBg, curPwdSz);
    m_curPwdInput        = MakePasswordInput(m_curPwdRow, wxString::FromUTF8("输入当前密码"), 180);
    curPwdSz->Add(m_curPwdInput, 1, wxALIGN_CENTER_VERTICAL);
    cpSz->Add(m_curPwdRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    m_curPwdRow->Hide();

    m_newPwdInput   = MakePasswordInput(m_chgPwdPanel, wxString::FromUTF8("新密码（至少 6 位，含大小写英文字母）"), 160);
    m_newPwdConfirm = MakePasswordInput(m_chgPwdPanel, wxString::FromUTF8("确认新密码"), 160);
    cpSz->Add(m_newPwdInput, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    cpSz->Add(m_newPwdConfirm, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

    auto* cpSubmitRow = new wxBoxSizer(wxHORIZONTAL);
    cpSubmitRow->AddStretchSpacer(1);
    m_applyChgPwdBtn = new MacToolbarButton(m_chgPwdPanel, wxID_ANY, wxString::FromUTF8("保存新密码"),
                                            MacIconId::Save, MacButtonVariant::PrimaryAccent);
    m_applyChgPwdBtn->SetUseParentBg(true);
    m_applyChgPwdBtn->SetMinHeightDip(28);
    m_applyChgPwdBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onApplyChangePasswordClicked(); });
    cpSubmitRow->Add(m_applyChgPwdBtn, 0, wxALIGN_CENTER_VERTICAL);
    cpSz->Add(cpSubmitRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    m_chgPwdPanel->SetSizer(cpSz);
    aTargetSizer->Add(m_chgPwdPanel, 0, wxEXPAND | wxTOP, FromDIP(10));
    m_chgPwdPanel->Hide();
}

void LixteenCloudAccountPanel::buildUi()
{
    const MacThemePalette pal      = GetMacPalette(LixteenGetActiveThemeMode());
    const int             labelW   = FromDIP(LixteenScaleUiDip(m_compactPopover ? 90 : 96));
    const int             inputMin = m_compactPopover ? 150 : 240;
    m_bodySizer                    = new wxBoxSizer(wxVERTICAL);

    if (!m_compactPopover)
    {
        // =====================================================================
        // FULL SETTINGS MODE: macOS Sequoia System Settings -> Apple Account UI
        // =====================================================================
        m_appleHeroPanel = new wxPanel(this, wxID_ANY);
        m_appleHeroPanel->SetBackgroundColour(pal.surfaceBg);
        auto* heroSz = new wxBoxSizer(wxVERTICAL);

        m_heroAvatar = new LixteenCloudAvatarWidget(m_appleHeroPanel, 74);
        m_heroAvatar->SetShowEditOverlay(true);
        m_heroAvatar->SetToolTip(wxString::FromUTF8("点击更换头像与显示昵称（与 Lixteen Browser 同步）"));
        m_heroAvatar->SetOnClick([this]()
        {
            if (m_host && m_host->IsCloudAccountSignedIn())
            {
                onToggleProfileEditorClicked();
            }
        });
        heroSz->Add(m_heroAvatar, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP | wxBOTTOM, FromDIP(6));

        m_heroNameLbl = new wxStaticText(m_appleHeroPanel, wxID_ANY, wxString::FromUTF8("ViaLeap 账号"),
                                         wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
        m_heroNameLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 4.0));
        m_heroNameLbl->SetForegroundColour(pal.textPrimary);
        heroSz->Add(m_heroNameLbl, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, FromDIP(4));

        m_heroEmailLbl = new wxStaticText(
            m_appleHeroPanel, wxID_ANY,
            wxString::FromUTF8("登录以与 Lixteen Browser 同步头像、昵称、设置与全域快捷键"),
            wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
        m_heroEmailLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.8));
        m_heroEmailLbl->SetForegroundColour(pal.textSecondary);
        heroSz->Add(m_heroEmailLbl, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, FromDIP(3));

        m_heroBadgeStrip = new wxPanel(m_appleHeroPanel, wxID_ANY);
        m_heroBadgeStrip->SetBackgroundColour(pal.surfaceBg);
        auto* stripRow  = new wxBoxSizer(wxHORIZONTAL);
        m_verifiedBadge = new MacStatusBadge(m_heroBadgeStrip, wxString::FromUTF8("已验证"), MacBadgeTone::Success, false);
        m_twoFaBadge    = new MacStatusBadge(m_heroBadgeStrip, wxString::FromUTF8("2FA 保护"), MacBadgeTone::Accent, false);
        auto* syncTag   = new MacStatusBadge(m_heroBadgeStrip, wxString::FromUTF8("与 Lixteen Browser 头像同步"),
                                             MacBadgeTone::Accent, false);
        stripRow->Add(m_verifiedBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        stripRow->Add(m_twoFaBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        stripRow->Add(syncTag, 0, wxALIGN_CENTER_VERTICAL);
        m_heroBadgeStrip->SetSizer(stripRow);
        heroSz->Add(m_heroBadgeStrip, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, FromDIP(8));

        m_appleHeroPanel->SetSizer(heroSz);
        m_bodySizer->Add(m_appleHeroPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(14));

        // --- Full Mode Signed-Out Card (Auth Form) ---
        wxBoxSizer* guestCardSz = nullptr;
        m_accountBadge = new MacStatusBadge(this, wxString::FromUTF8("未登录"), MacBadgeTone::Neutral, true);
        m_guestCard    = CreateSectionCard(
            this, m_bodySizer, wxString::FromUTF8("登录或注册 ViaLeap 账号（与 Lixteen Browser 共用）"),
            guestCardSz, m_accountBadge, 14);
        m_accountBadge->Reparent(m_guestCard);
        buildGuestFormInto(m_guestCard, guestCardSz, labelW, inputMin);

        // --- Full Mode Signed-In Apple Grouped Inset List Card ---
        wxBoxSizer* listCardSz = nullptr;
        m_accountListCard      = CreateSectionCard(this, m_bodySizer, wxEmptyString, listCardSz, nullptr, 14);
        m_signedInPanel        = m_accountListCard;

        // Row 1: 个人信息（头像与昵称）
        auto* r1Acts = new wxBoxSizer(wxHORIZONTAL);
        m_editProfileBtn = new MacToolbarButton(m_accountListCard, wxID_ANY, wxString::FromUTF8("编辑资料 ›"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        m_editProfileBtn->SetUseParentBg(true);
        m_editProfileBtn->SetMinHeightDip(26);
        m_editProfileBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onToggleProfileEditorClicked(); });
        r1Acts->Add(m_editProfileBtn, 0, wxALIGN_CENTER_VERTICAL);
        AddAppleListRow(m_accountListCard, listCardSz,
                        MacIconId::UserAccount, wxColour(0, 122, 255),
                        wxString::FromUTF8("个人信息"),
                        wxString::FromUTF8("头像、8 套渐变色标与云端昵称 · 与 Lixteen Browser / Web 双向同步"),
                        r1Acts, false);
        buildProfileEditorInto(m_accountListCard, listCardSz, inputMin);

        // Row 2: 登录与安全性（刷新资料 / 修改密码）
        auto* r2Acts = new wxBoxSizer(wxHORIZONTAL);
        m_verifySessBtn = new MacToolbarButton(m_accountListCard, wxID_ANY, wxString::FromUTF8("刷新头像资料"),
                                               MacIconId::Refresh, MacButtonVariant::Capsule);
        m_verifySessBtn->SetUseParentBg(true);
        m_verifySessBtn->SetMinHeightDip(26);
        m_verifySessBtn->SetToolTip(wxString::FromUTF8("立即从云端拉取 Lixteen Browser / Web 的最新头像与昵称"));
        m_verifySessBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onVerifySessionClicked(); });

        m_toggleChgPwdBtn = new MacToolbarButton(m_accountListCard, wxID_ANY, wxString::FromUTF8("修改密码 ›"),
                                                 MacIconId::None, MacButtonVariant::Capsule);
        m_toggleChgPwdBtn->SetUseParentBg(true);
        m_toggleChgPwdBtn->SetMinHeightDip(26);
        m_toggleChgPwdBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (m_chgPwdPanel)
            {
                const bool next = !m_chgPwdPanel->IsShown();
                m_chgPwdPanel->Show(next);
                if (next && m_profileEditorPanel)
                {
                    m_profileEditorPanel->Hide();
                    if (m_editProfileBtn) m_editProfileBtn->SetLabel(wxString::FromUTF8("编辑资料 ›"));
                }
                setInlineNotice("", false);
                relayoutCards();
            }
        });
        r2Acts->Add(m_verifySessBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        r2Acts->Add(m_toggleChgPwdBtn, 0, wxALIGN_CENTER_VERTICAL);
        AddAppleListRow(m_accountListCard, listCardSz,
                        MacIconId::CommandKey, wxColour(52, 199, 89),
                        wxString::FromUTF8("登录与安全性"),
                        wxString::FromUTF8("修改密码（邮箱验证码 / 当前密码）、2FA 与会话状态检查"),
                        r2Acts, true);
        buildChangePasswordInto(m_accountListCard, listCardSz);

        // Row 3: 云端服务器地址
        auto* r3Acts = new wxBoxSizer(wxHORIZONTAL);
        m_toggleServerBtn = new MacToolbarButton(m_accountListCard, wxID_ANY, wxString::FromUTF8("服务器地址"),
                                                 MacIconId::None, MacButtonVariant::Capsule);
        m_toggleServerBtn->SetUseParentBg(true);
        m_toggleServerBtn->SetMinHeightDip(26);
        m_toggleServerBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (m_serverRowPanel)
            {
                const bool next = !m_serverRowPanel->IsShown();
                m_serverRowPanel->Show(next);
                m_toggleServerBtn->SetLabel(wxString::FromUTF8(next ? "收起地址" : "服务器地址"));
                relayoutCards();
            }
        });
        r3Acts->Add(m_toggleServerBtn, 0, wxALIGN_CENTER_VERTICAL);
        AddAppleListRow(m_accountListCard, listCardSz,
                        MacIconId::CloudSync, wxColour(88, 86, 214),
                        wxString::FromUTF8("云端账号服务"),
                        wxString::FromUTF8("https://lixteen.com · 与 Lixteen Browser 共用同一账号服务器"),
                        r3Acts, true);

        // Shared collapsible Server Origin card row (works in both guest and signed-in modes)
        auto* srvCard = new MacCardPanel(this, 10);
        srvCard->SetCardColours(pal.cardBg, pal.hairline);
        auto* srvWrap = new wxBoxSizer(wxHORIZONTAL);
        auto* srvLbl  = new wxStaticText(srvCard, wxID_ANY, wxString::FromUTF8("云端服务器地址："));
        srvLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
        srvLbl->SetForegroundColour(pal.textSecondary);
        m_originInput = MakeSequoiaTextInput(
            srvCard, wxString::FromUTF8(kDefaultCloudAccountOrigin),
            wxString::FromUTF8("https://lixteen.com"), inputMin);
        srvWrap->Add(srvLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        srvWrap->Add(m_originInput, 1, wxALIGN_CENTER_VERTICAL);
        auto* srvOuter = new wxBoxSizer(wxVERTICAL);
        srvOuter->Add(srvWrap, 0, wxEXPAND | wxALL, FromDIP(12));
        srvCard->SetSizer(srvOuter);
        m_serverRowPanel = srvCard;
        m_bodySizer->Add(m_serverRowPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(12));
        m_serverRowPanel->Hide();

        // Inline status notice banner
        m_noticeLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_noticeLabel->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
        m_noticeLabel->SetForegroundColour(pal.textSecondary);
        m_bodySizer->Add(m_noticeLabel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
        m_noticeLabel->Hide();
    }
    else
    {
        // =====================================================================
        // COMPACT POPOVER MODE: Apple / Browser Floating Account Card (408 DIP)
        // =====================================================================
        auto* accHeadAcc = new wxPanel(this, wxID_ANY);
        accHeadAcc->SetBackgroundColour(pal.cardBg);
        auto* accHeadRow  = new wxBoxSizer(wxHORIZONTAL);
        m_toggleServerBtn = new MacToolbarButton(
            accHeadAcc, wxID_ANY, wxString::FromUTF8("服务器"),
            MacIconId::None, MacButtonVariant::Capsule);
        m_toggleServerBtn->SetUseParentBg(true);
        m_toggleServerBtn->SetMinHeightDip(24);
        m_toggleServerBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (m_serverRowPanel)
            {
                const bool next = !m_serverRowPanel->IsShown();
                m_serverRowPanel->Show(next);
                m_toggleServerBtn->SetLabel(wxString::FromUTF8(next ? "收起" : "服务器"));
                relayoutCards();
            }
        });
        m_accountBadge = new MacStatusBadge(accHeadAcc, wxString::FromUTF8("未登录"), MacBadgeTone::Neutral, true);
        accHeadRow->Add(m_toggleServerBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        accHeadRow->Add(m_accountBadge, 0, wxALIGN_CENTER_VERTICAL);
        if (m_onRequestClose)
        {
            auto* closeBtn = new MacToolbarButton(accHeadAcc, wxID_ANY, wxString::FromUTF8("×"),
                                                  MacIconId::None, MacButtonVariant::QuickChip);
            closeBtn->SetUseParentBg(true);
            closeBtn->SetMinHeightDip(24);
            closeBtn->SetToolTip(wxString::FromUTF8("关闭窗口"));
            closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
            {
                if (m_onRequestClose) m_onRequestClose();
            });
            accHeadRow->Add(closeBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
        }
        accHeadAcc->SetSizer(accHeadRow);

        wxBoxSizer* accCardSz = nullptr;
        auto*       accCard   = CreateSectionCard(
            this, m_bodySizer, wxString::FromUTF8("ViaLeap 账号"), accCardSz, accHeadAcc, 12);
        accHeadAcc->Reparent(accCard);

        // Collapsible server origin row
        wxBoxSizer* srvRowSz = nullptr;
        m_serverRowPanel     = MakeSubRow(accCard, pal.cardBg, srvRowSz);
        auto* srvLbl         = new wxStaticText(m_serverRowPanel, wxID_ANY, wxString::FromUTF8("服务器："));
        srvLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.8));
        srvLbl->SetForegroundColour(pal.textSecondary);
        m_originInput = MakeSequoiaTextInput(
            m_serverRowPanel, wxString::FromUTF8(kDefaultCloudAccountOrigin),
            wxString::FromUTF8("https://lixteen.com"), inputMin);
        srvRowSz->Add(srvLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        srvRowSz->Add(m_originInput, 1, wxALIGN_CENTER_VERTICAL);
        accCardSz->Add(m_serverRowPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(10));
        m_serverRowPanel->Hide();

        buildGuestFormInto(accCard, accCardSz, labelW, inputMin);

        // Signed-in compact Apple card
        m_signedInPanel = new wxPanel(accCard, wxID_ANY);
        m_signedInPanel->SetBackgroundColour(pal.cardBg);
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto* profRow   = new wxBoxSizer(wxHORIZONTAL);
        m_profileAvatar = new LixteenCloudAvatarWidget(m_signedInPanel, 46);
        m_profileAvatar->SetShowEditOverlay(true);
        m_profileAvatar->SetToolTip(wxString::FromUTF8("点击更换头像与昵称（与 Lixteen Browser 同步）"));
        m_profileAvatar->SetOnClick([this]() { onToggleProfileEditorClicked(); });
        profRow->Add(m_profileAvatar, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        auto* profCol = new wxBoxSizer(wxVERTICAL);
        auto* nameRow = new wxBoxSizer(wxHORIZONTAL);
        m_profileNameLbl = new wxStaticText(m_signedInPanel, wxID_ANY, wxString::FromUTF8("Lixteen 用户"));
        m_profileNameLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 0.8));
        m_profileNameLbl->SetForegroundColour(pal.textPrimary);
        m_verifiedBadge = new MacStatusBadge(m_signedInPanel, wxString::FromUTF8("已验证"), MacBadgeTone::Success, false);
        m_twoFaBadge    = new MacStatusBadge(m_signedInPanel, wxString::FromUTF8("2FA"), MacBadgeTone::Accent, false);
        nameRow->Add(m_profileNameLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        nameRow->Add(m_verifiedBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        nameRow->Add(m_twoFaBadge, 0, wxALIGN_CENTER_VERTICAL);
        profCol->Add(nameRow, 0, wxBOTTOM, FromDIP(2));

        m_profileEmailLbl = new wxStaticText(m_signedInPanel, wxID_ANY, wxEmptyString);
        m_profileEmailLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
        m_profileEmailLbl->SetForegroundColour(pal.textSecondary);
        profCol->Add(m_profileEmailLbl, 0, wxEXPAND);
        profRow->Add(profCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_editProfileBtn = new MacToolbarButton(m_signedInPanel, wxID_ANY, wxString::FromUTF8("改资料"),
                                                MacIconId::UserAccount, MacButtonVariant::Capsule);
        m_editProfileBtn->SetUseParentBg(true);
        m_editProfileBtn->SetMinHeightDip(26);
        m_editProfileBtn->SetToolTip(wxString::FromUTF8("更换头像、8 套渐变色标与昵称（与 Browser 同步）"));
        m_editProfileBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onToggleProfileEditorClicked(); });

        m_verifySessBtn = new MacToolbarButton(m_signedInPanel, wxID_ANY, wxEmptyString,
                                               MacIconId::Refresh, MacButtonVariant::Capsule);
        m_verifySessBtn->SetUseParentBg(true);
        m_verifySessBtn->SetMinHeightDip(26);
        m_verifySessBtn->SetToolTip(wxString::FromUTF8("从云端刷新浏览器同步头像与昵称"));
        m_verifySessBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onVerifySessionClicked(); });

        profRow->Add(m_editProfileBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        profRow->Add(m_verifySessBtn, 0, wxALIGN_CENTER_VERTICAL);
        sSz->Add(profRow, 0, wxEXPAND);

        buildProfileEditorInto(m_signedInPanel, sSz, inputMin);

        // Compact auto-sync status box
        m_compactSyncBox = new wxPanel(m_signedInPanel, wxID_ANY);
        m_compactSyncBox->SetBackgroundColour(pal.subBarBg);
        auto* csbSz = new wxBoxSizer(wxVERTICAL);

        m_compactSyncLbl = new wxStaticText(m_compactSyncBox, wxID_ANY, wxString::FromUTF8("云同步就绪"));
        m_compactSyncLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.8));
        m_compactSyncLbl->SetForegroundColour(pal.textPrimary);
        m_compactSyncLbl->Wrap(FromDIP(330));
        csbSz->Add(m_compactSyncLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        m_compactSyncSubLbl = new wxStaticText(
            m_compactSyncBox, wxID_ANY,
            wxString::FromUTF8("定时自动上云：每 1 小时 · 拉取到本地仅支持手动触发"));
        m_compactSyncSubLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.6));
        m_compactSyncSubLbl->SetForegroundColour(pal.textSecondary);
        m_compactSyncSubLbl->Wrap(FromDIP(330));
        csbSz->Add(m_compactSyncSubLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));

        auto* csbBtns = new wxBoxSizer(wxHORIZONTAL);
        m_pushBtn     = new MacToolbarButton(m_compactSyncBox, wxID_ANY, wxString::FromUTF8("立即上传"),
                                             MacIconId::CloudSync, MacButtonVariant::PrimaryAccent);
        m_pushBtn->SetUseParentBg(true);
        m_pushBtn->SetMinHeightDip(26);
        m_pushBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onPushCloudClicked(); });

        m_pullBtn = new MacToolbarButton(m_compactSyncBox, wxID_ANY, wxString::FromUTF8("从云端拉取到本地"),
                                         MacIconId::Refresh, MacButtonVariant::Capsule);
        m_pullBtn->SetUseParentBg(true);
        m_pullBtn->SetMinHeightDip(26);
        m_pullBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onPullCloudClicked(); });

        csbBtns->Add(m_pushBtn, 0, wxRIGHT, FromDIP(6));
        csbBtns->Add(m_pullBtn, 0);
        csbSz->Add(csbBtns, 0, wxEXPAND | wxALL, FromDIP(10));

        m_compactSyncBox->SetSizer(csbSz);
        sSz->Add(m_compactSyncBox, 0, wxEXPAND | wxTOP, FromDIP(10));

        auto* signedActRow = new wxBoxSizer(wxHORIZONTAL);
        m_toggleChgPwdBtn  = new MacToolbarButton(m_signedInPanel, wxID_ANY, wxString::FromUTF8("修改密码"),
                                                  MacIconId::CommandKey, MacButtonVariant::Capsule);
        m_toggleChgPwdBtn->SetUseParentBg(true);
        m_toggleChgPwdBtn->SetMinHeightDip(28);
        m_toggleChgPwdBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (m_chgPwdPanel)
            {
                const bool next = !m_chgPwdPanel->IsShown();
                m_chgPwdPanel->Show(next);
                if (next && m_profileEditorPanel)
                {
                    m_profileEditorPanel->Hide();
                    if (m_editProfileBtn) m_editProfileBtn->SetLabel(wxString::FromUTF8("改资料"));
                }
                setInlineNotice("", false);
                relayoutCards();
            }
        });
        signedActRow->Add(m_toggleChgPwdBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        if (m_onOpenFullSettings)
        {
            auto* fullSetBtn = new MacToolbarButton(m_signedInPanel, wxID_ANY, wxString::FromUTF8("账号设置"),
                                                    MacIconId::SettingsGear, MacButtonVariant::Capsule);
            fullSetBtn->SetUseParentBg(true);
            fullSetBtn->SetMinHeightDip(28);
            fullSetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
            {
                if (m_onOpenFullSettings) m_onOpenFullSettings();
            });
            signedActRow->Add(fullSetBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        }

        signedActRow->AddStretchSpacer(1);
        m_signOutBtn = new MacToolbarButton(m_signedInPanel, wxID_ANY, wxString::FromUTF8("退出"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_signOutBtn->SetUseParentBg(true);
        m_signOutBtn->SetMinHeightDip(28);
        m_signOutBtn->SetSemanticTint(MacSemanticTint::Red);
        m_signOutBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSignOutClicked(); });
        signedActRow->Add(m_signOutBtn, 0, wxALIGN_CENTER_VERTICAL);
        sSz->Add(signedActRow, 0, wxEXPAND | wxTOP, FromDIP(10));

        buildChangePasswordInto(m_signedInPanel, sSz);

        m_signedInPanel->SetSizer(sSz);
        accCardSz->Add(m_signedInPanel, 0, wxEXPAND);

        m_noticeLabel = new wxStaticText(accCard, wxID_ANY, wxEmptyString);
        m_noticeLabel->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.8));
        m_noticeLabel->SetForegroundColour(pal.textSecondary);
        accCardSz->Add(m_noticeLabel, 0, wxEXPAND | wxTOP, FromDIP(8));
        m_noticeLabel->Hide();
    }

    // =========================================================================
    // Full Mode Cards: iCloud-Style EDA Sync Group + Privacy + Bottom Sign-Out
    // =========================================================================
    if (!m_compactPopover)
    {
        m_syncStatusBadge    = new MacStatusBadge(this, wxString::FromUTF8("待登录"), MacBadgeTone::Neutral, true);
        wxBoxSizer* syncSz   = nullptr;
        auto*       syncCard = CreateSectionCard(
            this, m_bodySizer, wxString::FromUTF8("使用 Lixteen 云同步的 EDA 项目"),
            syncSz, m_syncStatusBadge);
        m_syncStatusBadge->Reparent(syncCard);

        m_syncEndpointLbl = new wxStaticText(
            syncCard, wxID_ANY,
            wxString::FromUTF8("隔离槽位：https://lixteen.com/api/eda-sync（与 Lixteen Browser 同步数据互不覆盖）"));
        m_syncEndpointLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.2));
        m_syncEndpointLbl->SetForegroundColour(pal.textSecondary);
        syncSz->Add(m_syncEndpointLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(3));

        m_syncMetaLbl = new wxStaticText(syncCard, wxID_ANY, wxString::FromUTF8("尚未执行云同步"));
        m_syncMetaLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.2));
        m_syncMetaLbl->SetForegroundColour(pal.textSecondary);
        syncSz->Add(m_syncMetaLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_deviceLabelInput = MakeSequoiaTextInput(
            syncCard, wxString::FromUTF8(DefaultCloudDeviceLabel()),
            wxString::FromUTF8("例如：Win11-办公室电脑"), 200);
        m_deviceLabelInput->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& e)
        {
            SaveSyncSettingsFromControls();
            e.Skip();
        });
        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("本机设备名称"),
                     wxString::FromUTF8("用于在多台电脑间识别最近同步配置的设备来源"),
                     m_deviceLabelInput, true);

        m_swScopeUi      = new SequoiaToggleSwitch(syncCard, true);
        m_swScopeHotkeys = new SequoiaToggleSwitch(syncCard, true);
        m_swScopeEditors = new SequoiaToggleSwitch(syncCard, true);
        m_swScopeAi      = new SequoiaToggleSwitch(syncCard, true);

        auto bindAutoPersist = [this](SequoiaToggleSwitch* sw)
        {
            if (sw) sw->SetOnChanged([this](bool) { SaveSyncSettingsFromControls(); });
        };
        bindAutoPersist(m_swScopeUi);
        bindAutoPersist(m_swScopeHotkeys);
        bindAutoPersist(m_swScopeEditors);
        bindAutoPersist(m_swScopeAi);

        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("工作台通用与外观偏好"),
                     wxString::FromUTF8("三主题、画布/界面字体字号、右键平移、交叉高亮与自动保存策略"),
                     m_swScopeUi);
        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("全域自定义快捷键（拉取热生效）"),
                     wxString::FromUTF8("工作台 / 原理图 / PCB / 符号 / 封装编辑器全部自定义键位"),
                     m_swScopeHotkeys);
        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("原理图与 PCB 编辑器偏好"),
                     wxString::FromUTF8("动态铜皮参数、推挤与泪滴、蛇形等长 3 档预设、跨线跳线与透明度"),
                     m_swScopeEditors);
        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("AI 快捷指令、模型偏好与自定义提示词"),
                     wxString::FromUTF8("AI 快捷按钮、默认模型与审查 .md 规范（严格排除所有 API Key）"),
                     m_swScopeAi);

        m_swAutoSync = new SequoiaToggleSwitch(syncCard, true);
        bindAutoPersist(m_swAutoSync);

        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("定时自动同步当前设置上云"),
                     wxString::FromUTF8("仅在本地设置发生变更后按下方周期静默备份到云端；绝不自动拉取覆盖本机设置"),
                     m_swAutoSync);

        m_autoPushIntervalSeg = new MacSegmentedControl(
            syncCard, wxID_ANY,
            {{MacIconId::None, wxString::FromUTF8("30 分钟"), wxEmptyString},
             {MacIconId::None, wxString::FromUTF8("1 小时"), wxEmptyString},
             {MacIconId::None, wxString::FromUTF8("3 小时"), wxEmptyString},
             {MacIconId::None, wxString::FromUTF8("6 小时"), wxEmptyString}});
        m_autoPushIntervalSeg->SetSegmentMetricsDip(64, 27);
        m_autoPushIntervalSeg->SetAccentHighlight(true);
        m_autoPushIntervalSeg->SetOnChanged([this](int) { SaveSyncSettingsFromControls(); });
        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("自动上云周期（推荐 1 小时）"),
                     wxString::FromUTF8("低频定时增量上传，本机保存设置即时生效且不触发即时同步；如需拉取云端到本地请点击下方手动按钮"),
                     m_autoPushIntervalSeg);

        m_encModeSeg = new MacSegmentedControl(
            syncCard, wxID_ANY,
            {{MacIconId::None, wxString::FromUTF8("账号直连（免口令）"), wxEmptyString},
             {MacIconId::None, wxString::FromUTF8("高级 E2EE 加密"), wxEmptyString}});
        m_encModeSeg->SetSegmentMetricsDip(122, 27);
        m_encModeSeg->SetAccentHighlight(true);
        m_encModeSeg->SetOnChanged([this](int)
        {
            updateEncryptionVisibility();
            SaveSyncSettingsFromControls();
        });
        AddToggleRow(syncCard, syncSz,
                     wxString::FromUTF8("云同步加密方式"),
                     wxString::FromUTF8("默认登录账号通过 HTTPS 同步；高级模式支持客户端 AES-256-GCM 零知识加密"),
                     m_encModeSeg);

        m_e2eePanel = new wxPanel(syncCard, wxID_ANY);
        m_e2eePanel->SetBackgroundColour(pal.subBarBg);
        auto* e2Sz = new wxBoxSizer(wxVERTICAL);

        auto* e2Row1      = new wxBoxSizer(wxHORIZONTAL);
        m_e2eePassInput   = MakePasswordInput(m_e2eePanel, wxString::FromUTF8("输入 ≥ 8 位端到端加密口令"), 200);
        auto* savePassBtn = new MacToolbarButton(m_e2eePanel, wxID_ANY, wxString::FromUTF8("保存口令"),
                                                 MacIconId::Save, MacButtonVariant::Capsule);
        savePassBtn->SetUseParentBg(true);
        savePassBtn->SetMinHeightDip(28);
        savePassBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSavePassphraseClicked(); });

        auto* clearPassBtn = new MacToolbarButton(m_e2eePanel, wxID_ANY, wxString::FromUTF8("清除"),
                                                  MacIconId::None, MacButtonVariant::Capsule);
        clearPassBtn->SetUseParentBg(true);
        clearPassBtn->SetMinHeightDip(28);
        clearPassBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onClearPassphraseClicked(); });

        e2Row1->Add(m_e2eePassInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        e2Row1->Add(savePassBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        e2Row1->Add(clearPassBtn, 0, wxALIGN_CENTER_VERTICAL);
        e2Sz->Add(e2Row1, 0, wxEXPAND | wxALL, FromDIP(10));

        auto* e2Row2     = new wxBoxSizer(wxHORIZONTAL);
        m_swRememberPass = new SequoiaToggleSwitch(m_e2eePanel, true);
        bindAutoPersist(m_swRememberPass);
        m_e2eeVaultHint = new wxStaticText(
            m_e2eePanel, wxID_ANY,
#ifdef __WXMSW__
            wxString::FromUTF8("记住口令至本机 Windows 凭据库（PBKDF2-SHA256 21万次 + AES-256-GCM）"));
#elif defined(__WXOSX__)
            wxString::FromUTF8("记住口令至 macOS 钥匙串（PBKDF2-SHA256 21万次 + AES-256-GCM）"));
#else
            wxString::FromUTF8("记住口令至本机安全凭据库（PBKDF2-SHA256 21万次 + AES-256-GCM）"));
#endif
        m_e2eeVaultHint->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.4));
        m_e2eeVaultHint->SetForegroundColour(pal.textSecondary);
        e2Row2->Add(m_e2eeVaultHint, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        e2Row2->Add(m_swRememberPass, 0, wxALIGN_CENTER_VERTICAL);
        e2Sz->Add(e2Row2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        m_e2eePanel->SetSizer(e2Sz);
        syncSz->Add(m_e2eePanel, 0, wxEXPAND | wxTOP, FromDIP(8));
        m_e2eePanel->Hide();

        auto* actSep = new wxPanel(syncCard, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
        actSep->SetBackgroundColour(pal.hairline);
        syncSz->Add(actSep, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(10));

        auto* actRow = new wxBoxSizer(wxHORIZONTAL);
        m_pushBtn    = new MacToolbarButton(syncCard, wxID_ANY, wxString::FromUTF8("立即上传到云端"),
                                            MacIconId::CloudSync, MacButtonVariant::PrimaryAccent);
        m_pushBtn->SetUseParentBg(true);
        m_pushBtn->SetMinHeightDip(30);
        m_pushBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onPushCloudClicked(); });

        m_pullBtn = new MacToolbarButton(syncCard, wxID_ANY, wxString::FromUTF8("从云端拉取到本地"),
                                         MacIconId::Refresh, MacButtonVariant::Capsule);
        m_pullBtn->SetUseParentBg(true);
        m_pullBtn->SetMinHeightDip(30);
        m_pullBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onPullCloudClicked(); });

        m_exportBtn = new MacToolbarButton(syncCard, wxID_ANY, wxString::FromUTF8("导出离线包"),
                                           MacIconId::Save, MacButtonVariant::Capsule);
        m_exportBtn->SetUseParentBg(true);
        m_exportBtn->SetMinHeightDip(30);
        m_exportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            SaveSyncSettingsFromControls();
            if (m_host) m_host->ExportOfflineCloudSyncFile(this);
        });

        m_importBtn = new MacToolbarButton(syncCard, wxID_ANY, wxString::FromUTF8("导入离线包"),
                                           MacIconId::OpenFolder, MacButtonVariant::Capsule);
        m_importBtn->SetUseParentBg(true);
        m_importBtn->SetMinHeightDip(30);
        m_importBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            SaveSyncSettingsFromControls();
            if (m_host && m_host->ImportOfflineCloudSyncFile(this))
            {
                RefreshFromHost();
            }
        });

        actRow->Add(m_pushBtn, 0, wxRIGHT, FromDIP(8));
        actRow->Add(m_pullBtn, 0, wxRIGHT, FromDIP(8));
        actRow->AddStretchSpacer(1);
        actRow->Add(m_exportBtn, 0, wxRIGHT, FromDIP(6));
        actRow->Add(m_importBtn, 0);
        syncSz->Add(actRow, 0, wxEXPAND);

        wxBoxSizer* secSz   = nullptr;
        auto*       secCard = CreateSectionCard(
            this, m_bodySizer, wxString::FromUTF8("隐私与凭据隔离"), secSz, nullptr);
        auto* secTxt = new wxStaticText(
            secCard, wxID_ANY,
            wxString::FromUTF8(
#ifdef __WXMSW__
                "• 账号令牌与可选 E2EE 口令仅通过 Win32 CredWriteW 加密保存于系统凭据库，绝不落盘明文。\n"
#elif defined(__WXOSX__)
                "• 账号令牌与可选 E2EE 口令仅通过 macOS 钥匙串 (Keychain) 加密保存，绝不落盘明文。\n"
#else
                "• 账号令牌与可选 E2EE 口令仅通过本机受保护凭据库安全保存，绝不落盘明文。\n"
#endif
                "• AI API Key、本地工程与磁盘路径在序列化前严格剔除，永不上传至云服务器。"));
        secTxt->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.2));
        secTxt->SetForegroundColour(pal.textSecondary);
        secTxt->Wrap(FromDIP(600));
        secSz->Add(secTxt, 0, wxEXPAND);

        // Iconic Apple System Settings bottom centered soft-red Sign Out card
        wxBoxSizer* signOutCardSz = nullptr;
        m_signOutCard             = CreateSectionCard(this, m_bodySizer, wxEmptyString, signOutCardSz, nullptr, 10);
        m_signOutBtn              = new MacToolbarButton(m_signOutCard, wxID_ANY, wxString::FromUTF8("退出 ViaLeap 账号"),
                                                         MacIconId::None, MacButtonVariant::Capsule);
        m_signOutBtn->SetUseParentBg(true);
        m_signOutBtn->SetMinHeightDip(30);
        m_signOutBtn->SetSemanticTint(MacSemanticTint::Red);
        m_signOutBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onSignOutClicked(); });
        signOutCardSz->Add(m_signOutBtn, 0, wxALIGN_CENTER_HORIZONTAL);
    }

    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(m_bodySizer, 0, wxEXPAND | wxALL, FromDIP(m_compactPopover ? 10 : 18));
    SetSizer(outer);
    FitInside();
}

void LixteenCloudAccountPanel::RefreshFromHost()
{
    if (!m_host) return;
    const auto sess = m_host->GetCloudAccountSession();
    const auto cfg  = m_host->GetCloudSyncSettings();

    if (m_originInput)
    {
        m_originInput->ChangeValue(wxString::FromUTF8(
            sess.has_value() ? sess->origin : std::string(kDefaultCloudAccountOrigin)));
    }
    if (m_deviceLabelInput)
    {
        m_deviceLabelInput->ChangeValue(wxString::FromUTF8(
            cfg.device_label.empty() ? DefaultCloudDeviceLabel() : cfg.device_label));
    }
    if (m_swScopeUi) m_swScopeUi->SetValue(cfg.scopes.ui_prefs, false);
    if (m_swScopeHotkeys) m_swScopeHotkeys->SetValue(cfg.scopes.hotkeys, false);
    if (m_swScopeEditors) m_swScopeEditors->SetValue(cfg.scopes.editor_prefs, false);
    if (m_swScopeAi) m_swScopeAi->SetValue(cfg.scopes.ai_prompts, false);
    if (m_swAutoSync) m_swAutoSync->SetValue(cfg.auto_sync_enabled, false);
    if (m_autoPushIntervalSeg)
    {
        int ivIdx = 1;  // 1 hour default
        if (cfg.auto_push_interval_min <= 30) ivIdx = 0;
        else if (cfg.auto_push_interval_min <= 60) ivIdx = 1;
        else if (cfg.auto_push_interval_min <= 180) ivIdx = 2;
        else ivIdx = 3;
        m_autoPushIntervalSeg->SetSelectedIndex(ivIdx);
        m_autoPushIntervalSeg->Enable(cfg.auto_sync_enabled);
    }
    if (m_swRememberPass) m_swRememberPass->SetValue(cfg.remember_passphrase_in_vault, false);
    if (m_encModeSeg)
    {
        m_encModeSeg->SetSelectedIndex(
            cfg.encryption_mode == CloudSyncEncryptionMode::E2eePassphrase ? 1 : 0);
    }

    updateAuthPanelsVisibility();
    updateGuestFormVisibility();
    updateEncryptionVisibility();
    updateSyncStatusHeader();
    notifyAccountChanged();
}

void LixteenCloudAccountPanel::SaveSyncSettingsFromControls()
{
    if (!m_host || m_compactPopover) return;
    CloudSyncSettings cfg = m_host->GetCloudSyncSettings();
    if (m_swScopeUi) cfg.scopes.ui_prefs = m_swScopeUi->GetValue();
    if (m_swScopeHotkeys) cfg.scopes.hotkeys = m_swScopeHotkeys->GetValue();
    if (m_swScopeEditors) cfg.scopes.editor_prefs = m_swScopeEditors->GetValue();
    if (m_swScopeAi) cfg.scopes.ai_prompts = m_swScopeAi->GetValue();
    if (m_swAutoSync) cfg.auto_sync_enabled = m_swAutoSync->GetValue();
    if (m_autoPushIntervalSeg)
    {
        static constexpr int kIntervals[4] = {30, 60, 180, 360};
        const int idx = std::clamp(m_autoPushIntervalSeg->GetSelectedIndex(), 0, 3);
        cfg.auto_push_interval_min = kIntervals[idx];
        m_autoPushIntervalSeg->Enable(cfg.auto_sync_enabled);
    }
    cfg.sync_on_startup     = false;
    cfg.auto_push_on_change = false;
    if (m_swRememberPass) cfg.remember_passphrase_in_vault = m_swRememberPass->GetValue();
    if (m_encModeSeg)
    {
        cfg.encryption_mode = (m_encModeSeg->GetSelectedIndex() == 1)
                                  ? CloudSyncEncryptionMode::E2eePassphrase
                                  : CloudSyncEncryptionMode::AccountTls;
    }
    if (m_deviceLabelInput)
    {
        const std::string dev = lixteen::util::TrimAscii(SafeWxToUtf8(m_deviceLabelInput->GetValue()));
        cfg.device_label      = dev.empty() ? DefaultCloudDeviceLabel() : dev;
    }
    m_host->SetCloudSyncSettings(cfg, true);
    updateSyncStatusHeader();
    notifyAccountChanged();
}

void LixteenCloudAccountPanel::updateAuthPanelsVisibility()
{
    const auto sess     = m_host ? m_host->GetCloudAccountSession() : std::nullopt;
    const bool signedIn = sess.has_value() && !sess->session_token.empty();

    if (!m_compactPopover)
    {
        if (m_guestCard) m_guestCard->Show(!signedIn);
        if (m_accountListCard) m_accountListCard->Show(signedIn);
        if (m_signOutCard) m_signOutCard->Show(signedIn);
        if (m_heroBadgeStrip) m_heroBadgeStrip->Show(signedIn);

        if (signedIn)
        {
            const std::string dispName = sess->user.name.empty() ? sess->user.email : sess->user.name;
            if (m_heroAvatar) m_heroAvatar->SetProfile(dispName, sess->user.email, sess->user.image);
            if (m_heroNameLbl) m_heroNameLbl->SetLabel(wxString::FromUTF8(dispName));
            if (m_heroEmailLbl) m_heroEmailLbl->SetLabel(wxString::FromUTF8(sess->user.email));
        }
        else
        {
            if (m_heroAvatar) m_heroAvatar->SetGuestPlaceholder(true);
            if (m_heroNameLbl) m_heroNameLbl->SetLabel(wxString::FromUTF8("登录 ViaLeap 账号"));
            if (m_heroEmailLbl)
            {
                m_heroEmailLbl->SetLabel(
                    wxString::FromUTF8("与 Lixteen Browser 同步头像与昵称，跨设备同步 EDA 偏好与全域快捷键"));
            }
        }
        if (m_appleHeroPanel) m_appleHeroPanel->Layout();
    }
    else
    {
        if (m_guestPanel) m_guestPanel->Show(!signedIn);
        if (m_signedInPanel) m_signedInPanel->Show(signedIn);
    }

    if (m_accountBadge)
    {
        m_accountBadge->SetBadge(
            wxString::FromUTF8(signedIn ? "已登录" : "未登录"),
            signedIn ? MacBadgeTone::Success : MacBadgeTone::Neutral, true);
    }

    if (signedIn)
    {
        const std::string dispName = sess->user.name.empty() ? sess->user.email : sess->user.name;
        if (m_profileAvatar) m_profileAvatar->SetProfile(dispName, sess->user.email, sess->user.image);
        if (m_profileNameLbl) m_profileNameLbl->SetLabel(wxString::FromUTF8(dispName));
        if (m_profileEmailLbl) m_profileEmailLbl->SetLabel(wxString::FromUTF8(sess->user.email));
        if (m_verifiedBadge)
        {
            m_verifiedBadge->SetBadge(
                wxString::FromUTF8(sess->user.email_verified ? "已验证" : "待验证"),
                sess->user.email_verified ? MacBadgeTone::Success : MacBadgeTone::Warning, false);
        }
        if (m_twoFaBadge) m_twoFaBadge->Show(sess->user.two_factor_enabled);
    }

    if (m_pushBtn) m_pushBtn->Enable(signedIn && !m_busy);
    if (m_pullBtn) m_pullBtn->Enable(signedIn && !m_busy);

    relayoutCards();
}

void LixteenCloudAccountPanel::updateProfileDraftPreview()
{
    const auto        sess  = m_host ? m_host->GetCloudAccountSession() : std::nullopt;
    const std::string email = sess.has_value() ? sess->user.email : "";
    const std::string draftName =
        m_profileNameInput ? lixteen::util::TrimAscii(SafeWxToUtf8(m_profileNameInput->GetValue()))
                           : (sess.has_value() ? sess->user.name : "");
    if (m_draftAvatarPreview)
    {
        m_draftAvatarPreview->SetProfile(draftName.empty() ? email : draftName, email, m_profileAvatarDraft);
    }
    if (m_presetPicker)
    {
        m_presetPicker->SetSelectedPreset(
            ResolveCloudAvatarPreset(m_profileAvatarDraft) ? m_profileAvatarDraft : std::string());
    }
}

void LixteenCloudAccountPanel::updateGuestFormVisibility()
{
    const bool isSub = (m_guestMode == GuestMode::RegisterOtp || m_guestMode == GuestMode::TwoFactor);
    if (m_guestModeSeg) m_guestModeSeg->Show(!isSub);
    if (m_subModeBar) m_subModeBar->Show(isSub);

    const bool showRegName = (m_guestMode == GuestMode::Register);
    const bool showEmail   = (m_guestMode != GuestMode::TwoFactor);
    const bool showPwd     = (m_guestMode == GuestMode::LoginPassword || m_guestMode == GuestMode::Register ||
                              m_guestMode == GuestMode::Forgot);
    const bool showConfirm = (m_guestMode == GuestMode::Register || m_guestMode == GuestMode::Forgot);
    const bool showOtp     = (m_guestMode == GuestMode::LoginOtp || m_guestMode == GuestMode::Forgot ||
                              m_guestMode == GuestMode::RegisterOtp || m_guestMode == GuestMode::TwoFactor);

    if (m_regNameRow) m_regNameRow->Show(showRegName);
    if (m_emailRow) m_emailRow->Show(showEmail);
    if (m_pwdRow) m_pwdRow->Show(showPwd);
    if (m_confirmPwdRow) m_confirmPwdRow->Show(showConfirm);
    if (m_otpRow) m_otpRow->Show(showOtp);

    if (m_pwdLabel)
    {
        if (m_guestMode == GuestMode::Register) m_pwdLabel->SetLabel(wxString::FromUTF8("设置密码"));
        else if (m_guestMode == GuestMode::Forgot) m_pwdLabel->SetLabel(wxString::FromUTF8("新密码"));
        else m_pwdLabel->SetLabel(wxString::FromUTF8("登录密码"));
    }
    if (m_pwdInput)
    {
        if (m_guestMode == GuestMode::Register)
            m_pwdInput->SetHint(wxString::FromUTF8("至少 6 位，需包含大小写英文字母"));
        else if (m_guestMode == GuestMode::Forgot)
            m_pwdInput->SetHint(wxString::FromUTF8("设置新密码（至少 6 位，含大小写字母）"));
        else
            m_pwdInput->SetHint(wxString::FromUTF8("输入登录密码"));
    }
    if (m_otpLabel)
    {
        m_otpLabel->SetLabel(wxString::FromUTF8(
            m_guestMode == GuestMode::TwoFactor ? "二次验证" : "验证码"));
    }
    if (m_subModeTitle)
    {
        if (m_guestMode == GuestMode::RegisterOtp)
            m_subModeTitle->SetLabel(wxString::FromUTF8("请输入注册邮箱收到的 6 位激活验证码"));
        else if (m_guestMode == GuestMode::TwoFactor)
            m_subModeTitle->SetLabel(wxString::FromUTF8("已开启 2FA，请输入 6 位二次验证码"));
    }
    if (m_authSubmitBtn)
    {
        switch (m_guestMode)
        {
            case GuestMode::LoginPassword:
                m_authSubmitBtn->SetLabel(wxString::FromUTF8("登录 ViaLeap 账号"));
                break;
            case GuestMode::LoginOtp:
                m_authSubmitBtn->SetLabel(wxString::FromUTF8("验证码免密登录"));
                break;
            case GuestMode::Register:
                m_authSubmitBtn->SetLabel(wxString::FromUTF8("注册并发送验证码"));
                break;
            case GuestMode::Forgot:
                m_authSubmitBtn->SetLabel(wxString::FromUTF8("验证并重置密码"));
                break;
            case GuestMode::RegisterOtp:
                m_authSubmitBtn->SetLabel(wxString::FromUTF8("验证邮箱并登录"));
                break;
            case GuestMode::TwoFactor:
                m_authSubmitBtn->SetLabel(wxString::FromUTF8("提交二次验证"));
                break;
        }
    }

    relayoutCards();
}

void LixteenCloudAccountPanel::updateEncryptionVisibility()
{
    if (m_compactPopover) return;
    const bool isE2ee = (m_encModeSeg && m_encModeSeg->GetSelectedIndex() == 1);
    if (m_e2eePanel) m_e2eePanel->Show(isE2ee);
    if (isE2ee && m_e2eeVaultHint)
    {
        std::string cached;
        const bool  hasVault = LoadCloudSyncPassphraseFromVault(cached);
        m_e2eeVaultHint->SetLabel(wxString::FromUTF8(
#ifdef __WXMSW__
            hasVault ? "本机 Windows 凭据库已加密保存同步口令（自动解锁就绪）"
                     : "记住口令至本机 Windows 凭据库（PBKDF2-SHA256 21万次 + AES-256-GCM）"));
#elif defined(__WXOSX__)
            hasVault ? "macOS 钥匙串已加密保存同步口令（自动解锁就绪）"
                     : "记住口令至 macOS 钥匙串（PBKDF2-SHA256 21万次 + AES-256-GCM）"));
#else
            hasVault ? "本机安全凭据库已加密保存同步口令（自动解锁就绪）"
                     : "记住口令至本机安全凭据库（PBKDF2-SHA256 21万次 + AES-256-GCM）"));
#endif
    }
    relayoutCards();
}

void LixteenCloudAccountPanel::updateSyncStatusHeader()
{
    if (!m_host) return;
    const bool        signedIn = m_host->IsCloudAccountSignedIn();
    const auto        cfg      = m_host->GetCloudSyncSettings();
    const std::string url      = m_host->ResolveActiveCloudSyncUrl();

    if (m_compactSyncLbl)
    {
        m_compactSyncLbl->SetLabel(wxString::FromUTF8(m_host->GetCloudSyncStatusSummary()));
    }
    if (m_compactSyncSubLbl)
    {
        std::string ivText;
        if (!cfg.auto_sync_enabled)
        {
            ivText = "自动上云已关闭 · 上传与拉取均为手动操作";
        }
        else if (cfg.auto_push_interval_min >= 60 && (cfg.auto_push_interval_min % 60) == 0)
        {
            ivText = "自动上云：每 " + std::to_string(cfg.auto_push_interval_min / 60) +
                     " 小时 · 从云端拉取到本地仅手动";
        }
        else
        {
            ivText = "自动上云：每 " + std::to_string(cfg.auto_push_interval_min) +
                     " 分钟 · 从云端拉取到本地仅手动";
        }
        m_compactSyncSubLbl->SetLabel(wxString::FromUTF8(ivText));
    }
    if (m_syncEndpointLbl)
    {
        m_syncEndpointLbl->SetLabel(wxString::FromUTF8(
            "隔离槽位：" + url + "（与 Lixteen Browser 同步数据互不覆盖）"));
    }
    if (m_syncMetaLbl)
    {
        if (!cfg.last_synced_at_iso.empty())
        {
            m_syncMetaLbl->SetLabel(wxString::FromUTF8(
                "上次同步：" + cfg.last_synced_at_iso +
                " · 版本 rev #" + std::to_string(cfg.last_synced_revision) +
                (cfg.last_synced_fingerprint.empty() ? "" : (" · 指纹 " + cfg.last_synced_fingerprint))));
        }
        else
        {
            m_syncMetaLbl->SetLabel(wxString::FromUTF8("尚未与云端同步过配置"));
        }
    }
    if (m_syncStatusBadge)
    {
        if (!signedIn)
            m_syncStatusBadge->SetBadge(wxString::FromUTF8("待登录启用"), MacBadgeTone::Neutral, true);
        else if (m_host->IsCloudSyncBusy())
            m_syncStatusBadge->SetBadge(wxString::FromUTF8("同步中..."), MacBadgeTone::Accent, true);
        else if (m_host->HasCloudSyncConflict())
            m_syncStatusBadge->SetBadge(wxString::FromUTF8("版本冲突"), MacBadgeTone::Warning, true);
        else if (cfg.last_synced_revision > 0)
            m_syncStatusBadge->SetBadge(
                wxString::FromUTF8("已同步 · rev #" + std::to_string(cfg.last_synced_revision)),
                MacBadgeTone::Success, true);
        else
            m_syncStatusBadge->SetBadge(wxString::FromUTF8("就绪 · 可同步"), MacBadgeTone::Accent, true);
    }
}

void LixteenCloudAccountPanel::setInlineNotice(const std::string& aMsg, bool aIsError)
{
    if (!m_noticeLabel) return;
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    if (aMsg.empty())
    {
        m_noticeLabel->Hide();
    }
    else
    {
        m_noticeLabel->SetForegroundColour(aIsError ? pal.statusRed : pal.statusGreen);
        m_noticeLabel->SetLabel(wxString::FromUTF8(aMsg));
        m_noticeLabel->Wrap(FromDIP(m_compactPopover ? 330 : 600));
        m_noticeLabel->Show();
    }
    Layout();
    FitInside();
}

void LixteenCloudAccountPanel::setBusy(bool aBusy, const char* aLabelUtf8)
{
    m_busy = aBusy;
    if (m_authSubmitBtn) m_authSubmitBtn->Enable(!aBusy);
    if (m_sendOtpBtn) m_sendOtpBtn->Enable(!aBusy && m_otpCooldownSec == 0);
    if (m_sendChgOtpBtn) m_sendChgOtpBtn->Enable(!aBusy && m_otpCooldownSec == 0);
    if (m_verifySessBtn) m_verifySessBtn->Enable(!aBusy);
    if (m_editProfileBtn) m_editProfileBtn->Enable(!aBusy);
    if (m_saveProfileBtn) m_saveProfileBtn->Enable(!aBusy);
    if (m_uploadAvatarBtn) m_uploadAvatarBtn->Enable(!aBusy);
    if (m_signOutBtn) m_signOutBtn->Enable(!aBusy);
    if (m_applyChgPwdBtn) m_applyChgPwdBtn->Enable(!aBusy);
    const bool signedIn = m_host && m_host->IsCloudAccountSignedIn();
    if (m_pushBtn) m_pushBtn->Enable(signedIn && !aBusy);
    if (m_pullBtn) m_pullBtn->Enable(signedIn && !aBusy);

    if (aBusy && aLabelUtf8 && *aLabelUtf8 && m_onToast)
    {
        m_onToast(aLabelUtf8, MacBadgeTone::Accent);
    }
}

void LixteenCloudAccountPanel::startOtpCooldown(int aSeconds)
{
    m_otpCooldownSec   = std::max(1, aSeconds);
    const wxString txt = wxString::Format(wxString::FromUTF8("重发 (%ds)"), m_otpCooldownSec);
    if (m_sendOtpBtn)
    {
        m_sendOtpBtn->SetLabel(txt);
        m_sendOtpBtn->Enable(false);
    }
    if (m_sendChgOtpBtn)
    {
        m_sendChgOtpBtn->SetLabel(txt);
        m_sendChgOtpBtn->Enable(false);
    }
    if (m_cooldownTimer) m_cooldownTimer->Start(1000);
}

void LixteenCloudAccountPanel::dispatchAccountRpcAsync(
    const std::string&                                  aPayloadJson,
    const std::string&                                  aExplicitToken,
    std::function<void(const CloudAccountRpcResponse&)> aOnDone)
{
    const std::string rawOrigin = m_originInput ? SafeWxToUtf8(m_originInput->GetValue())
                                                : std::string(kDefaultCloudAccountOrigin);
    std::string origin;
    std::string originErr;
    if (!ResolveCloudAccountOrigin(rawOrigin, origin, &originErr))
    {
        setInlineNotice(originErr, true);
        return;
    }

    setBusy(true, "正在请求 Lixteen 云端...");
    joinRpcThread();
    auto alive  = m_alive;
    m_rpcThread = std::thread(
        [this, alive, origin, aExplicitToken, aPayloadJson, aOnDone = std::move(aOnDone)]() mutable
        {
            const CloudAccountRpcResponse resp =
                InvokeCloudAccountRpc(origin, aExplicitToken, aPayloadJson);
            if (!alive || !alive->load()) return;
            CallAfter(
                [this, alive, resp, aOnDone = std::move(aOnDone)]()
                {
                    if (!alive || !alive->load()) return;
                    setBusy(false, nullptr);
                    if (aOnDone) aOnDone(resp);
                });
        });
}

void LixteenCloudAccountPanel::onToggleProfileEditorClicked()
{
    if (!m_host || !m_profileEditorPanel) return;
    const auto sess = m_host->GetCloudAccountSession();
    if (!sess.has_value()) return;

    const bool next = !m_profileEditorPanel->IsShown();
    if (next)
    {
        m_profileAvatarDraft = sess->user.image;
        if (m_profileNameInput)
        {
            m_profileNameInput->ChangeValue(wxString::FromUTF8(sess->user.name));
        }
        updateProfileDraftPreview();
        if (m_chgPwdPanel) m_chgPwdPanel->Hide();
        setInlineNotice("", false);
    }
    m_profileEditorPanel->Show(next);
    if (m_editProfileBtn)
    {
        m_editProfileBtn->SetLabel(wxString::FromUTF8(
            next ? "收起" : (m_compactPopover ? "改资料" : "编辑资料 ›")));
    }
    relayoutCards();
}

void LixteenCloudAccountPanel::onPickAvatarPhotoClicked()
{
    ScopedBoolFlag blurGuard(m_suppressBlurFlag);
    wxFileDialog   fd(this,
                      wxString::FromUTF8("选择头像图片（自动居中裁切为圆形头像并同步至浏览器）"),
                      wxEmptyString,
                      wxEmptyString,
                      wxString::FromUTF8("图片文件 (*.png;*.jpg;*.jpeg;*.webp;*.bmp)|*.png;*.jpg;*.jpeg;*.webp;*.bmp"),
                      wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (fd.ShowModal() != wxID_OK) return;

    std::string dataUrl;
    std::string err;
    if (!CompressImageFileToAvatarDataUrl(std::filesystem::path(fd.GetPath().wc_str()), dataUrl, &err))
    {
        setInlineNotice(err.empty() ? "头像图片处理失败。" : err, true);
        return;
    }
    m_profileAvatarDraft = std::move(dataUrl);
    updateProfileDraftPreview();
    setInlineNotice("已预览新头像，点击「保存并同步头像与昵称」即时同步至 Lixteen Browser 与 Web。", false);
}

void LixteenCloudAccountPanel::onSaveProfileClicked()
{
    if (!m_host) return;
    const auto sess = m_host->GetCloudAccountSession();
    if (!sess.has_value()) return;

    const std::string cleanedName =
        m_profileNameInput ? lixteen::util::TrimAscii(SafeWxToUtf8(m_profileNameInput->GetValue())) : "";
    if (cleanedName.empty())
    {
        setInlineNotice("昵称不能为空。", true);
        return;
    }

    const std::string payload = BuildCloudUpdateProfilePayloadJson(cleanedName, m_profileAvatarDraft);
    dispatchAccountRpcAsync(
        payload,
        sess->session_token,
        [this, sess](const CloudAccountRpcResponse& r)
        {
            if (!r.ok || !r.user.has_value())
            {
                if (r.status == 401 || r.code == "UNAUTHORIZED")
                {
                    m_host->SetCloudAccountSession(std::nullopt, true);
                    RefreshFromHost();
                    setInlineNotice("登录态已过期，请重新登录。", true);
                    return;
                }
                setInlineNotice(r.message, true);
                return;
            }
            CloudAccountSession updated = *sess;
            updated.user                = *r.user;
            updated.updated_at_iso      = FormatCurrentUtcIso8601();
            m_host->SetCloudAccountSession(updated, true);
            if (m_profileEditorPanel) m_profileEditorPanel->Hide();
            if (m_editProfileBtn)
            {
                m_editProfileBtn->SetLabel(wxString::FromUTF8(m_compactPopover ? "改资料" : "编辑资料 ›"));
            }
            RefreshFromHost();
            setInlineNotice(r.message.empty() ? "头像与昵称已同步至云端（Lixteen Browser 与 EDA 实时生效）。" : r.message, false);
            if (m_onToast) m_onToast("头像与昵称已同步", MacBadgeTone::Success);
        });
}

void LixteenCloudAccountPanel::onSendOtpClicked()
{
    if (m_guestMode == GuestMode::TwoFactor)
    {
        dispatchAccountRpcAsync(
            BuildCloudResendTwoFactorPayloadJson(m_twoFactorCookie), "",
            [this](const CloudAccountRpcResponse& r)
            {
                if (!r.ok) { setInlineNotice(r.message, true); return; }
                startOtpCooldown(60);
                setInlineNotice(r.message, false);
            });
        return;
    }

    const std::string email = m_emailInput ? SafeWxToUtf8(m_emailInput->GetValue()) : "";
    if (!IsValidCloudEmail(email))
    {
        setInlineNotice("请输入有效的邮箱地址。", true);
        return;
    }
    CloudAccountOtpType otpType = CloudAccountOtpType::SignIn;
    if (m_guestMode == GuestMode::RegisterOtp) otpType = CloudAccountOtpType::EmailVerification;
    else if (m_guestMode == GuestMode::Forgot) otpType = CloudAccountOtpType::ForgetPassword;

    dispatchAccountRpcAsync(
        BuildCloudSendOtpPayloadJson(email, otpType), "",
        [this](const CloudAccountRpcResponse& r)
        {
            if (!r.ok) { setInlineNotice(r.message, true); return; }
            startOtpCooldown(60);
            setInlineNotice(r.message, false);
        });
}

void LixteenCloudAccountPanel::onPrimaryAuthSubmit()
{
    const std::string email   = m_emailInput ? SafeWxToUtf8(m_emailInput->GetValue()) : "";
    const std::string regName = m_regNameInput ? SafeWxToUtf8(m_regNameInput->GetValue()) : "";
    const std::string pwd     = m_pwdInput ? SafeWxToUtf8(m_pwdInput->GetValue()) : "";
    const std::string cpwd    = m_confirmPwdInput ? SafeWxToUtf8(m_confirmPwdInput->GetValue()) : "";
    const std::string otp     = NormalizeCloudOtp(m_otpInput ? SafeWxToUtf8(m_otpInput->GetValue()) : "");

    auto finishLogin = [this](const CloudAccountRpcResponse& r, const char* okHint)
    {
        if (!r.ok)
        {
            if (r.code == "EMAIL_NOT_VERIFIED")
            {
                m_guestMode = GuestMode::RegisterOtp;
                updateGuestFormVisibility();
                setInlineNotice("该账号尚未完成邮箱验证，请获取验证码完成激活。", false);
                return;
            }
            setInlineNotice(r.message, true);
            return;
        }
        if (r.two_factor_required && !r.two_factor_cookie.empty())
        {
            m_twoFactorCookie = r.two_factor_cookie;
            m_guestMode       = GuestMode::TwoFactor;
            if (m_otpInput) m_otpInput->Clear();
            startOtpCooldown(60);
            updateGuestFormVisibility();
            setInlineNotice(r.message, false);
            return;
        }
        if (r.user.has_value() && !r.session_token.empty())
        {
            std::string origin;
            ResolveCloudAccountOrigin(
                m_originInput ? SafeWxToUtf8(m_originInput->GetValue()) : "", origin, nullptr);
            CloudAccountSession sess;
            sess.origin         = origin;
            sess.session_token  = r.session_token;
            sess.user           = *r.user;
            sess.updated_at_iso = FormatCurrentUtcIso8601();
            if (m_host) m_host->SetCloudAccountSession(sess, true);
            if (m_pwdInput) m_pwdInput->Clear();
            if (m_confirmPwdInput) m_confirmPwdInput->Clear();
            if (m_otpInput) m_otpInput->Clear();
            m_twoFactorCookie.clear();
            clearGuestDraft();
            RefreshFromHost();
            setInlineNotice(std::string(okHint) + "：" + sess.user.name + "（已同步浏览器头像）", false);
            if (m_onToast) m_onToast("已登录 ViaLeap 账号", MacBadgeTone::Success);
            if (m_compactPopover && m_onRequestClose)
            {
                auto alive   = m_alive;
                auto closeCb = m_onRequestClose;
                CallAfter([alive, closeCb]()
                {
                    if (alive && alive->load() && closeCb) closeCb();
                });
            }
        }
        else
        {
            setInlineNotice("登录响应缺少会话凭据，请重试。", true);
        }
    };

    if (m_guestMode == GuestMode::LoginPassword)
    {
        if (!IsValidCloudEmail(email)) { setInlineNotice("请输入有效的邮箱地址。", true); return; }
        if (pwd.empty()) { setInlineNotice("请输入登录密码。", true); return; }
        dispatchAccountRpcAsync(
            BuildCloudLoginPasswordPayloadJson(email, pwd), "",
            [finishLogin](const CloudAccountRpcResponse& r) { finishLogin(r, "登录成功"); });
    }
    else if (m_guestMode == GuestMode::LoginOtp)
    {
        if (!IsValidCloudEmail(email)) { setInlineNotice("请输入有效的邮箱地址。", true); return; }
        if (static_cast<int>(otp.size()) != kCloudAccountOtpLength)
        {
            setInlineNotice("请输入 6 位邮箱验证码。", true);
            return;
        }
        dispatchAccountRpcAsync(
            BuildCloudLoginOtpPayloadJson(email, otp), "",
            [finishLogin](const CloudAccountRpcResponse& r) { finishLogin(r, "验证码登录成功"); });
    }
    else if (m_guestMode == GuestMode::TwoFactor)
    {
        if (static_cast<int>(otp.size()) != kCloudAccountOtpLength)
        {
            setInlineNotice("请输入 6 位二次验证码。", true);
            return;
        }
        dispatchAccountRpcAsync(
            BuildCloudVerifyTwoFactorPayloadJson(otp, m_twoFactorCookie), "",
            [finishLogin](const CloudAccountRpcResponse& r) { finishLogin(r, "二次验证登录成功"); });
    }
    else if (m_guestMode == GuestMode::Register)
    {
        if (!IsValidCloudEmail(email)) { setInlineNotice("请输入有效的邮箱地址。", true); return; }
        const std::string err = ValidateCloudPasswordPair(pwd, cpwd);
        if (!err.empty()) { setInlineNotice(err, true); return; }
        dispatchAccountRpcAsync(
            BuildCloudRegisterPayloadJson(email, pwd, regName), "",
            [this](const CloudAccountRpcResponse& r)
            {
                if (!r.ok) { setInlineNotice(r.message, true); return; }
                m_guestMode = GuestMode::RegisterOtp;
                if (m_otpInput) m_otpInput->Clear();
                startOtpCooldown(60);
                updateGuestFormVisibility();
                setInlineNotice(r.message, false);
            });
    }
    else if (m_guestMode == GuestMode::RegisterOtp)
    {
        if (static_cast<int>(otp.size()) != kCloudAccountOtpLength)
        {
            setInlineNotice("请输入 6 位注册激活验证码。", true);
            return;
        }
        dispatchAccountRpcAsync(
            BuildCloudVerifyEmailPayloadJson(email, otp), "",
            [this, finishLogin](const CloudAccountRpcResponse& r)
            {
                if (r.ok && (!r.user.has_value() || r.session_token.empty()))
                {
                    m_guestMode = GuestMode::LoginPassword;
                    if (m_guestModeSeg) m_guestModeSeg->SetSelectedIndex(0);
                    updateGuestFormVisibility();
                    setInlineNotice("邮箱已完成验证，请使用邮箱和密码登录。", false);
                    return;
                }
                finishLogin(r, "注册并登录成功");
            });
    }
    else if (m_guestMode == GuestMode::Forgot)
    {
        if (!IsValidCloudEmail(email)) { setInlineNotice("请输入有效的邮箱地址。", true); return; }
        if (static_cast<int>(otp.size()) != kCloudAccountOtpLength)
        {
            setInlineNotice("请输入 6 位邮箱验证码。", true);
            return;
        }
        const std::string err = ValidateCloudPasswordPair(pwd, cpwd);
        if (!err.empty()) { setInlineNotice(err, true); return; }
        dispatchAccountRpcAsync(
            BuildCloudResetPasswordPayloadJson(email, otp, pwd), "",
            [this](const CloudAccountRpcResponse& r)
            {
                if (!r.ok) { setInlineNotice(r.message, true); return; }
                m_guestMode = GuestMode::LoginPassword;
                if (m_guestModeSeg) m_guestModeSeg->SetSelectedIndex(0);
                if (m_pwdInput) m_pwdInput->Clear();
                if (m_confirmPwdInput) m_confirmPwdInput->Clear();
                if (m_otpInput) m_otpInput->Clear();
                updateGuestFormVisibility();
                setInlineNotice(r.message, false);
            });
    }
}

void LixteenCloudAccountPanel::onVerifySessionClicked()
{
    if (!m_host) return;
    const auto sess = m_host->GetCloudAccountSession();
    if (!sess.has_value()) return;
    dispatchAccountRpcAsync(
        BuildCloudSessionCheckPayloadJson(),
        sess->session_token,
        [this, sess](const CloudAccountRpcResponse& r)
        {
            if (!r.ok || !r.user.has_value())
            {
                if (r.status == 401 || r.code == "UNAUTHORIZED")
                {
                    m_host->SetCloudAccountSession(std::nullopt, true);
                    RefreshFromHost();
                    setInlineNotice("云账号登录态已过期，请重新登录。", true);
                    return;
                }
                setInlineNotice(r.message, true);
                return;
            }
            CloudAccountSession refreshed = *sess;
            refreshed.user                = *r.user;
            refreshed.updated_at_iso      = FormatCurrentUtcIso8601();
            m_host->SetCloudAccountSession(refreshed, true);
            RefreshFromHost();
            setInlineNotice("已从云端同步最新头像、昵称与会话状态（与 Lixteen Browser 一致）。", false);
            if (m_onToast) m_onToast("头像与账号资料已刷新", MacBadgeTone::Success);
        });
}

void LixteenCloudAccountPanel::onSendChangePwdOtpClicked()
{
    if (!m_host) return;
    const auto sess = m_host->GetCloudAccountSession();
    if (!sess.has_value()) return;
    dispatchAccountRpcAsync(
        BuildCloudSendChangePasswordOtpPayloadJson(),
        sess->session_token,
        [this](const CloudAccountRpcResponse& r)
        {
            if (!r.ok) { setInlineNotice(r.message, true); return; }
            startOtpCooldown(60);
            setInlineNotice(r.message, false);
        });
}

void LixteenCloudAccountPanel::onApplyChangePasswordClicked()
{
    if (!m_host) return;
    const auto sess = m_host->GetCloudAccountSession();
    if (!sess.has_value()) return;

    const std::string newPwd  = m_newPwdInput ? SafeWxToUtf8(m_newPwdInput->GetValue()) : "";
    const std::string confirm = m_newPwdConfirm ? SafeWxToUtf8(m_newPwdConfirm->GetValue()) : "";
    const std::string pwdErr  = ValidateCloudPasswordPair(newPwd, confirm);
    if (!pwdErr.empty()) { setInlineNotice(pwdErr, true); return; }

    const bool  byOtp = (!m_chgPwdMethodSeg || m_chgPwdMethodSeg->GetSelectedIndex() == 0);
    std::string payload;
    if (byOtp)
    {
        const std::string otp = NormalizeCloudOtp(m_chgOtpInput ? SafeWxToUtf8(m_chgOtpInput->GetValue()) : "");
        if (static_cast<int>(otp.size()) != kCloudAccountOtpLength)
        {
            setInlineNotice("请输入 6 位邮箱验证码。", true);
            return;
        }
        payload = BuildCloudChangePasswordOtpPayloadJson(otp, newPwd);
    }
    else
    {
        const std::string curPwd = m_curPwdInput ? SafeWxToUtf8(m_curPwdInput->GetValue()) : "";
        if (curPwd.empty()) { setInlineNotice("请输入当前密码。", true); return; }
        payload = BuildCloudChangePasswordPayloadJson(curPwd, newPwd);
    }

    dispatchAccountRpcAsync(
        payload, sess->session_token,
        [this](const CloudAccountRpcResponse& r)
        {
            if (!r.ok) { setInlineNotice(r.message, true); return; }
            if (m_curPwdInput) m_curPwdInput->Clear();
            if (m_chgOtpInput) m_chgOtpInput->Clear();
            if (m_newPwdInput) m_newPwdInput->Clear();
            if (m_newPwdConfirm) m_newPwdConfirm->Clear();
            if (m_chgPwdPanel) m_chgPwdPanel->Hide();
            setInlineNotice(r.message, false);
            if (m_onToast) m_onToast("密码已更新", MacBadgeTone::Success);
        });
}

void LixteenCloudAccountPanel::onSignOutClicked()
{
    if (!m_host) return;
    const auto        sess      = m_host->GetCloudAccountSession();
    const std::string lastEmail = sess.has_value() ? sess->user.email : "";
    m_host->SignOutCloudAccountAsync(nullptr);
    if (m_emailInput && !lastEmail.empty())
    {
        m_emailInput->ChangeValue(wxString::FromUTF8(lastEmail));
    }
    if (m_chgPwdPanel) m_chgPwdPanel->Hide();
    if (m_profileEditorPanel) m_profileEditorPanel->Hide();
    if (m_editProfileBtn)
    {
        m_editProfileBtn->SetLabel(wxString::FromUTF8(m_compactPopover ? "改资料" : "编辑资料 ›"));
    }
    m_guestMode = GuestMode::LoginPassword;
    if (m_guestModeSeg) m_guestModeSeg->SetSelectedIndex(0);
    clearGuestDraft();
    RefreshFromHost();
    setInlineNotice("已退出 ViaLeap 账号。", false);
    if (m_onToast) m_onToast("已退出账号", MacBadgeTone::Neutral);
}

void LixteenCloudAccountPanel::onPushCloudClicked()
{
    if (!m_host) return;
    SaveSyncSettingsFromControls();
    setBusy(true, "正在上传设置与快捷键...");
    auto alive = m_alive;
    m_host->TriggerCloudPushAsync(
        false, !m_compactPopover,
        [this, alive](const CloudSyncOpResult& res)
        {
            if (!alive || !alive->load()) return;
            setBusy(false, nullptr);
            RefreshFromHost();
            setInlineNotice(res.message, !res.ok);
            if (m_onToast)
            {
                m_onToast(res.ok ? "云端上传成功" : "云端上传未完成",
                          res.ok ? MacBadgeTone::Success : MacBadgeTone::Warning);
            }
        });
}

void LixteenCloudAccountPanel::onPullCloudClicked()
{
    if (!m_host) return;
    SaveSyncSettingsFromControls();
    {
        ScopedBoolFlag          blurGuard(m_suppressBlurFlag);
        SequoiaActionDialogSpec spec;
        spec.title            = "从云端拉取到本地";
        spec.message          = "此操作将从云端账号拉取已备份的通用偏好、快捷键、编辑器设置与自定义提示词，并覆盖当前本机配置。\n\n平时本机保存设置不会自动拉取云端，仅在你主动确认时才会执行。是否继续？";
        spec.icon             = SequoiaDialogIcon::Info;
        spec.primary_label    = "确认拉取并覆盖本机";
        spec.primary_variant  = MacButtonVariant::PrimaryAccent;
        spec.cancel_label     = "取消";
        spec.default_to_cancel = false;
        if (ShowSequoiaActionDialog(this, spec).action != SequoiaDialogAction::Primary)
        {
            return;
        }
    }
    setBusy(true, "正在从云端拉取配置到本地...");
    auto alive = m_alive;
    m_host->TriggerCloudPullAsync(
        !m_compactPopover,
        [this, alive](const CloudSyncOpResult& res)
        {
            if (!alive || !alive->load()) return;
            setBusy(false, nullptr);
            RefreshFromHost();
            setInlineNotice(res.message, !res.ok);
            if (res.ok && m_onCloudPulled)
            {
                m_onCloudPulled();
            }
            if (m_onToast)
            {
                m_onToast(res.ok ? "已从云端拉取并应用到本地" : "云端拉取未完成",
                          res.ok ? MacBadgeTone::Success : MacBadgeTone::Warning);
            }
        });
}

void LixteenCloudAccountPanel::onSavePassphraseClicked()
{
    const std::string pass = m_e2eePassInput ? SafeWxToUtf8(m_e2eePassInput->GetValue()) : "";
    if (lixteen::util::TrimAscii(pass).size() < kEdaSyncMinPassphraseLength)
    {
        setInlineNotice("端到端加密口令长度至少需要 8 位字符。", true);
        return;
    }
    std::string err;
    if (!SaveCloudSyncPassphraseToVault(pass, &err))
    {
        setInlineNotice(err, true);
        return;
    }
    if (m_e2eePassInput) m_e2eePassInput->Clear();
    updateEncryptionVisibility();
#ifdef __WXMSW__
    setInlineNotice("端到端同步口令已加密存入本机 Windows 凭据管理器。", false);
#elif defined(__WXOSX__)
    setInlineNotice("端到端同步口令已加密存入 macOS 钥匙串。", false);
#else
    setInlineNotice("端到端同步口令已加密存入本机安全凭据库。", false);
#endif
    if (m_onToast) m_onToast("E2EE 口令已保存", MacBadgeTone::Success);
}

void LixteenCloudAccountPanel::onClearPassphraseClicked()
{
    ClearCloudSyncPassphraseFromVault();
    if (m_e2eePassInput) m_e2eePassInput->Clear();
    updateEncryptionVisibility();
    setInlineNotice("已清除本机凭据库中缓存的端到端同步口令。", false);
}

// ============================================================================
// Browser-style Apple Sequoia MODELESS Floating Account Popover under Avatar
//   - Stays open when switching to external apps (e.g. email client for OTP)
//     and when Alt+Tabbing back to Lixteen EDA.
//   - Keeps parent workbench 100% interactive (modeless): clicking Settings or
//     any other control in Lixteen EDA immediately activates that control on
//     the first click while cleanly dismissing the popover (and saving drafts).
// ============================================================================

namespace
{

bool IsWindowOrDescendantOf(const wxWindow* aWin, const wxWindow* aAncestor)
{
    if (!aWin || !aAncestor) return false;
    for (const wxWindow* cur = aWin; cur != nullptr; cur = cur->GetParent())
    {
        if (cur == aAncestor) return true;
    }
    return false;
}

class LixteenCloudAccountPopoverWindow : public wxDialog, public wxEventFilter
{
public:
    LixteenCloudAccountPopoverWindow(wxWindow*               aParent,
                                     wxWindow*               aAnchor,
                                     LIXTEEN_WORKBENCH_HOST* aHost,
                                     std::function<void()>   aOnClosed)
        : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("ViaLeap 账号"),
                   wxDefaultPosition, wxDefaultSize,
                   wxBORDER_NONE | wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR)
        , m_ownerFrame(aParent)
        , m_anchor(aAnchor)
        , m_host(aHost)
        , m_onClosed(std::move(aOnClosed))
        , m_popAlive(std::make_shared<std::atomic<bool>>(true))
    {
        SetName(wxS("LixteenCustomStyledDialog"));
        Freeze();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        SetEscapeId(wxID_NONE);
        SetBackgroundColour(pal.chromeBg);
        SetForegroundColour(pal.textPrimary);
        ApplyMacWindowTitlebarTheme(this, pal.dark);

        auto* sz = new wxBoxSizer(wxVERTICAL);
        auto* viewport = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                              wxHSCROLL | wxVSCROLL | wxBORDER_NONE);
        viewport->SetBackgroundColour(pal.chromeBg);
        viewport->SetScrollRate(FromDIP(12), FromDIP(12));
        m_panel  = new LixteenCloudAccountPanel(
            viewport, m_host, nullptr, true,
            [this]() { RequestClose(true, false); },
            [this]() { RequestClose(false, false); },
            &m_suppressBlur);

        // Silently check for updated Browser/Web avatar & nickname whenever user opens popover while signed in
        if (m_host && m_host->IsCloudAccountSignedIn())
        {
            auto popAlive = m_popAlive;
            auto panelPtr = wxWeakRef<LixteenCloudAccountPanel>(m_panel);
            m_host->RefreshCloudAccountProfileAsync([panelPtr, popAlive](bool aOk, const std::string&)
            {
                if (aOk && popAlive && popAlive->load())
                {
                    if (auto* p = panelPtr.get())
                    {
                        p->RefreshFromHost();
                    }
                }
            });
        }

        SyncWindowSubtreeExplorerTheme(this, pal.dark);
        LixteenApplyUiFontToWindowTree(this);
        const wxSize best = m_panel->GetBestSize();
        const int popW = std::max(best.x, FromDIP(LixteenScaleUiDip(480)));
        const int popH = m_panel->GetSizer()->CalcMin().y;
        m_panel->SetMinSize(wxSize(popW, wxDefaultCoord));
        auto* content = new wxBoxSizer(wxVERTICAL);
        content->Add(m_panel, 1, wxEXPAND);
        viewport->SetSizer(content);
        const int display = wxDisplay::GetFromWindow(GetParent());
        const wxRect area = wxDisplay(display == wxNOT_FOUND ? 0u : static_cast<unsigned>(display)).GetClientArea();
        viewport->SetMinSize(wxSize(std::min(popW, area.width - FromDIP(28)),
                                    std::min(popH, area.height - FromDIP(48))));
        sz->Add(viewport, 1, wxEXPAND);
        SetSizerAndFit(sz);
        viewport->FitInside();
        // Password, OTP, registration and signed-in cards have different heights.
        // Keep the full form accessible on short displays without a fixed empty footer.
        m_panel->Bind(EVT_ACCOUNT_CONTENT_RESIZED, [this, viewport, area](wxCommandEvent&)
        {
            const int height = m_panel->GetSizer()->CalcMin().y;
            const int limit = area.height - FromDIP(48);
            const int wanted = std::min(height, limit);
            if (wanted != viewport->GetMinSize().y)
            {
                viewport->SetMinSize(wxSize(viewport->GetMinSize().x, wanted));
                SetMinSize(wxDefaultSize);
                GetSizer()->SetSizeHints(this);
                Layout();
                RepositionUnderAnchor();
            }
            viewport->FitInside();
        });
        Thaw();

        RepositionUnderAnchor();

        Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& aEvt)
        {
            if (aEvt.GetKeyCode() == WXK_ESCAPE)
            {
                // Esc is an explicit dismissal. Keep blur protection for
                // accidental outside clicks without triggering a form action.
                RequestClose(false, false);
                return;
            }
            aEvt.Skip();
        });

        Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& aEvt)
        {
            if (!aEvt.GetActive() && !m_suppressBlur && !m_closing)
            {
                // 切往外部应用（邮箱/浏览器等）绝不关闭；Alt+Tab 回到主窗口同样不关闭。
                // 仅当同进程内弹出了新的独立子窗口/对话框（如快捷键 Ctrl+K / F1 / Ctrl+,）时自动收起避免遮挡。
                wxWeakRef<LixteenCloudAccountPopoverWindow> weakSelf(this);
                CallAfter([weakSelf]()
                {
                    auto* self = weakSelf.get();
                    if (!self || self->m_closing || self->m_suppressBlur) return;
#ifdef __WXMSW__
                    HWND  fg    = ::GetForegroundWindow();
                    DWORD fgPid = 0;
                    if (fg) ::GetWindowThreadProcessId(fg, &fgPid);
                    if (!fg || fgPid != ::GetCurrentProcessId())
                    {
                        return;  // Switched to external app (e.g. email/browser) -> keep open!
                    }
                    const HWND selfHwnd  = reinterpret_cast<HWND>(self->GetHWND());
                    const HWND ownerHwnd = self->m_ownerFrame
                                               ? reinterpret_cast<HWND>(self->m_ownerFrame->GetHWND())
                                               : nullptr;
                    if (fg == selfHwnd || fg == ownerHwnd)
                    {
                        return;  // Focused inside popover or owner frame -> handled by click filter if clicked
                    }
                    // Another same-process dialog/window (e.g. Settings/Command Palette) took focus -> close cleanly.
                    self->RequestClose(false, false);
#elif defined(__WXOSX__)
                    if (LixteenMacShouldDismissPopoverOnDeactivate(self, self->m_ownerFrame.get()))
                    {
                        self->RequestClose(false, false);
                    }
#endif
                });
            }
            aEvt.Skip();
        });

        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&)
        {
            RequestClose(false, false);
        });

        if (m_ownerFrame)
        {
            m_ownerFrame->Bind(wxEVT_MOVE, &LixteenCloudAccountPopoverWindow::onOwnerMoveOrSize, this);
            m_ownerFrame->Bind(wxEVT_SIZE, &LixteenCloudAccountPopoverWindow::onOwnerMoveOrSize, this);
        }

        wxEvtHandler::AddFilter(this);
        m_filterInstalled = true;
    }

    ~LixteenCloudAccountPopoverWindow() override
    {
        if (m_popAlive) m_popAlive->store(false);
        if (m_filterInstalled)
        {
            wxEvtHandler::RemoveFilter(this);
            m_filterInstalled = false;
        }
        if (auto* owner = m_ownerFrame.get())
        {
            owner->Unbind(wxEVT_MOVE, &LixteenCloudAccountPopoverWindow::onOwnerMoveOrSize, this);
            owner->Unbind(wxEVT_SIZE, &LixteenCloudAccountPopoverWindow::onOwnerMoveOrSize, this);
        }
        fireClosedOnce();
    }

    wxWindow* Anchor() const { return m_anchor.get(); }

    void RepositionUnderAnchor()
    {
        wxWindow* anchor = m_anchor.get();
        if (!anchor) return;

        const wxPoint anchorScreen = anchor->ClientToScreen(wxPoint(0, anchor->GetSize().y));
        const wxSize  dlgSz        = GetSize();
        int           x            = anchorScreen.x + anchor->GetSize().x - dlgSz.x;
        int           y            = anchorScreen.y + FromDIP(4);

        const int    dispIdx = wxDisplay::GetFromWindow(anchor);
        const wxRect area    = (dispIdx != wxNOT_FOUND) ? wxDisplay(dispIdx).GetClientArea()
                                                        : wxDisplay(0u).GetClientArea();
        x = std::clamp(x, area.GetLeft() + FromDIP(8),
                       std::max(area.GetLeft() + FromDIP(8), area.GetRight() - dlgSz.x - FromDIP(8)));
        if (y + dlgSz.y > area.GetBottom() - FromDIP(8))
        {
            y = std::max(area.GetTop() + FromDIP(8),
                         anchorScreen.y - anchor->GetSize().y - dlgSz.y - FromDIP(4));
        }
        SetPosition(wxPoint(x, y));
    }

    void RequestClose(bool aOpenFullAfter, bool aFromAnchorToggle)
    {
        if (m_closing) return;
        m_closing = true;
        if (aFromAnchorToggle)
        {
            s_lastAnchorDismissTime = std::chrono::steady_clock::now();
            s_lastDismissedAnchor   = m_anchor;
        }
        if (m_popAlive) m_popAlive->store(false);
        if (IsShown()) Hide();
        fireClosedOnce();

        LIXTEEN_WORKBENCH_HOST*       hostToOpen = aOpenFullAfter ? m_host : nullptr;
        wxWeakRef<wxWindow>           ownerWeak  = m_ownerFrame;
        wxWeakRef<LixteenCloudAccountPopoverWindow> selfWeak(this);
        CallAfter([selfWeak, hostToOpen, ownerWeak]()
        {
            if (auto* self = selfWeak.get())
            {
                if (self->m_filterInstalled)
                {
                    wxEvtHandler::RemoveFilter(self);
                    self->m_filterInstalled = false;
                }
                self->Destroy();
            }
            if (hostToOpen && ownerWeak.get())
            {
                hostToOpen->OpenCloudAccountDialog();
            }
        });
    }

    int FilterEvent(wxEvent& aEvent) override
    {
        if (m_closing || m_suppressBlur || !IsShown())
        {
            return Event_Skip;
        }

        const wxEventType type = aEvent.GetEventType();
        if (type == wxEVT_MENU_OPEN)
        {
            // User clicked the native top menu bar -> dismiss popover and let menu open cleanly.
            RequestClose(false, false);
            return Event_Skip;
        }

        if (type == wxEVT_LEFT_DOWN || type == wxEVT_RIGHT_DOWN || type == wxEVT_MIDDLE_DOWN)
        {
            wxWindow* target = wxDynamicCast(aEvent.GetEventObject(), wxWindow);
            if (!target) return Event_Skip;

            // Click inside popover -> handle normally inside popover.
            if (IsWindowOrDescendantOf(target, this))
            {
                return Event_Skip;
            }

            // Click on the avatar anchor itself -> clean toggle-close (debounced so button click won't reopen).
            if (wxWindow* anchor = m_anchor.get(); anchor && IsWindowOrDescendantOf(target, anchor))
            {
                RequestClose(false, true);
                return Event_Skip;
            }

            // Click on Settings gear, toolbar button, menu, or any other control inside Lixteen EDA:
            // hide & dismiss popover cleanly AND return Event_Skip so the clicked control executes
            // immediately on the VERY FIRST click!
            RequestClose(false, false);
            return Event_Skip;
        }

        return Event_Skip;
    }

    static wxWeakRef<LixteenCloudAccountPopoverWindow> s_activePopover;
    static std::chrono::steady_clock::time_point       s_lastAnchorDismissTime;
    static wxWeakRef<wxWindow>                         s_lastDismissedAnchor;

private:
    void onOwnerMoveOrSize(wxEvent& aEvt)
    {
        if (!m_closing && IsShown())
        {
            RepositionUnderAnchor();
        }
        aEvt.Skip();
    }

    void fireClosedOnce()
    {
        if (!m_closedFired)
        {
            m_closedFired = true;
            if (m_onClosed)
            {
                auto cb = std::move(m_onClosed);
                cb();
            }
        }
    }

    wxWeakRef<wxWindow>                m_ownerFrame;
    wxWeakRef<wxWindow>                m_anchor;
    LIXTEEN_WORKBENCH_HOST*            m_host            = nullptr;
    LixteenCloudAccountPanel*          m_panel           = nullptr;
    std::function<void()>              m_onClosed;
    std::shared_ptr<std::atomic<bool>> m_popAlive;
    bool                               m_suppressBlur    = false;
    bool                               m_closing         = false;
    bool                               m_filterInstalled = false;
    bool                               m_closedFired     = false;
};

wxWeakRef<LixteenCloudAccountPopoverWindow> LixteenCloudAccountPopoverWindow::s_activePopover;
std::chrono::steady_clock::time_point       LixteenCloudAccountPopoverWindow::s_lastAnchorDismissTime{};
wxWeakRef<wxWindow>                         LixteenCloudAccountPopoverWindow::s_lastDismissedAnchor;

}  // namespace

bool ShowLixteenCloudAccountPopover(wxWindow*               aAnchor,
                                    LIXTEEN_WORKBENCH_HOST* aHost,
                                    std::function<void()>   aOnClosed)
{
    if (!aAnchor || !aHost)
    {
        if (aOnClosed) aOnClosed();
        return false;
    }

    // Debounce: if the avatar button click just dismissed this popover via FilterEvent on LEFT_DOWN,
    // don't immediately reopen on LEFT_UP / wxEVT_BUTTON.
    if (LixteenCloudAccountPopoverWindow::s_lastDismissedAnchor.get() == aAnchor)
    {
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() -
                                   LixteenCloudAccountPopoverWindow::s_lastAnchorDismissTime)
                                   .count();
        if (elapsedMs >= 0 && elapsedMs < 260)
        {
            if (aOnClosed) aOnClosed();
            return false;
        }
    }

    if (auto* existing = LixteenCloudAccountPopoverWindow::s_activePopover.get())
    {
        const bool sameAnchor = (existing->Anchor() == aAnchor);
        existing->RequestClose(false, sameAnchor);
        if (sameAnchor)
        {
            if (aOnClosed) aOnClosed();
            return false;
        }
    }

    wxWindow* top    = wxGetTopLevelParent(aAnchor);
    wxWindow* parent = top ? top : aAnchor;
    auto*     pop    = new LixteenCloudAccountPopoverWindow(parent, aAnchor, aHost, std::move(aOnClosed));
    LixteenCloudAccountPopoverWindow::s_activePopover = pop;
    pop->Show();
    pop->Raise();
    return true;
}

}  // namespace lixteen::wb
