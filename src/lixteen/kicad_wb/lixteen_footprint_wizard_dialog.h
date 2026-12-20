#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/library/ipc7351_wizard.h"

#include <wx/dialog.h>

#include <filesystem>
#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;
class wxScrolledWindow;

namespace lixteen::wb
{

class IpcFootprintPreviewCanvas;

class LIXTEEN_FOOTPRINT_WIZARD_DIALOG : public wxDialog
{
public:
    LIXTEEN_FOOTPRINT_WIZARD_DIALOG(wxWindow*               aParent,
                                    LIXTEEN_WORKBENCH_HOST* aHost,
                                    library::IpcPackageArchetype aInitialArchetype = library::IpcPackageArchetype::QFN_DFN);
    ~LIXTEEN_FOOTPRINT_WIZARD_DIALOG() override = default;

    // Result accessors after wxID_OK
    std::string                  GetCreatedFootprintId() const { return m_createdFpid; }
    std::string                  GetCreatedFootprintName() const { return m_createdFpName; }
    const std::filesystem::path& GetCreatedModPath() const { return m_createdModPath; }
    const std::filesystem::path& GetCreatedStepPath() const { return m_createdStepPath; }

    // Programmatic automation helpers for M9.1 E2E verification
    void SelectArchetype(library::IpcPackageArchetype aArch);
    void SetDensity(library::IpcDensityLevel aDensity);
    void SetParams(const library::IpcFootprintParams& aParams);
    library::IpcFootprintResult GetCurrentComputedResult() const { return m_lastResult; }
    bool TriggerGenerateAndSave(bool aWriteToProjectLib = true, std::string* aOutErr = nullptr);

private:
    void applyTheme(bool aDark);
    void loadParamsIntoControls(const library::IpcFootprintParams& aParams);
    library::IpcFootprintParams readParamsFromControls() const;
    void recomputeAndRefreshPreview();
    void updateContextualFieldVisibility();
    void setStatus(const wxString& aMsg, bool aWarn = false);

    LIXTEEN_WORKBENCH_HOST*       m_host = nullptr;
    bool                          m_dark = true;
    bool                          m_updatingUi = false;
    library::IpcFootprintParams   m_params;
    library::IpcFootprintResult   m_lastResult;
    int                           m_targetLibMode = 0;  // 0=Project lib (if active), 1=User global lib

    std::string                   m_createdFpid;
    std::string                   m_createdFpName;
    std::filesystem::path         m_createdModPath;
    std::filesystem::path         m_createdStepPath;

    // Header
    wxStaticText*                 m_titleLbl = nullptr;
    wxStaticText*                 m_subLbl   = nullptr;
    MacStatusBadge*               m_ipcBadge = nullptr;

    // Left panel
    wxScrolledWindow*             m_leftScroll = nullptr;
    MacCardPanel*                 m_archCard   = nullptr;
    MacCardPanel*                 m_dimsCard   = nullptr;
    MacCardPanel*                 m_extraCard  = nullptr;
    std::vector<MacToolbarButton*> m_archBtns;
    std::vector<MacToolbarButton*> m_irregBtns;
    wxPanel*                      m_irregRowPanel = nullptr;
    MacSegmentedControl*          m_densitySeg = nullptr;
    MacSegmentedControl*          m_revSeg     = nullptr;
    MacSegmentedControl*          m_targetSeg  = nullptr;

    // Input shells (for theme updates)
    std::vector<MacCardPanel*>    m_inputShells;
    wxTextCtrl*                   m_nameCtrl     = nullptr;
    wxTextCtrl*                   m_pinsCtrl     = nullptr;
    wxTextCtrl*                   m_pitchCtrl    = nullptr;
    wxTextCtrl*                   m_bgaRowsCtrl  = nullptr;
    wxTextCtrl*                   m_bgaColsCtrl  = nullptr;
    wxTextCtrl*                   m_bodyWCtrl    = nullptr;
    wxTextCtrl*                   m_bodyHCtrl    = nullptr;
    wxTextCtrl*                   m_bodyZCtrl    = nullptr;
    wxTextCtrl*                   m_spanCtrl     = nullptr;
    wxTextCtrl*                   m_spanTolCtrl  = nullptr;
    wxTextCtrl*                   m_leadLCtrl    = nullptr;
    wxTextCtrl*                   m_leadWCtrl    = nullptr;
    wxTextCtrl*                   m_ovrPadLCtrl  = nullptr;
    wxTextCtrl*                   m_ovrPadWCtrl  = nullptr;
    wxTextCtrl*                   m_maskMargCtrl = nullptr;
    wxTextCtrl*                   m_epWCtrl      = nullptr;
    wxTextCtrl*                   m_epHCtrl      = nullptr;
    wxTextCtrl*                   m_viaGridCtrl  = nullptr;
    MacToolbarButton*             m_epToggleBtn  = nullptr;
    MacToolbarButton*             m_dualRowBtn   = nullptr;
    MacToolbarButton*             m_shieldPegBtn = nullptr;

    // Right panel
    MacCardPanel*                 m_previewCard  = nullptr;
    IpcFootprintPreviewCanvas*    m_previewCanvas = nullptr;
    MacCardPanel*                 m_readoutCard  = nullptr;
    wxStaticText*                 m_resolvedNameLbl = nullptr;
    wxStaticText*                 m_metricsLbl      = nullptr;
    wxStaticText*                 m_warnLbl         = nullptr;

    // Footer
    wxStaticText*                 m_statusLbl  = nullptr;
    MacToolbarButton*             m_resetBtn   = nullptr;
    MacToolbarButton*             m_cancelBtn  = nullptr;
    MacToolbarButton*             m_generateBtn = nullptr;
};

}  // namespace lixteen::wb
