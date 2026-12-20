#pragma once

#include "lixteen/workspace/git_server_manager.h"

#include <wx/dialog.h>

#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxListBox;
class wxPanel;
class wxScrolledWindow;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{
class MacCardPanel;
class MacSegmentedControl;
class MacStatusBadge;
class MacToolbarButton;
}  // namespace lixteen::wb

/**
 * macOS-styled Server & Git Hub dialog for Lixteen EDA:
 *  - Page 0: Git / Server Projects (clone/pull cache, open project, Git Pull / Commit & Push)
 *  - Page 1: Team Symbol / Footprint / 3D Libraries (sync from Git/SMB & mount to KiCad + PartsDatabase)
 *  - Page 2: Trusted Servers & AI Security Allowlist (HTTP Git / SSH Git / SMB Share / HTTP Docs)
 * Secrets (PAT / passwords) are stored strictly in Win32 Credential Manager, never JSON.
 */
class LIXTEEN_SERVER_GIT_DIALOG : public wxDialog
{
public:
    LIXTEEN_SERVER_GIT_DIALOG(wxWindow*               aParent,
                              LIXTEEN_WORKBENCH_HOST* aHost,
                              bool                    aDarkTheme  = true,
                              int                     aInitialTab = 0);
    ~LIXTEEN_SERVER_GIT_DIALOG() override = default;

    const lixteen::workspace::TrustedSourcesConfig& GetConfig() const { return m_config; }

private:
    void applyTheme(bool aDark);
    void switchTab(int aTabIndex);
    void setStatusBanner(const std::string& aMsg, bool aIsError = false);
    bool persistConfigQuiet(std::string* aOutErr = nullptr);

    // Tab 0 (Projects) helpers
    void reloadProjectList();
    void loadProjectForm(int aRepoVecIdx);
    void addOrUpdateProjectFromForm();
    void clonePullAndOpenSelectedProject();
    void pullSelectedProject();
    void commitPushSelectedProject();
    void deleteSelectedProject(bool aRemoveCache);
    void pickProjectServerMenu();

    // Tab 1 (Team Libraries) helpers
    void reloadLibraryList();
    void loadLibraryForm(int aRepoVecIdx);
    void addOrUpdateLibraryFromForm();
    void syncAndMountSelectedLibrary();
    void syncAllTeamLibraries();
    void deleteSelectedLibrary(bool aRemoveCache);
    void pickLibraryServerMenu();

    // Tab 2 (Trusted Servers & AI Allowlist) helpers
    void reloadServerList();
    void loadServerForm(int aServerIdx);
    void saveOrAddServerFromForm();
    void testSelectedOrFormServer();
    void deleteSelectedServer();
    void clearServerCredClicked();
    void pickServerKindMenu();

    LIXTEEN_WORKBENCH_HOST*                  m_host      = nullptr;
    lixteen::workspace::TrustedSourcesConfig m_config;
    bool                                     m_darkTheme = true;
    int                                      m_activeTab = 0;

    wxPanel*                         m_headerPanel  = nullptr;
    wxStaticText*                    m_titleLbl     = nullptr;
    wxStaticText*                    m_gitEnvBadge  = nullptr;
    lixteen::wb::MacStatusBadge*     m_gitReadyPill = nullptr;
    lixteen::wb::MacSegmentedControl* m_tabBar      = nullptr;
    wxPanel*                         m_pagesHost    = nullptr;
    wxPanel*                         m_projPage     = nullptr;
    wxPanel*                         m_libPage      = nullptr;
    wxPanel*                         m_srvPage      = nullptr;
    wxPanel*                         m_footerPanel  = nullptr;
    wxStaticText*                    m_statusLbl    = nullptr;
    lixteen::wb::MacToolbarButton*   m_closeBtn     = nullptr;

    // Tab 0 UI state (Projects)
    std::vector<int>                 m_projRepoIndices;
    int                              m_selProjRepoIdx = -1;
    wxListBox*                       m_projList       = nullptr;
    lixteen::wb::MacCardPanel*       m_projFormCard   = nullptr;
    wxTextCtrl*                      m_projNameEdit   = nullptr;
    wxTextCtrl*                      m_projRemoteEdit = nullptr;
    wxTextCtrl*                      m_projBranchEdit = nullptr;
    wxTextCtrl*                      m_projCacheEdit  = nullptr;
    wxTextCtrl*                      m_projCommitEdit = nullptr;
    wxStaticText*                    m_projGitStateLbl = nullptr;
    lixteen::wb::MacToolbarButton*   m_projSrvPickBtn  = nullptr;
    lixteen::wb::MacToolbarButton*   m_projAiToggleBtn = nullptr;
    bool                             m_projAiAllow     = true;
    std::string                      m_projServerId;

    // Tab 1 UI state (Team Libraries)
    std::vector<int>                 m_libRepoIndices;
    int                              m_selLibRepoIdx = -1;
    wxListBox*                       m_libList       = nullptr;
    lixteen::wb::MacCardPanel*       m_libFormCard   = nullptr;
    wxTextCtrl*                      m_libNameEdit   = nullptr;
    wxTextCtrl*                      m_libRemoteEdit = nullptr;
    wxTextCtrl*                      m_libBranchEdit = nullptr;
    wxTextCtrl*                      m_libNsEdit     = nullptr;
    wxTextCtrl*                      m_libCacheEdit  = nullptr;
    wxStaticText*                    m_libMountInfoLbl = nullptr;
    lixteen::wb::MacToolbarButton*   m_libSrvPickBtn   = nullptr;
    lixteen::wb::MacToolbarButton*   m_libMountToggle  = nullptr;
    lixteen::wb::MacToolbarButton*   m_libAiToggle     = nullptr;
    bool                             m_libMountEnabled = true;
    bool                             m_libAiAllow      = true;
    std::string                      m_libServerId;

    // Tab 2 UI state (Trusted Servers)
    int                              m_selServerIdx    = -1;
    lixteen::workspace::ServerKind   m_srvKindVal      = lixteen::workspace::ServerKind::GitHttp;
    bool                             m_srvEnabledVal   = true;
    bool                             m_srvAiAllowVal   = true;
    bool                             m_srvStrictSshVal = true;
    wxListBox*                       m_srvList         = nullptr;
    lixteen::wb::MacCardPanel*       m_srvFormCard     = nullptr;
    lixteen::wb::MacToolbarButton*   m_srvKindBtn      = nullptr;
    wxTextCtrl*                      m_srvNameEdit     = nullptr;
    wxTextCtrl*                      m_srvUrlEdit      = nullptr;
    wxTextCtrl*                      m_srvUserEdit     = nullptr;
    wxTextCtrl*                      m_srvTokenEdit    = nullptr;
    wxTextCtrl*                      m_srvSshKeyEdit   = nullptr;
    wxStaticText*                    m_srvCredStateLbl = nullptr;
    lixteen::wb::MacToolbarButton*   m_srvBrowseBtn    = nullptr;
    lixteen::wb::MacToolbarButton*   m_srvBrowseKeyBtn = nullptr;
    lixteen::wb::MacToolbarButton*   m_srvStrictBtn    = nullptr;
    lixteen::wb::MacToolbarButton*   m_srvAiToggleBtn  = nullptr;
    lixteen::wb::MacToolbarButton*   m_srvEnableBtn    = nullptr;

    std::vector<lixteen::wb::MacCardPanel*>     m_cards;
    std::vector<lixteen::wb::MacStatusBadge*>   m_badges;
    std::vector<lixteen::wb::MacToolbarButton*> m_buttons;
};
