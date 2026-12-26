#pragma once

#include "lixteen/ai/ai_check_engine.h"

#include <widgets/panel_notebook_base.h>

#include <string>
#include <vector>

class wxBoxSizer;
class wxControl;
class wxGridSizer;
class wxPanel;
class wxScrolledWindow;
class wxStaticText;
class LIXTEEN_WORKBENCH_HOST;
class RecentProjectsVList;

namespace lixteen::wb
{
class LixteenTopbarAvatarButton;
class MacCardPanel;
class MacStatusBadge;
class MacToolbarButton;
}  // namespace lixteen::wb

/**
 * macOS-inspired single-window Bento Home Hub mounted on center page 0 ("欢迎页").
 * Replaces legacy rectangular Win32 StaticBoxes/Buttons with responsive Bento cards,
 * vector action pills, format badges, recent project launcher, and AI readiness telemetry.
 */
class LIXTEEN_WELCOME_PANEL : public PANEL_NOTEBOOK_BASE
{
public:
    LIXTEEN_WELCOME_PANEL(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);
    ~LIXTEEN_WELCOME_PANEL() override = default;

    void RefreshWelcomeState();
    void InvalidateAiCache() { m_aiCacheValid = false; }
    void ApplyTheme(bool aDark);
    int  RecentProjectCount() const;
    bool VerifyResponsiveBounds(std::string* aOutDiag = nullptr) const;

private:
    void buildContents();
    void onFirstVisibleIdle(wxIdleEvent& event);
    void reflowResponsiveLayout(bool aForce = false);
    void openSelectedRecentProject();
    void showRecentContextMenu(const wxPoint& aPos);
    void removeRecentRecord(const wxString& path, bool allowUndo);
    void undoRecentRemoval();
    void recycleRecentProject(const wxString& path);
    lixteen::wb::MacToolbarButton* m_undoRecentBtn = nullptr;
    std::vector<wxString> m_beforeRemoval;
    std::vector<wxString> m_afterRemoval;
    bool m_recycling = false;

    LIXTEEN_WORKBENCH_HOST*                      m_host               = nullptr;
    wxScrolledWindow*                            m_scroll             = nullptr;
    wxBoxSizer*                                  m_pageSizer          = nullptr;
    wxGridSizer*                                 m_colsSizer          = nullptr;
    wxBoxSizer*                                  m_leftCol            = nullptr;
    wxBoxSizer*                                  m_rightCol           = nullptr;
    wxControl*                                   m_brandBadge         = nullptr;
    wxStaticText*                                m_titleText          = nullptr;
    wxStaticText*                                m_subtitleText       = nullptr;
    wxPanel*                                     m_heroDivider        = nullptr;
    lixteen::wb::MacStatusBadge*                 m_versionBadge       = nullptr;
    lixteen::wb::MacStatusBadge*                 m_dropBadge          = nullptr;
    lixteen::wb::MacStatusBadge*                 m_projectStatusBadge = nullptr;
    lixteen::wb::MacStatusBadge*                 m_recentCountBadge   = nullptr;
    lixteen::wb::MacStatusBadge*                 m_aiKeyBadge         = nullptr;
    lixteen::wb::MacCardPanel*                   m_quickCard          = nullptr;
    lixteen::wb::MacCardPanel*                   m_activeCard         = nullptr;
    lixteen::wb::MacCardPanel*                   m_recentCard         = nullptr;
    lixteen::wb::MacCardPanel*                   m_recentListSlot     = nullptr;
    lixteen::wb::MacCardPanel*                   m_aiCard             = nullptr;
    wxStaticText*                                m_importHint         = nullptr;
    wxStaticText*                                m_activeProjectText  = nullptr;
    lixteen::wb::MacToolbarButton*               m_openSchBtn         = nullptr;
    lixteen::wb::MacToolbarButton*               m_openPcbBtn         = nullptr;
    lixteen::wb::MacToolbarButton*               m_runChecksBtn       = nullptr;
    lixteen::wb::MacToolbarButton*               m_runAiBtn           = nullptr;
    lixteen::wb::MacToolbarButton*               m_helpCenterBtn      = nullptr;
    lixteen::wb::LixteenTopbarAvatarButton*      m_cloudAccountBtn    = nullptr;
    RecentProjectsVList*                         m_recentList         = nullptr;
    lixteen::wb::MacToolbarButton*               m_openRecentBtn      = nullptr;
    wxStaticText*                                m_aiEndpointText     = nullptr;
    wxStaticText*                                m_aiKeyStatusText    = nullptr;
    std::vector<lixteen::wb::MacCardPanel*>      m_cards;
    std::vector<wxStaticText*>                   m_cardTitles;
    std::vector<lixteen::wb::MacStatusBadge*>    m_badges;
    std::vector<lixteen::wb::MacToolbarButton*>  m_buttons;
    std::string                                  m_rawImportHint;
    std::string                                  m_rawAiEndpoint;
    std::string                                  m_rawAiKeyStatus;
    lixteen::ai::AiEndpointConfig                m_cachedAiCfg;
    lixteen::ai::ModelApiKeyStatus               m_cachedKeyStatus  = lixteen::ai::ModelApiKeyStatus::NotStored;
    bool                                         m_cachedHasKey     = false;
    bool                                         m_aiCacheValid     = false;
    bool                                         m_hasStateCache    = false;
    bool                                         m_lastProjectActive = false;
    wxString                                     m_lastProjectPath;
    int                                          m_lastWorkspaceCount = 0;
    int                                          m_lastWorkspaceIdx   = -1;
    std::string                                  m_lastProjectDispName;
    std::vector<wxString>                        m_lastRecentFiles;
    int                                          m_currentCols        = 2;
    int                                          m_lastWrapWidth      = -1;
    bool                                         m_darkTheme          = true;
};
