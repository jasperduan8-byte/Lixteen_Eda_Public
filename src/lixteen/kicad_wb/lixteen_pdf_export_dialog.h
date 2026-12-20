#pragma once

#include <wx/dialog.h>

#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxCheckBox;
class wxPanel;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

struct SchPdfSheetInfo
{
    std::string page_number;
    std::string sheet_name;
    std::string file_name;
    std::string paper_size;
    bool        is_current = false;
};

struct PcbPdfLayerInfo
{
    int         id = 0;
    std::string canonical;
    std::string label;
    std::string color_hex;
    bool        is_copper = false;
};

struct PcbPdfCompositePageSpec
{
    bool                     checked    = true;
    std::string              title;
    std::vector<std::string> layers;
    bool                     show_ref   = true;
    bool                     show_val   = false;
    bool                     mirror     = false;
    bool                     show_drill = true;
};

struct ProjectPdfExportPlan
{
    bool                                 include_schematic    = true;
    bool                                 include_pcb          = false;
    bool                                 merge_single_pdf     = true;
    bool                                 sch_export_all       = false;
    std::vector<std::string>             sch_page_numbers;
    std::vector<PcbPdfCompositePageSpec> pcb_pages;
    std::filesystem::path                output_path;  // file when single/merged, directory when separate
    bool                                 black_and_white      = false;
    bool                                 plot_frame           = true;
    bool                                 open_folder_after    = true;
};

class LIXTEEN_PDF_EXPORT_DIALOG : public wxDialog
{
public:
    LIXTEEN_PDF_EXPORT_DIALOG(wxWindow*                           aParent,
                              LIXTEEN_WORKBENCH_HOST*             aHost,
                              const std::vector<SchPdfSheetInfo>& aSchSheets,
                              const std::vector<PcbPdfLayerInfo>& aPcbLayers,
                              const std::filesystem::path&        aDefaultDir,
                              const std::string&                  aProjectStem,
                              bool                                aDefaultIncludeSch,
                              bool                                aDefaultIncludePcb,
                              int                                 aInitialTab);

    ProjectPdfExportPlan BuildExportPlan() const;

private:
    class SchSheetListCtrl;
    class PcbCompositeListCtrl;
    class LayerChipsPanel;

    void initDefaultPcbPages();
    void rebuildFilteredSchIndices();
    void syncScopeAndPathUi();
    void syncPcbEditorFromSelected();
    void syncSummaryAndFooter();
    void switchTab(int aTabIdx);
    void onBrowseOutput(wxCommandEvent&);
    std::string summarizeSchSelection() const;

    LIXTEEN_WORKBENCH_HOST*       m_host       = nullptr;
    bool                          m_dark       = false;
    std::filesystem::path         m_defaultDir;
    std::string                   m_projectStem;
    std::vector<SchPdfSheetInfo>  m_schSheets;
    std::vector<PcbPdfLayerInfo>  m_pcbLayers;

    bool                                 m_includeSch      = true;
    bool                                 m_includePcb      = false;
    bool                                 m_mergeSingle     = true;
    bool                                 m_blackAndWhite   = false;
    bool                                 m_schExportAll    = false;  // Default UNCHECKED
    int                                  m_activeTab       = 0;
    std::unordered_set<std::string>      m_selectedSchPages;
    std::vector<size_t>                  m_filteredSchIdx;
    int                                  m_schAnchorVisRow = 0;

    std::vector<PcbPdfCompositePageSpec> m_pcbPages;
    int                                  m_selectedPcbPage = 0;

    class MacStatusBadge*      m_headerBadge    = nullptr;
    wxCheckBox*                m_cbIncludeSch   = nullptr;
    wxCheckBox*                m_cbIncludePcb   = nullptr;
    class MacSegmentedControl* m_mergeSeg       = nullptr;
    wxStaticText*              m_pathLabel      = nullptr;
    wxTextCtrl*                m_pathInput      = nullptr;
    class MacToolbarButton*    m_browseBtn      = nullptr;
    class MacSegmentedControl* m_colorSeg       = nullptr;
    wxCheckBox*                m_cbFrame        = nullptr;
    wxCheckBox*                m_cbOpenDir      = nullptr;
    class MacSegmentedControl* m_tabSeg         = nullptr;

    wxPanel*                   m_schPanel       = nullptr;
    wxCheckBox*                m_cbSchAllPages  = nullptr;
    class MacToolbarButton*    m_btnSchAll      = nullptr;
    class MacToolbarButton*    m_btnSchCur      = nullptr;
    class MacToolbarButton*    m_btnSchInv      = nullptr;
    class MacToolbarButton*    m_btnSchClear    = nullptr;
    wxTextCtrl*                m_schSearchCtrl  = nullptr;
    SchSheetListCtrl*          m_schList        = nullptr;

    wxPanel*                   m_pcbPanel       = nullptr;
    class MacToolbarButton*    m_btnAddPcbPage  = nullptr;
    PcbCompositeListCtrl*      m_pcbList        = nullptr;
    wxTextCtrl*                m_pcbTitleInput  = nullptr;
    class MacToolbarButton*    m_btnDelPcbPage  = nullptr;
    LayerChipsPanel*           m_layerChips     = nullptr;
    wxCheckBox*                m_cbPcbRef       = nullptr;
    wxCheckBox*                m_cbPcbVal       = nullptr;
    wxCheckBox*                m_cbPcbMirror    = nullptr;
    wxCheckBox*                m_cbPcbDrill     = nullptr;

    wxStaticText*              m_footerHint     = nullptr;
    class MacToolbarButton*    m_exportBtn      = nullptr;
    class MacToolbarButton*    m_cancelBtn      = nullptr;
};

}  // namespace lixteen::wb
