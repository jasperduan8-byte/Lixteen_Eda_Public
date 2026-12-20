#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/library/symbol_table_wizard.h"

#include <wx/dialog.h>

#include <filesystem>
#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class SymbolLivePreviewCanvas;
class TabularPinsListBox;

class LIXTEEN_SYMBOL_WIZARD_DIALOG : public wxDialog
{
public:
    LIXTEEN_SYMBOL_WIZARD_DIALOG(wxWindow*               aParent,
                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                 const std::string&      aInitialPreset = "mcu_32");
    ~LIXTEEN_SYMBOL_WIZARD_DIALOG() override = default;

    // Result accessors after wxID_OK
    std::string                  GetCreatedSymbolLibId() const { return m_createdSymLibId; }
    std::string                  GetCreatedPartId() const { return m_createdPartId; }
    const std::filesystem::path& GetCreatedSymLibPath() const { return m_createdSymLibPath; }

    // Programmatic automation helpers for M9.1 E2E verification
    void LoadPreset(const std::string& aPresetId);
    bool PastePinTableText(const std::string& aRawText, bool aAutoGroupNow = true);
    void TriggerAutoGroup();
    void SetMetadata(const std::string& aSymName,
                     const std::string& aPrefix,
                     const std::string& aValue,
                     const std::string& aFootprintFpid,
                     const std::string& aMpn,
                     const std::string& aLcsc,
                     const std::string& aManufacturer);
    std::size_t GetPinCount() const { return m_pins.size(); }
    int         GetDetectedDiffPairCount() const { return m_previewGeom.diff_pair_count; }
    bool        TriggerGenerateAndSave(bool aWriteToProjectLib = true,
                                       bool aPlaceOnSchematic  = false,
                                       std::string* aOutErr    = nullptr);

private:
    friend class TabularPinsListBox;

    void applyTheme(bool aDark);
    void loadSpecIntoUi(const library::SymbolTableSpec& aSpec);
    library::SymbolTableSpec collectSpecFromUi() const;
    void refreshPinListAndPreview();
    void setStatus(const wxString& aMsg, bool aWarn = false);
    void importFromClipboard();
    void pickFootprintForSymbol();
    void openIpcFootprintWizardForSymbol();

    LIXTEEN_WORKBENCH_HOST*          m_host = nullptr;
    bool                             m_dark = true;
    bool                             m_updatingUi = false;
    int                              m_targetLibMode = 0;  // 0=Project lib, 1=User global lib
    library::PinArrangementStyle     m_arrangeStyle = library::PinArrangementStyle::PowerTopGndBottom;
    std::vector<library::TabularPinRow> m_pins;
    library::SymbolPreviewGeometry   m_previewGeom;

    std::string                      m_createdSymLibId;
    std::string                      m_createdPartId;
    std::filesystem::path            m_createdSymLibPath;

    // Header
    wxStaticText*                    m_titleLbl   = nullptr;
    wxStaticText*                    m_subLbl     = nullptr;
    MacStatusBadge*                  m_pinBadge   = nullptr;
    MacStatusBadge*                  m_diffBadge  = nullptr;

    // Left panel
    MacCardPanel*                    m_metaCard   = nullptr;
    MacCardPanel*                    m_pasteCard  = nullptr;
    MacCardPanel*                    m_tableCard  = nullptr;
    std::vector<MacCardPanel*>       m_inputShells;

    wxTextCtrl*                      m_symNameCtrl  = nullptr;
    wxTextCtrl*                      m_prefixCtrl   = nullptr;
    wxTextCtrl*                      m_valueCtrl    = nullptr;
    wxTextCtrl*                      m_fpCtrl       = nullptr;
    wxTextCtrl*                      m_mpnCtrl      = nullptr;
    wxTextCtrl*                      m_lcscCtrl     = nullptr;
    wxTextCtrl*                      m_mfrCtrl      = nullptr;
    wxTextCtrl*                      m_dsCtrl       = nullptr;
    MacToolbarButton*                m_pickFpBtn    = nullptr;
    MacToolbarButton*                m_ipcFpBtn     = nullptr;

    std::vector<MacToolbarButton*>   m_presetBtns;
    MacToolbarButton*                m_pasteClipBtn = nullptr;
    MacToolbarButton*                m_parseBtn     = nullptr;
    MacToolbarButton*                m_autoGroupBtn = nullptr;
    MacSegmentedControl*             m_styleSeg     = nullptr;
    MacSegmentedControl*             m_targetSeg    = nullptr;
    wxTextCtrl*                      m_csvCtrl      = nullptr;
    TabularPinsListBox*              m_pinListBox   = nullptr;

    // Right panel
    MacCardPanel*                    m_previewCard   = nullptr;
    SymbolLivePreviewCanvas*         m_previewCanvas = nullptr;
    MacCardPanel*                    m_summaryCard   = nullptr;
    wxStaticText*                    m_summaryLbl    = nullptr;

    // Footer
    wxStaticText*                    m_statusLbl     = nullptr;
    MacToolbarButton*                m_cancelBtn     = nullptr;
    MacToolbarButton*                m_saveAndPlaceBtn = nullptr;
    MacToolbarButton*                m_saveBtn       = nullptr;
};

}  // namespace lixteen::wb
