#pragma once

#include "kicad_wb/cloud/lixteen_cloud_avatar_widgets.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/cloud/cloud_account.h"
#include "lixteen/cloud/cloud_sync.h"

#include <wx/scrolwin.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class wxBoxSizer;
class wxPanel;
class wxStaticText;
class wxTextCtrl;
class wxTimer;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

class SequoiaToggleSwitch;

/**
 * Apple Sequoia "Lixteen 账号与云同步" panel — supports both:
 *   1) Full Settings Center page mode (`aCompactPopover = false`):
 *      macOS Sequoia System Settings -> Apple Account layout with centered 72 DIP
 *      circular avatar hero (hover "编辑" scrim), centered display name & email,
 *      Apple grouped inset list rows (个人信息 / 登录与安全性 / 云端服务器),
 *      iCloud-style EDA sync group, and bottom centered soft-red 退出登录 card.
 *   2) Browser-style floating account card popover mode (`aCompactPopover = true`):
 *      Compact 408 DIP rounded popover anchored beneath Topbar / Welcome avatar.
 *
 * Syncs avatar (`user.image`: photo or 8 curated gradient presets) and custom
 * display name (`user.name`) directly with Lixteen Browser & Lixteen Web.
 */
class LixteenCloudAccountPanel : public wxScrolledWindow
{
public:
    using ToastCallback = std::function<void(const char* aMsgUtf8, MacBadgeTone aTone)>;

    LixteenCloudAccountPanel(wxWindow*               aParent,
                             LIXTEEN_WORKBENCH_HOST* aHost,
                             ToastCallback           aOnToast               = nullptr,
                             bool                    aCompactPopover        = false,
                             std::function<void()>   aOnOpenFullSettings    = nullptr,
                             std::function<void()>   aOnRequestClose        = nullptr,
                             bool*                   aSuppressBlurFlag      = nullptr,
                             std::function<void()>   aOnAccountStateChanged = nullptr,
                             std::function<void()>   aOnCloudPulled         = nullptr);
    ~LixteenCloudAccountPanel() override;

    void RefreshFromHost();
    void SaveSyncSettingsFromControls();

    /// Returns false while on any guest login/register/OTP/2FA flow or while editing
    /// profile/password/server or awaiting RPC — preventing accidental blur/Esc dismissal.
    bool ShouldDismissOnBlur() const;

private:
    enum class GuestMode
    {
        LoginPassword = 0,
        LoginOtp      = 1,
        Register      = 2,
        Forgot        = 3,
        RegisterOtp   = 4,
        TwoFactor     = 5
    };

    void saveGuestDraft() const;
    void restoreGuestDraftIfNeeded();
    void clearGuestDraft();

    void buildUi();
    void buildProfileEditorInto(wxWindow* aParent, wxBoxSizer* aTargetSizer, int aInputMin);
    void buildChangePasswordInto(wxWindow* aParent, wxBoxSizer* aTargetSizer);
    void buildGuestFormInto(wxWindow* aParent, wxBoxSizer* aTargetSizer, int aLabelW, int aInputMin);
    void updateGuestFormVisibility();
    void updateAuthPanelsVisibility();
    void updateProfileDraftPreview();
    void updateEncryptionVisibility();
    void updateSyncStatusHeader();
    void relayoutCards();
    void notifyAccountChanged();
    void setInlineNotice(const std::string& aMsg, bool aIsError);
    void setBusy(bool aBusy, const char* aLabelUtf8 = nullptr);
    void startOtpCooldown(int aSeconds = 60);
    void joinRpcThread();

    void onSendOtpClicked();
    void onPrimaryAuthSubmit();
    void onVerifySessionClicked();
    void onToggleProfileEditorClicked();
    void onPickAvatarPhotoClicked();
    void onSaveProfileClicked();
    void onSendChangePwdOtpClicked();
    void onApplyChangePasswordClicked();
    void onSignOutClicked();
    void onPushCloudClicked();
    void onPullCloudClicked();
    void onSavePassphraseClicked();
    void onClearPassphraseClicked();

    void dispatchAccountRpcAsync(
        const std::string&                                                 aPayloadJson,
        const std::string&                                                 aExplicitToken,
        std::function<void(const lixteen::cloud::CloudAccountRpcResponse&)> aOnDone);

    LIXTEEN_WORKBENCH_HOST* m_host               = nullptr;
    ToastCallback           m_onToast;
    bool                    m_compactPopover     = false;
    std::function<void()>   m_onOpenFullSettings;
    std::function<void()>   m_onRequestClose;
    bool*                   m_suppressBlurFlag   = nullptr;
    std::function<void()>   m_onAccountStateChanged;
    std::function<void()>   m_onCloudPulled;

    std::shared_ptr<std::atomic<bool>> m_alive;
    std::thread                        m_rpcThread;
    bool                               m_busy           = false;
    GuestMode                          m_guestMode      = GuestMode::LoginPassword;
    std::string                        m_twoFactorCookie;
    int                                m_otpCooldownSec = 0;
    wxTimer*                           m_cooldownTimer  = nullptr;

    // Profile editor draft state
    std::string m_profileAvatarDraft;

    // Shared layout & status
    wxBoxSizer*               m_bodySizer        = nullptr;
    MacStatusBadge*           m_accountBadge     = nullptr;
    MacToolbarButton*         m_toggleServerBtn  = nullptr;
    wxPanel*                  m_serverRowPanel   = nullptr;
    wxTextCtrl*               m_originInput      = nullptr;
    wxStaticText*             m_noticeLabel      = nullptr;

    // Full-mode Apple Account Centered Hero & Grouped Cards
    wxPanel*                  m_appleHeroPanel   = nullptr;
    LixteenCloudAvatarWidget* m_heroAvatar       = nullptr;
    wxStaticText*             m_heroNameLbl      = nullptr;
    wxStaticText*             m_heroEmailLbl     = nullptr;
    wxPanel*                  m_heroBadgeStrip   = nullptr;
    MacCardPanel*             m_guestCard        = nullptr;
    MacCardPanel*             m_accountListCard  = nullptr;
    MacCardPanel*             m_signOutCard      = nullptr;

    // Guest auth sub-panel
    wxPanel*                  m_guestPanel       = nullptr;
    MacSegmentedControl*      m_guestModeSeg     = nullptr;
    wxPanel*                  m_subModeBar       = nullptr;
    wxStaticText*             m_subModeTitle     = nullptr;
    wxPanel*                  m_regNameRow       = nullptr;
    wxTextCtrl*               m_regNameInput     = nullptr;
    wxPanel*                  m_emailRow         = nullptr;
    wxTextCtrl*               m_emailInput       = nullptr;
    wxPanel*                  m_pwdRow           = nullptr;
    wxStaticText*             m_pwdLabel         = nullptr;
    LixteenPasswordBox*       m_pwdInput         = nullptr;
    wxPanel*                  m_confirmPwdRow    = nullptr;
    LixteenPasswordBox*       m_confirmPwdInput  = nullptr;
    wxPanel*                  m_otpRow           = nullptr;
    wxStaticText*             m_otpLabel         = nullptr;
    wxTextCtrl*               m_otpInput         = nullptr;
    MacToolbarButton*         m_sendOtpBtn       = nullptr;
    MacToolbarButton*         m_authSubmitBtn    = nullptr;

    // Signed-in profile widgets (used in compact popover OR shared across modes)
    wxPanel*                  m_signedInPanel    = nullptr;
    LixteenCloudAvatarWidget* m_profileAvatar    = nullptr;
    wxStaticText*             m_profileNameLbl   = nullptr;
    wxStaticText*             m_profileEmailLbl  = nullptr;
    MacStatusBadge*           m_verifiedBadge    = nullptr;
    MacStatusBadge*           m_twoFaBadge       = nullptr;
    MacToolbarButton*         m_editProfileBtn   = nullptr;
    MacToolbarButton*         m_verifySessBtn    = nullptr;
    MacToolbarButton*         m_toggleChgPwdBtn  = nullptr;
    MacToolbarButton*         m_signOutBtn       = nullptr;

    // Inline Profile Editor drawer (custom avatar + 8 Browser gradient presets + custom nickname)
    wxPanel*                   m_profileEditorPanel = nullptr;
    LixteenCloudAvatarWidget*  m_draftAvatarPreview = nullptr;
    LixteenAvatarPresetPicker* m_presetPicker       = nullptr;
    wxTextCtrl*                m_profileNameInput   = nullptr;
    MacToolbarButton*          m_uploadAvatarBtn    = nullptr;
    MacToolbarButton*          m_resetAvatarBtn     = nullptr;
    MacToolbarButton*          m_saveProfileBtn     = nullptr;

    // Compact auto-sync status strip (inside popover mode)
    wxPanel*                  m_compactSyncBox   = nullptr;
    wxStaticText*             m_compactSyncLbl   = nullptr;

    // Inline Change-Password drawer
    wxPanel*                  m_chgPwdPanel      = nullptr;
    MacSegmentedControl*      m_chgPwdMethodSeg  = nullptr;
    wxPanel*                  m_curPwdRow        = nullptr;
    LixteenPasswordBox*       m_curPwdInput      = nullptr;
    wxPanel*                  m_chgOtpRow        = nullptr;
    wxTextCtrl*               m_chgOtpInput      = nullptr;
    MacToolbarButton*         m_sendChgOtpBtn    = nullptr;
    LixteenPasswordBox*       m_newPwdInput      = nullptr;
    LixteenPasswordBox*       m_newPwdConfirm    = nullptr;
    MacToolbarButton*         m_applyChgPwdBtn   = nullptr;

    // Full Cloud Sync settings card widgets (non-compact mode)
    MacStatusBadge*           m_syncStatusBadge  = nullptr;
    wxStaticText*             m_syncEndpointLbl  = nullptr;
    wxStaticText*             m_syncMetaLbl      = nullptr;
    wxTextCtrl*               m_deviceLabelInput = nullptr;
    SequoiaToggleSwitch*      m_swScopeUi        = nullptr;
    SequoiaToggleSwitch*      m_swScopeHotkeys   = nullptr;
    SequoiaToggleSwitch*      m_swScopeEditors   = nullptr;
    SequoiaToggleSwitch*      m_swScopeAi        = nullptr;
    SequoiaToggleSwitch*      m_swAutoSync       = nullptr;
    MacSegmentedControl*      m_autoPushIntervalSeg = nullptr;
    wxStaticText*             m_compactSyncSubLbl   = nullptr;
    MacSegmentedControl*      m_encModeSeg       = nullptr;
    wxPanel*                  m_e2eePanel        = nullptr;
    LixteenPasswordBox*       m_e2eePassInput    = nullptr;
    SequoiaToggleSwitch*      m_swRememberPass   = nullptr;
    wxStaticText*             m_e2eeVaultHint    = nullptr;
    MacToolbarButton*         m_pushBtn          = nullptr;
    MacToolbarButton*         m_pullBtn          = nullptr;
    MacToolbarButton*         m_exportBtn        = nullptr;
    MacToolbarButton*         m_importBtn        = nullptr;
};

/**
 * Opens (or toggles closed) a browser-style Apple Sequoia MODELESS floating Account & Cloud
 * Sync popover anchored below `aAnchor`.
 *   - Switching to external apps (email client / browser) or Alt+Tab back keeps it open.
 *   - Clicking Settings or any other control inside Lixteen EDA passes the click straight
 *     through on the first click while cleanly dismissing the popover (preserving guest drafts).
 * Returns true if the popover was opened, or false if toggled closed / debounced.
 */
bool ShowLixteenCloudAccountPopover(wxWindow*               aAnchor,
                                    LIXTEEN_WORKBENCH_HOST* aHost,
                                    std::function<void()>   aOnClosed = nullptr);

}  // namespace lixteen::wb
