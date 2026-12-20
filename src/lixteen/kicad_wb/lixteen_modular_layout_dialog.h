#pragma once

#include <lixteen/pcb/modular_layout_engine.h>

#include <wx/dialog.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class wxCheckBox;
class wxCheckListBox;
class wxListBox;
class wxPanel;
class wxSimplebook;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class MacCardPanel;
class MacSegmentedControl;
class MacToolbarButton;

struct ModularDialogContext
{
    int                                      selection_fp_count    = 0;
    int                                      selection_track_count = 0;
    int                                      selection_via_count   = 0;
    int                                      selection_zone_count  = 0;
    double                                   anchor_x_mm           = 100.0;
    double                                   anchor_y_mm           = 80.0;
    double                                   board_center_x_mm     = 100.0;
    double                                   board_center_y_mm     = 80.0;
    bool                                     has_source_template   = false;
    lixteen::pcb::ModularTemplate            source_template;
    std::vector<lixteen::pcb::ModFootprintSnap> board_footprints;
};

struct ModularApplyRequest
{
    lixteen::pcb::ModularTemplate                  tpl;
    std::vector<lixteen::pcb::ModularChannelMatch> matches;
    lixteen::pcb::ModularReuseOptions              options;
    bool                                           also_group_source = false;
    std::vector<std::string>                       source_refs;
};

class LixteenModularLayoutDialog : public wxDialog
{
public:
    using ApplyCallback = std::function<bool(const ModularApplyRequest&, std::string& aStatusMsg)>;

    LixteenModularLayoutDialog(wxWindow*                    aParent,
                               const ModularDialogContext&  aCtx,
                               const std::filesystem::path& aLibraryDir,
                               int                          aInitialTab,
                               ApplyCallback                aOnApply);

private:
    class MiniPreviewCanvas;

    void buildSameBoardTab(wxWindow* aParent);
    void buildLibraryTab(wxWindow* aParent);
    void refreshSameBoardMatches();
    void updateSameBoardPairingSummary();
    void reloadLibraryList();
    void selectLibraryIndex(int aIdx);
    void promptAndSaveSourceToLibrary();
    void onApplySameBoard();
    void onApplyLibraryTemplate();

    ModularDialogContext                       m_ctx;
    std::filesystem::path                      m_libDir;
    ApplyCallback                              m_onApply;
    bool                                       m_dark = true;

    MacSegmentedControl*                       m_tabSeg    = nullptr;
    wxSimplebook*                              m_book      = nullptr;

    // Tab 0: Same-board channel reuse
    wxStaticText*                              m_srcInfoLbl    = nullptr;
    wxCheckListBox*                            m_channelList   = nullptr;
    wxTextCtrl*                                m_pairingDetail = nullptr;
    MacSegmentedControl*                       m_arrangeSeg    = nullptr;
    wxTextCtrl*                                m_gapCtrl       = nullptr;
    MacSegmentedControl*                       m_rotSeg        = nullptr;
    wxCheckBox*                                m_mirrorChk     = nullptr;
    wxCheckBox*                                m_copyTrkChk    = nullptr;
    wxCheckBox*                                m_copyViaChk    = nullptr;
    wxCheckBox*                                m_copyZoneChk   = nullptr;
    wxCheckBox*                                m_syncSilkChk   = nullptr;
    wxCheckBox*                                m_groupChk      = nullptr;
    wxStaticText*                              m_sameStatusLbl = nullptr;
    std::vector<lixteen::pcb::ModularChannelMatch> m_sameMatches;

    // Tab 1: Cross-project library
    wxTextCtrl*                                m_libSearchCtrl = nullptr;
    wxListBox*                                 m_libList       = nullptr;
    MiniPreviewCanvas*                         m_previewCanvas = nullptr;
    wxStaticText*                              m_libMetaLbl    = nullptr;
    wxCheckListBox*                            m_libMatchList  = nullptr;
    MacSegmentedControl*                       m_libArrangeSeg = nullptr;
    wxStaticText*                              m_libStatusLbl  = nullptr;
    std::vector<lixteen::pcb::ModularTemplate> m_allLibTemplates;
    std::vector<lixteen::pcb::ModularTemplate> m_filteredLibTemplates;
    std::vector<lixteen::pcb::ModularChannelMatch> m_libMatches;
    int                                        m_selectedLibIdx = -1;
};

}  // namespace lixteen::wb
