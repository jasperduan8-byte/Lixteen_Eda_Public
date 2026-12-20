#pragma once

#include "lixteen/workbench/workbench_layout.h"

#include <wx/panel.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

class wxBoxSizer;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{
struct LixteenMenuEntry;
class LixteenTopbarAvatarButton;
class MacSegmentedControl;
class MacToolbarButton;
class MacVerticalDivider;
}  // namespace lixteen::wb

/**
 * Clean single-row (44 DIP) unified workbench header toolbar combining
 * document view navigation, split-screen comparison selector, adaptive
 * Welcome / Schematic / PCB hubs, clearly separated Schematic vs PCB settings,
 * and right-aligned Find, ECO Sync, ERC/DRC Check, AI Review, Fab Package,
 * Appearance (Dark / Clear Light / Sage Eye-Care), and Global Settings.
 */
class LIXTEEN_CONTEXT_TOOLBAR : public wxPanel
{
public:
    LIXTEEN_CONTEXT_TOOLBAR(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);

    bool SetDocumentContext(lixteen::workbench::DocumentKind aKind,
                            bool aDeferParentAuiUpdate = false);
    wxWindow* SubBar() const { return m_contextContainer; }
    void ApplyTheme(bool aDark);
    void HandleDpiChanged();
    void SyncChromeState(bool aDeferLayout = false);
    void InvalidateDynamicTooltips()
    {
        m_tooltipsClean = false;
        m_lastTooltipSig.clear();
    }
    std::vector<std::string> CurrentContextActionLabels() const;
    bool IsQuickPartsBarVisible() const;
    std::vector<std::string> QuickPartLabels() const;
    std::vector<std::string> QuickPartCategoryLabels() const;

    bool HasSchematicSettingsButtonVisible() const;
    bool HasPcbSettingsButtonVisible() const;
    bool HasGlobalSettingsButton() const;
    std::vector<std::string> GlobalSettingsMenuLabels() const;
    bool VerifyChildrenWithinWidth() const;
    std::string CheckButtonLabel() const;
    void OpenAppearanceMenu() { showAppearanceMenu(m_appearanceBtn); }
    void OpenAppearanceMenuForTest() { OpenAppearanceMenu(); }

private:
    void rebuildContextSection();
    void updateContextVisibility();
    bool syncSubBarAndQuickPartsVisibility(bool aDeferParentAuiUpdate = false);
    void showWelcomeFootprintLibMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showSchematicLibraryMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showSplitViewMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showSheetMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showQuickCategoryMenu(lixteen::wb::MacToolbarButton* aAnchor, const std::string& aCategoryId);
    void showSchematicToolsMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showSchematicSettingsMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showPcbToolsMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showPcbSettingsMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showSyncEcoMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showCheckVerifyMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showFabExportMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showCrossProbeMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showAppearanceMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void showGlobalSettingsMenu(lixteen::wb::MacToolbarButton* aAnchor);
    void buildGlobalSettingsEntries(std::vector<lixteen::wb::LixteenMenuEntry>& aOut) const;
    void updateResponsiveCompactMode(int aAvailWidthPx, bool aForceRecheck = false);
    void refreshDynamicTooltips();

    LIXTEEN_WORKBENCH_HOST*          m_host        = nullptr;
    lixteen::workbench::DocumentKind m_currentKind = lixteen::workbench::DocumentKind::Welcome;
    bool                             m_darkTheme   = true;

    wxBoxSizer* m_mainSizer        = nullptr;
    wxPanel*    m_topBarPanel      = nullptr;
    wxBoxSizer* m_topRowSizer      = nullptr;
    wxPanel*    m_docNavTray       = nullptr;
    wxBoxSizer* m_docNavOuterSizer = nullptr;
    wxPanel*    m_contextContainer = nullptr;
    wxBoxSizer* m_contextSizer     = nullptr;
    wxBoxSizer* m_ctxOuterSizer    = nullptr;
    wxPanel*    m_engActionTray    = nullptr;
    wxBoxSizer* m_engOuterSizer    = nullptr;
    wxPanel*    m_utilityTray      = nullptr;
    wxBoxSizer* m_utilOuterSizer   = nullptr;
    std::vector<wxPanel*> m_groupTrays;

    // Context panels inside m_contextContainer
    wxPanel*    m_welcomeContextPanel = nullptr;
    wxPanel*    m_schContextPanel     = nullptr;
    wxPanel*    m_quickPartsBar       = nullptr;
    wxBoxSizer* m_quickPartsSizer     = nullptr;
    wxPanel*    m_schToolsPanel       = nullptr;
    wxPanel*    m_pcbContextPanel     = nullptr;

    // Static navigation & right cluster buttons
    lixteen::wb::MacToolbarButton*    m_leftSidebarBtn = nullptr;
    lixteen::wb::MacSegmentedControl* m_viewSegmented  = nullptr;
    lixteen::wb::MacToolbarButton*    m_breadcrumbBtn  = nullptr;
    lixteen::wb::MacToolbarButton*    m_closeDocBtn    = nullptr;
    lixteen::wb::MacToolbarButton*    m_splitViewBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_spotlightBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_syncEcoBtn     = nullptr;
    lixteen::wb::MacToolbarButton*    m_checkBtn       = nullptr;
    lixteen::wb::MacToolbarButton*    m_aiCheckBtn     = nullptr;
    lixteen::wb::MacToolbarButton*    m_fabExportBtn   = nullptr;
    lixteen::wb::MacToolbarButton*    m_crossProbeBtn  = nullptr;
    lixteen::wb::MacToolbarButton*    m_appearanceBtn  = nullptr;
    lixteen::wb::MacToolbarButton*           m_settingsBtn    = nullptr;
    lixteen::wb::LixteenTopbarAvatarButton*  m_accountBtn     = nullptr;
    lixteen::wb::MacToolbarButton*           m_agentBtn       = nullptr;

    // Context-specific buttons
    lixteen::wb::MacToolbarButton* m_schPartsDbBtn    = nullptr;
    lixteen::wb::MacToolbarButton* m_schToolsBtn      = nullptr;
    lixteen::wb::MacToolbarButton* m_schSettingsBtn   = nullptr;
    lixteen::wb::MacToolbarButton* m_schFilterPillBtn = nullptr;
    lixteen::wb::MacToolbarButton* m_pcbStackupBtn    = nullptr;
    lixteen::wb::MacToolbarButton* m_pcbNetPairBtn    = nullptr;
    lixteen::wb::MacToolbarButton* m_pcbUnitBtn       = nullptr;
    lixteen::wb::MacToolbarButton* m_pcbToolsBtn      = nullptr;
    lixteen::wb::MacToolbarButton* m_pcbSettingsBtn   = nullptr;
    lixteen::wb::MacToolbarButton* m_layersPillBtn    = nullptr;
    lixteen::wb::MacToolbarButton* m_filterPillBtn    = nullptr;

    std::vector<lixteen::wb::MacToolbarButton*>   m_staticButtons;
    std::vector<lixteen::wb::MacToolbarButton*>   m_contextButtons;
    std::vector<lixteen::wb::MacToolbarButton*>   m_quickPartButtons;
    std::vector<lixteen::wb::MacVerticalDivider*> m_dividers;
    std::vector<std::string>                      m_contextActionLabels;
    std::vector<std::string>                      m_schActionLabels;
    std::vector<std::string>                      m_pcbActionLabels;
    std::vector<std::string>                      m_quickPartLabels;
    std::vector<std::string>                      m_quickPartCategoryLabels;
    std::string                                   m_lastBreadcrumbText;
    int                                           m_lastBreadcrumbIcon     = -1;
    bool                                          m_lastBreadcrumbDropdown = false;
    bool                                          m_lastBreadcrumbShowDot  = false;
    std::uint32_t                                 m_lastBreadcrumbDotRgba  = 0;
    bool                                          m_hasBreadcrumbCache     = false;
    bool                                          m_contextInitialized     = false;
    bool                                          m_lastQuickPartsPref     = true;
    int                                           m_responsiveCompactTier  = 0;
    bool                                          m_tooltipsClean          = false;
    bool                                          m_pendingTopBarLayout    = false;
    size_t                                        m_lastCheckErrCount      = static_cast<size_t>(-1);
    size_t                                        m_lastCheckWarnCount     = static_cast<size_t>(-1);
    size_t                                        m_lastCheckInfoCount     = static_cast<size_t>(-1);
    lixteen::workbench::DocumentKind              m_lastCheckDocKind       = lixteen::workbench::DocumentKind::Welcome;
    bool                                          m_lastInspectorShown     = false;
    std::array<int, 3>                            m_lastSubPanelWidth{{-1, -1, -1}};
    std::string                                   m_lastTooltipSig;
};
