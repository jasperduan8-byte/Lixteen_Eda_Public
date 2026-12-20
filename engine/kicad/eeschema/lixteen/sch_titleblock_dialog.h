#pragma once

#include <dialog_shim.h>

class SCH_EDIT_FRAME;

namespace lixteen::sch_ui
{

// Modern, instant-open Page Size & Adaptive Title Block Settings dialog for Eeschema.
// Replaces legacy slow/cluttered multi-comment dialog while remaining 100% compatible with
// standard .kicad_sch (title_block ...) fields and custom .kicad_wks templates.
class LIXTEEN_SCH_TITLEBLOCK_DIALOG : public DIALOG_SHIM
{
public:
    explicit LIXTEEN_SCH_TITLEBLOCK_DIALOG( SCH_EDIT_FRAME* aFrame );
    ~LIXTEEN_SCH_TITLEBLOCK_DIALOG() override = default;

    // Applies all selected settings (page size, adaptive title block style/defaults,
    // current sheet fields, optional multi-sheet sync, optional custom .kicad_wks) to aFrame.
    bool ApplyToFrame();

private:
    class PreviewCanvas;

    void loadInitialState();
    void refreshLivePreview();
    void updateCustomSizeEnabled();
    void onResetAutoFields();
    void onBrowseWksFile();
    void onUseBuiltinAdaptive();
    void onInsertNowTimestamp();

    SCH_EDIT_FRAME* m_frame          = nullptr;
    PreviewCanvas*  m_preview        = nullptr;

    wxChoice*       m_paperChoice    = nullptr;
    wxChoice*       m_orientChoice   = nullptr;
    wxTextCtrl*     m_customWCtrl    = nullptr;
    wxTextCtrl*     m_customHCtrl    = nullptr;
    wxChoice*       m_styleChoice    = nullptr;
    wxChoice*       m_langChoice     = nullptr;
    wxCheckBox*     m_zonesChk       = nullptr;
    wxCheckBox*     m_autoScaleChk   = nullptr;
    wxSlider*       m_scaleSlider    = nullptr;
    wxStaticText*   m_scaleLbl       = nullptr;
    wxTextCtrl*     m_wksPathCtrl    = nullptr;
    wxCheckBox*     m_syncPaperChk   = nullptr;

    wxTextCtrl*     m_sheetTitleCtrl = nullptr;
    wxChoice*       m_dateModeChoice = nullptr;
    wxTextCtrl*     m_dateCtrl       = nullptr;

    wxTextCtrl*     m_projectCtrl    = nullptr;
    wxTextCtrl*     m_companyCtrl    = nullptr;
    wxTextCtrl*     m_revCtrl        = nullptr;
    wxTextCtrl*     m_authorCtrl     = nullptr;
    wxTextCtrl*     m_reviewerCtrl   = nullptr;
    wxTextCtrl*     m_notesCtrl      = nullptr;

    wxCheckBox*     m_syncSharedChk  = nullptr;
    wxCheckBox*     m_rememberDefChk = nullptr;

    wxString        m_autoSheetTitle;
    wxString        m_autoProjectName;
    wxString        m_autoRevision;
    wxString        m_autoAuthor;
    wxString        m_pageNumber;
    int             m_pageCount      = 1;
    bool            m_syncingUi      = false;
};

}  // namespace lixteen::sch_ui
