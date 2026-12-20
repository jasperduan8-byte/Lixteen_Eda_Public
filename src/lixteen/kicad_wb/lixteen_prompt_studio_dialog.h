#pragma once

#include "lixteen/ai/prompt_merge.h"

#include <wx/dialog.h>

#include <filesystem>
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
 * Built-in Sequoia-styled Markdown Prompt & Rule Studio for Lixteen EDA.
 * Manages both Review Prompts (`prompts/review/`) and MCP Rules/Skills (`prompts/mcp/`),
 * with live editing, Find/Replace, Ctrl+S hot-reload, custom module creation, and
 * visual 3-way diff-merge resolution on software updates.
 */
class LIXTEEN_PROMPT_STUDIO_DIALOG : public wxDialog
{
public:
    LIXTEEN_PROMPT_STUDIO_DIALOG(
        wxWindow*                    aParent,
        lixteen::ai::PromptSuiteKind aInitialSuite = lixteen::ai::PromptSuiteKind::Review,
        LIXTEEN_WORKBENCH_HOST*      aHost         = nullptr);

private:
    std::filesystem::path resolveSuiteUserDir(lixteen::ai::PromptSuiteKind aSuite) const;
    bool                  confirmDiscardOrSaveIfDirty();
    void                  loadSuite(lixteen::ai::PromptSuiteKind aSuite,
                                    const std::string&           aSelectRelPath = {});
    void                  rebuildFileListUi();
    void                  selectFileIndex(int aIndex, bool aPromptIfDirty = true);
    void                  updateHeaderAndMetaUi();
    void                  updateConflictBannerUi();
    void                  setStatusToast(const std::string& aMsg, bool aIsError = false);

    bool                  saveCurrentFile(bool aUpdateBaseToOfficial = false);
    void                  findMatch(bool aBackward = false);
    void                  replaceCurrentOrNext();
    void                  replaceAllMatches();
    void                  createNewModule();
    void                  restoreCurrentToOfficial();
    void                  syncMcpToClients();
    void                  openCurrentFolderInExplorer();
    void                  resolveConflictSmartMerge();
    void                  resolveConflictKeepMine();
    void                  resolveConflictTakeOfficial();
    std::string           promptNewModuleNameDialog();

    LIXTEEN_WORKBENCH_HOST*                  m_host  = nullptr;
    lixteen::ai::PromptSuiteKind             m_suite = lixteen::ai::PromptSuiteKind::Review;
    std::filesystem::path                    m_activeDir;
    std::vector<lixteen::ai::PromptFileEntry> m_entries;
    lixteen::ai::PromptSyncSummary           m_lastSummary;
    int                                      m_selectedIdx     = -1;
    bool                                     m_dirty           = false;
    bool                                     m_suppressTextEvt = false;
    bool                                     m_darkTheme       = true;

    // Header
    lixteen::wb::MacSegmentedControl* m_suiteSeg       = nullptr;
    lixteen::wb::MacStatusBadge*      m_suiteBadge     = nullptr;
    lixteen::wb::MacToolbarButton*    m_openFolderBtn  = nullptr;

    // Left sidebar
    lixteen::wb::MacCardPanel*        m_sidebarCard    = nullptr;
    wxScrolledWindow*                 m_fileListScroll = nullptr;
    lixteen::wb::MacToolbarButton*    m_newModuleBtn   = nullptr;

    // Right editor workspace
    lixteen::wb::MacCardPanel*        m_editorCard     = nullptr;
    wxTextCtrl*                       m_findCtrl       = nullptr;
    wxTextCtrl*                       m_replaceCtrl    = nullptr;
    wxStaticText*                     m_findCountLbl   = nullptr;
    lixteen::wb::MacToolbarButton*    m_saveBtn        = nullptr;
    lixteen::wb::MacToolbarButton*    m_syncMcpBtn     = nullptr;
    lixteen::wb::MacToolbarButton*    m_restoreBtn     = nullptr;

    // Conflict banner
    lixteen::wb::MacCardPanel*        m_conflictCard   = nullptr;
    wxStaticText*                     m_conflictTitle  = nullptr;
    wxTextCtrl*                       m_conflictLocal  = nullptr;
    wxTextCtrl*                       m_conflictOff    = nullptr;

    // Editor & status
    wxStaticText*                     m_filePathLbl    = nullptr;
    wxStaticText*                     m_fileMetaLbl    = nullptr;
    wxTextCtrl*                       m_editorCtrl     = nullptr;
    wxStaticText*                     m_statusLbl      = nullptr;
};
