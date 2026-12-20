#pragma once

#include "lixteen/ai/ai_check_engine.h"

#include <wx/dialog.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

class wxPanel;
class wxScrolledWindow;
class wxStaticText;
class wxTextCtrl;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{
class MacCardPanel;
class MacSegmentedControl;
class MacStatusBadge;
class MacToolbarButton;
}  // namespace lixteen::wb

/**
 * 3-theme macOS-styled AI Connection, Antigravity / Codex Subscription CLI Linkage,
 * and Per-Model Win32 Credential Manager Key Vault dialog (zero legacy native controls).
 */
class LIXTEEN_AI_SETTINGS_DIALOG : public wxDialog
{
public:
        LIXTEEN_AI_SETTINGS_DIALOG(wxWindow* aParent,
                               const lixteen::ai::AiEndpointConfig& aConfig,
                               bool aDarkTheme = true,
                               LIXTEEN_WORKBENCH_HOST* aHost = nullptr,
                               int aInitialPage = 0);
    ~LIXTEEN_AI_SETTINGS_DIALOG() override;

    const lixteen::ai::AiEndpointConfig& GetConfig() const { return m_config; }
    bool ShouldRunReviewImmediately() const { return m_runImmediately; }

    // Deterministic hooks used by M6.1 automated desktop verification.
    void        SelectTopTabForTest(int aPageIndex);
    void        SelectAccessModeForTest(bool aDesktopMode);
    void        SelectCodexModeForTest();
    void        SelectDirectModelForTest(lixteen::ai::AiProviderKind aProvider, const std::string& aModel);
    std::string GetSaveKeyButtonLabelUtf8ForTest() const;
    std::string GetModelKeyStatusTextUtf8ForTest() const;
    bool        SaveNewKeyForCurrentModelForTest(const std::string& aApiKey);
    int         GetVaultRowCountForTest() const;
    bool        IsVaultRowEnabledForTest(int aRowIdx) const;
    bool        ToggleVaultRowEnabledForTest(int aRowIdx);
    bool        UpdateVaultRowKeyForTest(int aRowIdx, const std::string& aNewKey);
    bool        DeleteVaultRowForTest(int aRowIdx);
    void        SelectAgyTierForTest(const std::string& aTier);
    std::string GetAgyTierForTest() const;
    void        SetAgyAutoRouteForTest(bool aEnable,
                                       const std::string& aComplexModel,
                                       const std::string& aComplexEffort,
                                       const std::string& aSimpleModel,
                                       const std::string& aSimpleEffort);
    void        SelectCodexTierForTest(const std::string& aTier);
    std::string GetCodexTierForTest() const;
    void        SetCodexAutoRouteForTest(bool aEnable,
                                         const std::string& aComplexModel,
                                         const std::string& aComplexEffort,
                                         const std::string& aSimpleModel,
                                         const std::string& aSimpleEffort);
    bool        IsAutoRoutePanelShownForTest() const;
    bool        VerifyNoClippedVisibleControlsForTest();
    bool        IsAgyActionBusyForTest() const { return m_agyActionBusy; }
    bool        IsCodexActionBusyForTest() const { return m_codexActionBusy; }

private:
    struct VaultRowUi
    {
        lixteen::ai::ModelApiKeyInfo    info;
        lixteen::wb::MacCardPanel*      card       = nullptr;
        wxStaticText*                   titleLbl   = nullptr;
        wxStaticText*                   metaLbl    = nullptr;
        lixteen::wb::MacStatusBadge*    badge      = nullptr;
        lixteen::wb::MacToolbarButton*  useBtn     = nullptr;
        lixteen::wb::MacToolbarButton*  toggleBtn  = nullptr;
        lixteen::wb::MacToolbarButton*  editBtn    = nullptr;
        lixteen::wb::MacToolbarButton*  deleteBtn  = nullptr;
    };

    enum class AccessMode
    {
        DirectApi   = 0,
        Antigravity = 1,
        Codex       = 2,
    };

    lixteen::ai::AiProviderKind currentDirectProvider() const;
    std::string                 currentDirectModel() const;
    bool                        isDesktopModeSelected() const;
    bool                        isCodexModeSelected() const;

    void applyTheme(bool aDark);
    void switchTopTab(int aPageIndex);
    void switchAccessMode(int aModeIndex);
    void switchAccessMode(bool aDesktopMode) { switchAccessMode(aDesktopMode ? 1 : 0); }
    void showProviderMenu();
    void showModelPresetsMenu();
    void showAgyPlanMenu();
    void showAgyModelMenuForTarget(bool aComplexRow);
    void showAgyEffortMenuForTarget(bool aComplexRow);
    void showCodexPlanMenu();
    void showCodexModelMenuForTarget(bool aComplexRow);
    void showCodexEffortMenuForTarget(bool aComplexRow);
    void showDirectModelMenuForTarget(bool aComplexRow);
    void showDirectEffortMenuForTarget(bool aComplexRow);
    void showEffortMenu();
    void showExecModeMenu();
    void showRoundsMenu();
    void refreshModelsOnlineClicked();
    std::string promptCustomModelSlugDialog(const std::string& aInitialValue, const std::string& aTitleZh);
    void applyDirectProviderSelection(lixteen::ai::AiProviderKind aProvider, bool aResetUrlAndModel);
    void applyDirectModelSelection(lixteen::ai::AiProviderKind aProvider,
                                   const std::string& aModel,
                                   bool aUpdateBaseUrlIfEmptyOrProviderChanged);
    void syncOptionButtonLabels();
    void syncAgyAndRoutingUi();
    void syncCodexEffortSegmentsForModel(const std::string& aModelSlug);
    void refreshAutoRoutePanels();
    void openPromptStudioDialog(int aInitialSuite);
    void toggleAgyAdvanced();
    void toggleCodexAdvanced();
    void toggleDirectAdvanced();
    void refreshScrollLayout();
    void syncRefWebCardUi();
    void updateKeyStatusLabel();
    void refreshDesktopExeStatus();
    void rebuildVaultList();
    void beginInlineVaultEdit(lixteen::ai::AiProviderKind aProvider, const std::string& aModel);
    void commitInlineVaultEdit();
    void cancelInlineVaultEdit();

    void onSaveModelKeyClicked(wxCommandEvent& aEvent);
    void onToggleModelKeyEnabledClicked(wxCommandEvent& aEvent);
    void onDeleteModelKeyClicked(wxCommandEvent& aEvent);
    void onDetectDesktopClicked(wxCommandEvent& aEvent);
    void onBrowseDesktopClicked(wxCommandEvent& aEvent);
    void onLaunchDesktopClicked(wxCommandEvent& aEvent);
    void onDetectAgyCliClicked(wxCommandEvent& aEvent);
    void onBrowseAgyCliClicked(wxCommandEvent& aEvent);
    void onInstallAgyCliClicked(wxCommandEvent& aEvent);
    void onLoginAgyCliClicked(wxCommandEvent& aEvent);
    void applyAgyInstallProgressOnUi(const lixteen::ai::AntigravityCliInstallProgress& aProg);
    void finishAgyInstallOnUi(bool aInstallOk,
                              const std::string& aInstalledCli,
                              const std::string& aInstallErr,
                              bool aWasCancelled);
    void finishAgyLoginOnUi(bool aLoginOk,
                            const std::string& aLoginStatus,
                            const std::string& aLoginErr);
    void updateAgyLoginButtonUi();
    void startAsyncAgyAuthProbe(bool aForce = false);
    void applyAgyAuthStatusOnUi(const lixteen::ai::AntigravityCliAuthStatus& aStatus,
                                bool aShowStatusText);
    void launchAgyInteractiveLoginWorker(bool aLogoutFirst);
    void refreshAgyCliAndDesktopStatus(bool aPreserveStatusText = false);
    void paintAgyProgressBar(wxPaintEvent& aEvent);
    std::string selectedAgyTierSlug() const;
    void onDetectCodexCliClicked(wxCommandEvent& aEvent);
    void onBrowseCodexCliClicked(wxCommandEvent& aEvent);
    void onInstallCodexCliClicked(wxCommandEvent& aEvent);
    void onLoginCodexCliClicked(wxCommandEvent& aEvent);
    void applyCodexInstallProgressOnUi(const lixteen::ai::CodexCliInstallProgress& aProg);
    void finishCodexInstallOnUi(bool aInstallOk,
                                const std::string& aInstalledCli,
                                const std::string& aInstallErr,
                                bool aWasCancelled);
    void finishCodexLoginOnUi(bool aLoginOk,
                              const std::string& aLoginStatus,
                              const std::string& aLoginErr);
    void updateCodexLoginButtonUi();
    void startAsyncCodexAuthProbe(bool aForce = false);
    void applyCodexAuthStatusOnUi(const lixteen::ai::CodexCliAuthStatus& aStatus,
                                  bool aShowStatusText);
    void launchCodexInteractiveLoginWorker(bool aLogoutFirst);
    void refreshCodexCliStatus(bool aPreserveStatusText = false);
    void paintCodexProgressBar(wxPaintEvent& aEvent);
    std::string selectedCodexTierSlug() const;
    void invalidateDialogAndCancelWorkers();
    void onSaveOnly(wxCommandEvent& aEvent);
    void onSaveAndRun(wxCommandEvent& aEvent);
    bool persistSettings(bool aIncludePendingKey);

    LIXTEEN_WORKBENCH_HOST*       m_host           = nullptr;
    lixteen::ai::AiEndpointConfig m_config;
    lixteen::ai::AiProviderKind   m_directProvider = lixteen::ai::AiProviderKind::GoogleGemini;
    int                           m_activePage     = 0;
    AccessMode                    m_accessMode     = AccessMode::DirectApi;
    bool                          m_darkTheme      = true;
    bool                          m_runImmediately = false;
    bool                          m_suppressModelTextEvt = false;

    // Header & top tabs
    lixteen::wb::MacStatusBadge*      m_topKeyStatusBadge = nullptr;
    lixteen::wb::MacSegmentedControl* m_topTabSeg         = nullptr;
    lixteen::wb::MacStatusBadge*      m_vaultCountBadge   = nullptr;

    // Page 0: Configuration (scrollable borderless host)
    wxPanel*                          m_configPage        = nullptr;
    wxScrolledWindow*                 m_configScroll      = nullptr;
    lixteen::wb::MacCardPanel*        m_accessCard        = nullptr;
    lixteen::wb::MacSegmentedControl* m_accessModeSeg     = nullptr;

    // Page 0A: Antigravity Account Subscription (agy CLI) & Optional Desktop Linkage panel
    wxPanel*                          m_desktopPanel      = nullptr;
    lixteen::wb::MacCardPanel*        m_desktopCard       = nullptr;
    lixteen::wb::MacStatusBadge*      m_desktopExeBadge   = nullptr;
    wxStaticText*                     m_desktopHintLbl    = nullptr;
    lixteen::wb::MacToolbarButton*    m_agyPlanBtn        = nullptr;
    lixteen::wb::MacSegmentedControl* m_agyEffortSeg      = nullptr;
    wxStaticText*                     m_agyEffortNoteLbl  = nullptr;
    lixteen::wb::MacCardPanel*        m_agyRouteCard      = nullptr;
    lixteen::wb::MacToolbarButton*    m_agyAutoRouteBtn   = nullptr;
    wxPanel*                          m_agyRouteBody      = nullptr;
    lixteen::wb::MacToolbarButton*    m_agyComplexModelBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_agyComplexEffortBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_agySimpleModelBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_agySimpleEffortBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_agyAdvToggleBtn   = nullptr;
    wxPanel*                          m_agyAdvPanel       = nullptr;
    lixteen::wb::MacCardPanel*        m_agyCliWrap        = nullptr;
    wxTextCtrl*                       m_agyCliCtrl        = nullptr;
    lixteen::wb::MacToolbarButton*    m_detectAgyBtn      = nullptr;
    lixteen::wb::MacToolbarButton*    m_browseAgyBtn      = nullptr;
    lixteen::wb::MacToolbarButton*    m_installAgyBtn     = nullptr;
    lixteen::wb::MacToolbarButton*    m_loginAgyBtn       = nullptr;
    wxPanel*                          m_agyProgressPanel  = nullptr;
    double                            m_agyProgressFraction = 0.0;
    std::string                       m_agyProgressRightText;
    bool                              m_agyProgressPaused = false;
    lixteen::wb::MacCardPanel*        m_desktopExeWrap    = nullptr;
    wxTextCtrl*                       m_desktopExeCtrl    = nullptr;
    lixteen::wb::MacToolbarButton*    m_detectDesktopBtn  = nullptr;
    lixteen::wb::MacToolbarButton*    m_browseDesktopBtn  = nullptr;
    lixteen::wb::MacToolbarButton*    m_launchDesktopBtn  = nullptr;
    wxStaticText*                     m_desktopLinkStatus = nullptr;
    std::string                       m_selectedAgyTier   = "auto";
    bool                              m_agyAdvancedExpanded = false;
    bool                              m_agyActionBusy     = false;
    bool                              m_agyDownloading    = false;
    bool                              m_agyLoggedIn       = false;
    std::string                       m_agyAccountSummary;
    bool                              m_agyAuthProbeInFlight = false;
    bool                              m_agyAuthProbedOnce = false;
    bool                              m_pendingCloseAfterCancel = false;
    std::shared_ptr<std::atomic<bool>> m_dialogAlive =
        std::make_shared<std::atomic<bool>>(true);
    std::shared_ptr<std::atomic<bool>> m_agyCancelToken =
        std::make_shared<std::atomic<bool>>(false);

    // Page 0A-2: OpenAI Codex Account Subscription (codex CLI) panel
    wxPanel*                          m_codexPanel        = nullptr;
    lixteen::wb::MacCardPanel*        m_codexCard         = nullptr;
    lixteen::wb::MacStatusBadge*      m_codexCliBadge     = nullptr;
    wxStaticText*                     m_codexHintLbl      = nullptr;
    lixteen::wb::MacToolbarButton*    m_codexPlanBtn      = nullptr;
    lixteen::wb::MacSegmentedControl* m_codexEffortSeg    = nullptr;
    wxStaticText*                     m_codexEffortNoteLbl = nullptr;
    lixteen::wb::MacCardPanel*        m_codexRouteCard    = nullptr;
    lixteen::wb::MacToolbarButton*    m_codexAutoRouteBtn = nullptr;
    wxPanel*                          m_codexRouteBody    = nullptr;
    lixteen::wb::MacToolbarButton*    m_codexComplexModelBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_codexComplexEffortBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_codexSimpleModelBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_codexSimpleEffortBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_codexAdvToggleBtn = nullptr;
    wxPanel*                          m_codexAdvPanel     = nullptr;
    lixteen::wb::MacCardPanel*        m_codexCliWrap      = nullptr;
    wxTextCtrl*                       m_codexCliCtrl      = nullptr;
    lixteen::wb::MacToolbarButton*    m_detectCodexBtn    = nullptr;
    lixteen::wb::MacToolbarButton*    m_browseCodexBtn    = nullptr;
    lixteen::wb::MacToolbarButton*    m_installCodexBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_loginCodexBtn     = nullptr;
    wxPanel*                          m_codexProgressPanel = nullptr;
    double                            m_codexProgressFraction = 0.0;
    std::string                       m_codexProgressRightText;
    bool                              m_codexProgressPaused = false;
    wxStaticText*                     m_codexStatusLbl    = nullptr;
    std::string                       m_selectedCodexTier = "auto";
    std::vector<std::string>          m_codexEffortSlugs;
    bool                              m_codexAdvancedExpanded = false;
    bool                              m_codexActionBusy   = false;
    bool                              m_codexDownloading  = false;
    bool                              m_codexLoggedIn     = false;
    std::string                       m_codexAccountSummary;
    bool                              m_codexAuthProbeInFlight = false;
    bool                              m_codexAuthProbedOnce = false;
    std::shared_ptr<std::atomic<bool>> m_codexCancelToken =
        std::make_shared<std::atomic<bool>>(false);

    // Page 0B: Direct API panel
    wxPanel*                          m_directPanel       = nullptr;
    lixteen::wb::MacCardPanel*        m_directFormCard    = nullptr;
    lixteen::wb::MacToolbarButton*    m_providerBtn       = nullptr;
    lixteen::wb::MacCardPanel*        m_baseUrlWrap       = nullptr;
    wxTextCtrl*                       m_baseUrlCtrl       = nullptr;
    lixteen::wb::MacCardPanel*        m_modelWrap         = nullptr;
    wxTextCtrl*                       m_modelCtrl         = nullptr;
    lixteen::wb::MacToolbarButton*    m_modelPresetsBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_refreshModelsBtn  = nullptr;
    bool                              m_modelsRefreshing  = false;
    lixteen::wb::MacToolbarButton*    m_effortBtn         = nullptr;
    lixteen::wb::MacToolbarButton*    m_execModeBtn       = nullptr;
    lixteen::wb::MacToolbarButton*    m_roundsBtn         = nullptr;
    lixteen::wb::MacToolbarButton*    m_directAdvToggleBtn = nullptr;
    lixteen::wb::MacCardPanel*        m_directRouteCard   = nullptr;
    lixteen::wb::MacToolbarButton*    m_directAutoRouteBtn = nullptr;
    wxPanel*                          m_directRouteBody   = nullptr;
    lixteen::wb::MacToolbarButton*    m_directComplexModelBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_directComplexEffortBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_directSimpleModelBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_directSimpleEffortBtn = nullptr;
    wxPanel*                          m_directAdvPanel    = nullptr;
    bool                              m_directAdvancedExpanded = false;

    // Page 0C: Per-model API key box
    lixteen::wb::MacCardPanel*        m_keyCard           = nullptr;
    wxStaticText*                     m_keyTargetLabel    = nullptr;
    lixteen::wb::MacStatusBadge*      m_modelKeyBadge     = nullptr;
    lixteen::wb::MacToolbarButton*    m_openVaultBtn      = nullptr;
    lixteen::wb::MacCardPanel*        m_apiKeyWrap        = nullptr;
    wxTextCtrl*                       m_apiKeyCtrl        = nullptr;
    lixteen::wb::MacToolbarButton*    m_saveModelKeyBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_toggleEnableBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_deleteModelKeyBtn = nullptr;
    wxStaticText*                     m_keyStatusLabel    = nullptr;

    // Page 0D: Custom system instructions & Reference/Web Search card
    lixteen::wb::MacCardPanel*        m_promptCard        = nullptr;
    wxTextCtrl*                       m_customPrompt      = nullptr;
    lixteen::wb::MacCardPanel*        m_refWebCard        = nullptr;
    lixteen::wb::MacToolbarButton*    m_webSearchToggleBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_fileReadTrustToggleBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_cliAutonomyToggleBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_addRefFileBtn     = nullptr;
    lixteen::wb::MacToolbarButton*    m_addRefDirBtn      = nullptr;
    lixteen::wb::MacToolbarButton*    m_addRefUrlBtn      = nullptr;
    lixteen::wb::MacToolbarButton*    m_manageServersBtn  = nullptr;
    lixteen::wb::MacToolbarButton*    m_clearRefBtn       = nullptr;
    wxStaticText*                     m_refListLabel      = nullptr;
    lixteen::wb::MacToolbarButton*    m_openPromptsDirBtn    = nullptr;
    wxStaticText*                     m_promptPackLabel      = nullptr;
    lixteen::wb::MacToolbarButton*    m_openMcpPromptsDirBtn = nullptr;
    lixteen::wb::MacToolbarButton*    m_syncMcpPromptsBtn    = nullptr;
    wxStaticText*                     m_mcpPromptPackLabel   = nullptr;

    // Page 1: Multi-Model Key Vault Manager
    wxPanel*                          m_vaultPage         = nullptr;
    lixteen::wb::MacCardPanel*        m_vaultSummaryCard  = nullptr;
    wxStaticText*                     m_vaultSummaryLabel = nullptr;
    lixteen::wb::MacToolbarButton*    m_vaultRefreshBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_vaultAddBtn       = nullptr;
    lixteen::wb::MacCardPanel*        m_vaultEditCard     = nullptr;
    wxStaticText*                     m_vaultEditTitle    = nullptr;
    lixteen::wb::MacCardPanel*        m_vaultEditWrap     = nullptr;
    wxTextCtrl*                       m_vaultEditCtrl     = nullptr;
    lixteen::wb::MacToolbarButton*    m_vaultEditSaveBtn  = nullptr;
    lixteen::wb::MacToolbarButton*    m_vaultEditCancelBtn = nullptr;
    wxScrolledWindow*                 m_vaultScroll       = nullptr;
    wxStaticText*                     m_vaultEmptyLabel   = nullptr;
    lixteen::ai::AiProviderKind       m_vaultEditProvider = lixteen::ai::AiProviderKind::GoogleGemini;
    std::string                       m_vaultEditModel;
    std::vector<VaultRowUi>           m_vaultRows;

    // Footer buttons
    lixteen::wb::MacToolbarButton*    m_cancelBtn         = nullptr;
    lixteen::wb::MacToolbarButton*    m_saveOnlyBtn       = nullptr;
    lixteen::wb::MacToolbarButton*    m_saveRunBtn        = nullptr;

    // Theme tracking buckets
    std::vector<wxStaticText*>                  m_outerLabels;
    std::vector<wxStaticText*>                  m_surfaceLabels;
    std::vector<wxStaticText*>                  m_mutedSurfaceLabels;
    std::vector<wxStaticText*>                  m_subCardLabels;
    std::vector<lixteen::wb::MacCardPanel*>     m_cards;
    std::vector<lixteen::wb::MacCardPanel*>     m_inputWraps;
    std::vector<lixteen::wb::MacStatusBadge*>   m_badges;
    std::vector<lixteen::wb::MacToolbarButton*> m_buttons;
};
