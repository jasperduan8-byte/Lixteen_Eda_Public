#pragma once

#include <dialog_shim.h>

class PCB_EDIT_FRAME;
class wxButton;
class wxCheckBox;
class wxChoice;
class wxSlider;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::pcb_ui
{

// Modern Sequoia Page Size & Adaptive Title Block Studio dialog for Pcbnew.
// Provides 1:1 parity with Schematic's Title Block Studio plus PCB-specific board-silhouette
// preview, anti-collision alert, one-click ISO auto-fit, drawing-sheet visibility toggle,
// and one-click sync from the paired Schematic title block.
class LIXTEEN_PCB_TITLEBLOCK_DIALOG : public DIALOG_SHIM
{
public:
    explicit LIXTEEN_PCB_TITLEBLOCK_DIALOG( PCB_EDIT_FRAME* aFrame );
    ~LIXTEEN_PCB_TITLEBLOCK_DIALOG() override = default;

    bool ApplyToFrame();

private:
    class PreviewCanvas;

    void loadInitialState();
    void refreshLivePreview();
    void updateCustomSizeEnabled();
    void onAutoFitToBoard();
    void onSyncFromSchematic();
    void onResetAutoFields();
    void onBrowseWksFile();
    void onUseBuiltinAdaptive();
    void onInsertNowTimestamp();

    PCB_EDIT_FRAME* m_frame          = nullptr;
    PreviewCanvas*  m_preview        = nullptr;

    wxChoice*       m_paperChoice    = nullptr;
    wxChoice*       m_orientChoice   = nullptr;
    wxTextCtrl*     m_customWCtrl    = nullptr;
    wxTextCtrl*     m_customHCtrl    = nullptr;
    wxChoice*       m_styleChoice    = nullptr;
    wxChoice*       m_langChoice     = nullptr;
    wxSlider*       m_scaleSlider    = nullptr;
    wxStaticText*   m_scaleLbl       = nullptr;
    wxCheckBox*     m_showFrameChk   = nullptr;
    wxCheckBox*     m_zonesChk       = nullptr;
    wxCheckBox*     m_autoScaleChk   = nullptr;
    wxTextCtrl*     m_wksPathCtrl    = nullptr;

    wxTextCtrl*     m_sheetTitleCtrl = nullptr;
    wxChoice*       m_dateModeChoice = nullptr;
    wxTextCtrl*     m_dateCtrl       = nullptr;

    wxTextCtrl*     m_projectCtrl    = nullptr;
    wxTextCtrl*     m_companyCtrl    = nullptr;
    wxTextCtrl*     m_revCtrl        = nullptr;
    wxTextCtrl*     m_authorCtrl     = nullptr;
    wxTextCtrl*     m_reviewerCtrl   = nullptr;
    wxTextCtrl*     m_notesCtrl      = nullptr;
    wxCheckBox*     m_rememberDefChk = nullptr;

    wxString        m_autoSheetTitle;
    wxString        m_autoProjectName;
    wxString        m_autoRevision;
    wxString        m_autoAuthor;

    bool            m_hasBoardBox    = false;
    double          m_boardMinXMm    = 0.0;
    double          m_boardMinYMm    = 0.0;
    double          m_boardMaxXMm    = 0.0;
    double          m_boardMaxYMm    = 0.0;
    double          m_pendingShiftX  = 0.0;
    double          m_pendingShiftY  = 0.0;
    bool            m_syncingUi      = false;
};

}  // namespace lixteen::pcb_ui
