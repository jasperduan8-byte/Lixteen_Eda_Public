#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/datasheet_ai_builder.h"

#include <wx/dialog.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;
class wxPanel;

namespace lixteen::wb
{

class DatasheetSymbolPreviewCanvas;
class DatasheetFpPreviewCanvas;

/// Apple-styled dialog for importing a PDF/URL component datasheet, running AI structured extraction,
/// previewing deterministic functional-topology/multi-unit Symbol + IPC-7351 Footprint (N/_HD) + 3D STEP/VRML,
/// and committing all unified assets into the local Lixteen library.
class LIXTEEN_DATASHEET_AI_DIALOG : public wxDialog
{
public:
    LIXTEEN_DATASHEET_AI_DIALOG(wxWindow*               aParent,
                                LIXTEEN_WORKBENCH_HOST* aHost,
                                const std::string&      aInitialSource = {});
    ~LIXTEEN_DATASHEET_AI_DIALOG() override;

    std::string GetSavedPartId() const { return m_savedPartId; }
    std::string GetSavedFootprintFpid() const { return m_savedFpFpid; }

private:
    void applyTheme();
    void setStatus(const wxString& aMsg, bool aWarn = false);
    void setBusyUi(bool aBusy);
    void joinWorker();

    void onBrowsePdf();
    void onRunAiExtraction();
    void onPasteJsonOffline();
    void onExtractionFinished(const library::DatasheetAiExtractedSpec& aSpec, const std::string& aNote);
    void rebuildDeterministicPreviewFromForm();
    void updatePreviewPanels();
    void updatePreviewTabVisibility();
    void onCommitBuild();

    LIXTEEN_WORKBENCH_HOST* m_host      = nullptr;
    LIXTEEN_THEME_MODE      m_themeMode = LIXTEEN_THEME_MODE::DARK;

    std::shared_ptr<UiAliveState> m_uiAlive = std::make_shared<UiAliveState>();
    std::atomic<bool>             m_busy{false};
    std::thread                   m_worker;

    std::filesystem::path             m_sourcePdfPath;
    library::DatasheetAiExtractedSpec m_extracted;
    library::DatasheetAiBuildResult   m_build;
    int                               m_previewTab     = 0;  // 0=Symbol, 1=Footprint, 2=JSON/DFM
    int                               m_activeUnit     = 1;
    bool                              m_previewHdMode  = false;
    bool                              m_genHdCompanion = true;
    bool                              m_gen3dModels    = true;
    bool                              m_reuseExisting  = true;

    std::string m_savedPartId;
    std::string m_savedFpFpid;

    // UI widgets
    wxStaticText*                 m_titleLbl       = nullptr;
    wxStaticText*                 m_subtitleLbl    = nullptr;
    MacCardPanel*                 m_srcCard        = nullptr;
    wxTextCtrl*                   m_srcCtrl        = nullptr;
    MacToolbarButton*             m_browseBtn      = nullptr;
    wxTextCtrl*                   m_hintCtrl       = nullptr;
    MacToolbarButton*             m_aiExtractBtn   = nullptr;
    MacToolbarButton*             m_pasteJsonBtn   = nullptr;

    MacCardPanel*                 m_formCard       = nullptr;
    wxTextCtrl*                   m_mpnCtrl        = nullptr;
    wxTextCtrl*                   m_mfrCtrl        = nullptr;
    wxTextCtrl*                   m_catCtrl        = nullptr;
    wxTextCtrl*                   m_symNameCtrl    = nullptr;
    wxTextCtrl*                   m_fpNameCtrl     = nullptr;
    wxTextCtrl*                   m_specsCtrl      = nullptr;
    wxTextCtrl*                   m_purchaseCtrl   = nullptr;
    wxTextCtrl*                   m_pinsCtrl       = nullptr;
    wxTextCtrl*                   m_pitchCtrl      = nullptr;
    wxTextCtrl*                   m_bodyWCtrl      = nullptr;
    wxTextCtrl*                   m_bodyHCtrl      = nullptr;
    wxTextCtrl*                   m_bodyZCtrl      = nullptr;
    wxTextCtrl*                   m_epCtrl         = nullptr;
    MacToolbarButton*             m_recalcBtn      = nullptr;
    MacToolbarButton*             m_hdToggleBtn    = nullptr;
    MacToolbarButton*             m_3dToggleBtn    = nullptr;
    MacToolbarButton*             m_reuseToggleBtn = nullptr;

    MacCardPanel*                 m_previewCard    = nullptr;
    MacSegmentedControl*          m_previewTabs    = nullptr;
    MacStatusBadge*               m_checkBadge     = nullptr;
    wxPanel*                      m_unitBarPanel   = nullptr;
    wxBoxSizer*                   m_unitBarSizer   = nullptr;
    std::vector<MacToolbarButton*> m_unitBtns;
    MacToolbarButton*             m_fpDensityPreviewBtn = nullptr;
    DatasheetSymbolPreviewCanvas* m_symCanvas      = nullptr;
    DatasheetFpPreviewCanvas*     m_fpCanvas       = nullptr;
    wxTextCtrl*                   m_diagTextCtrl   = nullptr;

    wxStaticText*                 m_statusLbl      = nullptr;
    MacToolbarButton*             m_commitBtn      = nullptr;
    MacToolbarButton*             m_cancelBtn      = nullptr;
};

}  // namespace lixteen::wb
