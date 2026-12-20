#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_parts_preview_widgets.h"
#include "lixteen/library/project_library_ingestor.h"

#include <wx/dialog.h>

#include <filesystem>
#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class ProjectIngestListBox;

/// AD-grade selective project ingest dialog with live real-vector Symbol + Footprint preview,
/// deterministic LRC summary, editable target category, and opt-in project reference redirection.
class LIXTEEN_PROJECT_LIB_INGEST_DIALOG : public wxDialog
{
public:
    LIXTEEN_PROJECT_LIB_INGEST_DIALOG(wxWindow*                    aParent,
                                      LIXTEEN_WORKBENCH_HOST*      aHost,
                                      const std::filesystem::path& aInitialProjectDir = {});
    ~LIXTEEN_PROJECT_LIB_INGEST_DIALOG() override;

    const library::ProjectIngestCommitSummary& GetCommitSummary() const { return m_commitSummary; }

private:
    friend class ProjectIngestListBox;

    void applyTheme();
    void setStatus(const wxString& aMsg, bool aWarn = false);
    void scanDirectory(const std::filesystem::path& aDir);
    void rebuildFilteredIndices();
    void updateSummaryBadges();
    void loadSelectedRowIntoEditor();
    void openCategoryPickerMenu();
    void openStandardTargetPickerMenu();
    void updateStandardReplaceControls(const library::ProjectIngestItem* aItem);
    void toggleRowSelection(size_t aPlanIndex);
    void onCommitIngest();

    LIXTEEN_WORKBENCH_HOST*             m_host      = nullptr;
    LIXTEEN_THEME_MODE                  m_themeMode = LIXTEEN_THEME_MODE::DARK;
    std::filesystem::path               m_projectDir;
    std::filesystem::path               m_tempPreviewSymPath;
    library::ProjectIngestPlan          m_plan;
    std::vector<std::size_t>            m_filteredIndices;
    int                                 m_filterMode     = 0;  // 0=All, 1=Missing, 2=Diff, 3=Selected
    bool                                m_updatingEditor = false;
    library::ProjectIngestCommitSummary m_commitSummary;

    wxStaticText*            m_titleLbl       = nullptr;
    MacCardPanel*            m_dirCard        = nullptr;
    wxStaticText*            m_dirPathLbl     = nullptr;
    MacToolbarButton*        m_browseDirBtn   = nullptr;
    MacToolbarButton*        m_rescanBtn      = nullptr;

    MacStatusBadge*          m_totalBadge     = nullptr;
    MacStatusBadge*          m_missingBadge   = nullptr;
    MacStatusBadge*          m_diffBadge      = nullptr;
    MacStatusBadge*          m_selectedBadge  = nullptr;
    MacSegmentedControl*     m_filterSeg      = nullptr;
    MacToolbarButton*        m_selMissingBtn  = nullptr;
    MacToolbarButton*        m_selAllBtn      = nullptr;
    MacToolbarButton*        m_selNoneBtn     = nullptr;

    MacCardPanel*            m_listCard       = nullptr;
    wxPanel*                 m_headerBar      = nullptr;
    ProjectIngestListBox*    m_listBox        = nullptr;

    // Right live vector preview & property inspector card
    MacCardPanel*            m_previewCard    = nullptr;
    PartSymbolPreviewCanvas* m_symPreview     = nullptr;
    FootprintPreviewCanvas*  m_fpPreview      = nullptr;
    MacStatusBadge*          m_lrcBadge       = nullptr;
    wxStaticText*            m_editInfoLbl    = nullptr;
    wxTextCtrl*              m_editStdNameCtrl      = nullptr;
    MacToolbarButton*        m_editCatBtn           = nullptr;
    MacSegmentedControl*     m_editModeSeg          = nullptr;
    MacToolbarButton*        m_editStdTargetBtn     = nullptr;
    MacToolbarButton*        m_editSymGraphOnlyBtn  = nullptr;
    wxStaticText*            m_replaceGuardLbl      = nullptr;
    MacToolbarButton*        m_editToggleBtn        = nullptr;

    // Bottom opt-in redirect toggle + actions
    MacToolbarButton*        m_redirectToggleBtn = nullptr;
    wxStaticText*            m_statusLbl      = nullptr;
    MacToolbarButton*        m_commitBtn      = nullptr;
    MacToolbarButton*        m_cancelBtn      = nullptr;
};

}  // namespace lixteen::wb
