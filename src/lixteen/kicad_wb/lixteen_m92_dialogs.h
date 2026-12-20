#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/cad/efficiency_ops.h"
#include "lixteen/library/parts_database.h"
#include <lixteen_library_bridge.h>

#include <wx/dialog.h>

#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class QuickSwapCandidateListBox;
class ProjectPartAuditListBox;
class DxfOutlinePreviewCanvas;

/**
 * M9.2 Zero-Legacy 3-Theme Quick Footprint & LCSC Swap Dialog (triggered by
 * double-clicking a schematic symbol or pressing Alt+Q). Updates fields in-place
 * without deleting/re-instantiating the symbol, preserving 100% of connected wires.
 */
class LIXTEEN_QUICK_PART_SWAP_DIALOG : public wxDialog
{
public:
    LIXTEEN_QUICK_PART_SWAP_DIALOG(wxWindow*                    aParent,
                                   LIXTEEN_WORKBENCH_HOST*      aHost,
                                   LixteenQuickPartSwapPayload& aPayload,
                                   const std::string&           aBatchTitleOverride = {});
    ~LIXTEEN_QUICK_PART_SWAP_DIALOG() override = default;

    const LixteenQuickPartSwapPayload& GetPayload() const { return m_payload; }
    bool ShouldOpenFullProperties() const { return m_openFullProperties; }

    // Programmatic helpers for automated verification
    void SetQuickPackagePill(const std::string& aCode);
    void ApplyCurrentEditsToPayload();
    size_t CandidateCount() const { return m_candidates.size(); }

private:
    void applyTheme(bool aDark);
    void setFilterCategoryIndex(int aIdx);
    void setFilterVoltModeIndex(int aIdx);
    void syncFiltersFromCurrentFields(bool aAllowOverrideUserFilters);
    void refreshCandidates();
    void applyCandidateRow(size_t aRow, bool aConfirmAndClose = false);
    void buildQuickPackagePills();
    void applyQuickPackageCode(const std::string& aPkgCode);

    LIXTEEN_WORKBENCH_HOST*              m_host = nullptr;
    LixteenQuickPartSwapPayload          m_payload;
    std::string                          m_batchTitleOverride;
    bool                                 m_dark = true;
    bool                                 m_writeback = false;
    bool                                 m_openFullProperties = false;
    bool                                 m_syncingFilters = false;
    std::vector<library::PartRecord>     m_candidates;

    wxStaticText*                        m_titleLbl         = nullptr;
    wxStaticText*                        m_subLbl           = nullptr;
    MacStatusBadge*                      m_wireBadge        = nullptr;
    MacCardPanel*                        m_pkgCard          = nullptr;
    std::vector<MacToolbarButton*>       m_pkgPillBtns;
    MacToolbarButton*                    m_pickFpBtn        = nullptr;
    MacCardPanel*                        m_fieldsCard       = nullptr;
    wxTextCtrl*                          m_valCtrl          = nullptr;
    wxTextCtrl*                          m_fpCtrl           = nullptr;
    wxTextCtrl*                          m_lcscCtrl         = nullptr;
    wxTextCtrl*                          m_mpnCtrl          = nullptr;
    wxTextCtrl*                          m_mfrCtrl          = nullptr;
    wxTextCtrl*                          m_specsCtrl        = nullptr;
    MacCardPanel*                        m_candCard         = nullptr;
    MacToolbarButton*                    m_fltCatBtn        = nullptr;
    int                                  m_fltCatIdx        = 0;
    wxTextCtrl*                          m_fltValCtrl       = nullptr;
    wxTextCtrl*                          m_fltPkgCtrl       = nullptr;
    MacToolbarButton*                    m_fltVoltModeBtn   = nullptr;
    int                                  m_fltVoltModeIdx   = 0;
    wxTextCtrl*                          m_fltVoltCtrl      = nullptr;
    wxTextCtrl*                          m_fltSpecCtrl      = nullptr;
    wxTextCtrl*                          m_candSearchCtrl   = nullptr;
    MacToolbarButton*                    m_resetFltBtn      = nullptr;
    MacToolbarButton*                    m_relaxFltBtn      = nullptr;
    wxStaticText*                        m_fltSummaryLbl    = nullptr;
    QuickSwapCandidateListBox*           m_candList         = nullptr;
    MacToolbarButton*                    m_writebackBtn     = nullptr;
    MacToolbarButton*                    m_fullPropsBtn     = nullptr;
    MacToolbarButton*                    m_cancelBtn        = nullptr;
    MacToolbarButton*                    m_applyBtn         = nullptr;
    wxStaticText*                        m_statusLbl        = nullptr;
};

/**
 * Project-Wide Schematic Quick Replace & Parameter Consistency Manager
 * (triggered from Project Tree right-click -> "快速替换与参数一致性管理...").
 * Lists all components whose Value / Footprint / Voltage / Dielectric / Specs
 * conflict with their bound library part (or lack LCSC/Footprint), supports
 * grouping by Value+Footprint, smart parameter-aware batch replacement, 1-click
 * auto-rematch, and schematic jump-to-locate.
 */
class LIXTEEN_PROJECT_PART_AUDIT_DIALOG : public wxDialog
{
public:
    enum class IssueKind : int
    {
        Synced   = 0,
        Missing  = 1,
        Differs  = 2,
        Conflict = 3,
    };

    struct AuditItem
    {
        std::string uuid;
        std::string ref;
        std::string sheet_name;
        std::string lib_id;
        int         pin_count = 2;
        std::string value;
        std::string footprint;
        std::string lcsc_part;
        std::string mpn;
        std::string manufacturer;
        std::string specs;
        std::string part_id;
        IssueKind   issue_kind = IssueKind::Synced;
        std::string status_badge;
        std::string reason_detail;
        std::string recommended_part_id;
        std::string recommended_label;
    };

    struct DisplayRow
    {
        bool                 checked = false;
        std::vector<size_t>  item_indices;  ///< Indices into m_allItems (1 item when ungrouped, >=1 when grouped)
        std::string          refs_summary;
        std::string          value;
        std::string          footprint;
        std::string          lcsc_mpn;
        IssueKind            issue_kind = IssueKind::Synced;
        std::string          status_badge;
        std::string          reason_detail;
        std::string          recommended_part_id;
    };

    LIXTEEN_PROJECT_PART_AUDIT_DIALOG(wxWindow*               aParent,
                                      LIXTEEN_WORKBENCH_HOST* aHost,
                                      bool                    aOnlyInconsistentDefault = true);
    ~LIXTEEN_PROJECT_PART_AUDIT_DIALOG() override = default;

private:
    void applyTheme(bool aDark);
    void reloadFromSchematic();
    void rebuildVisibleRows();
    void toggleRowChecked(size_t aRow);
    void openSmartSwapForSelected(bool aUseFocusedRowIfNoneChecked);
    void autoRematchRecommended();
    void locateFocusedRow();

    LIXTEEN_WORKBENCH_HOST*  m_host            = nullptr;
    bool                     m_dark            = true;
    int                      m_filterTab       = 0;     ///< 0=异常不一致, 1=耐压/参数冲突, 2=缺封装/料号, 3=全部器件
    bool                     m_groupByValPkg   = true;
    std::vector<AuditItem>   m_allItems;
    std::vector<DisplayRow>  m_visibleRows;

    wxStaticText*            m_titleLbl        = nullptr;
    wxStaticText*            m_subLbl          = nullptr;
    MacStatusBadge*          m_summaryBadge    = nullptr;
    MacCardPanel*            m_toolbarCard     = nullptr;
    MacSegmentedControl*     m_filterSeg       = nullptr;
    MacToolbarButton*        m_groupToggleBtn  = nullptr;
    wxTextCtrl*              m_searchCtrl      = nullptr;
    MacToolbarButton*        m_selectAllBtn    = nullptr;
    MacToolbarButton*        m_clearSelBtn     = nullptr;
    MacCardPanel*            m_listCard        = nullptr;
    ProjectPartAuditListBox* m_listBox         = nullptr;
    wxStaticText*            m_statusLbl       = nullptr;
    MacToolbarButton*        m_locateBtn       = nullptr;
    MacToolbarButton*        m_autoMatchBtn    = nullptr;
    MacToolbarButton*        m_smartSwapBtn    = nullptr;
    MacToolbarButton*        m_refreshBtn      = nullptr;
    MacToolbarButton*        m_closeBtn        = nullptr;
};

/**
 * M9.2 Zero-Legacy 3-Theme Custom Sequential Pin Stubs & Bus Label Dialog
 * (Ctrl+Alt+B / schematic context menu).
 */
class LIXTEEN_PIN_STUB_DIALOG : public wxDialog
{
public:
    LIXTEEN_PIN_STUB_DIALOG(wxWindow*                 aParent,
                            LIXTEEN_WORKBENCH_HOST*   aHost,
                            LixteenPinStubWizardSpec& aSpec);
    ~LIXTEEN_PIN_STUB_DIALOG() override = default;

    const LixteenPinStubWizardSpec& GetSpec() const { return m_spec; }
    void ApplyControlsToSpec();

private:
    void applyTheme(bool aDark);
    void updatePatternPreview();

    LIXTEEN_WORKBENCH_HOST*  m_host = nullptr;
    LixteenPinStubWizardSpec m_spec;
    bool                     m_dark = true;

    wxStaticText*            m_titleLbl     = nullptr;
    wxStaticText*            m_subLbl       = nullptr;
    MacCardPanel*            m_mainCard     = nullptr;
    wxTextCtrl*              m_patternCtrl  = nullptr;
    wxStaticText*            m_previewLbl   = nullptr;
    std::vector<MacToolbarButton*> m_presetBtns;
    MacSegmentedControl*     m_sideSeg      = nullptr;
    MacSegmentedControl*     m_lenSeg       = nullptr;
    MacToolbarButton*        m_skipPwrBtn   = nullptr;
    MacToolbarButton*        m_busSpineBtn  = nullptr;
    MacToolbarButton*        m_cancelBtn    = nullptr;
    MacToolbarButton*        m_applyBtn     = nullptr;
};

/**
 * M9.2 Zero-Legacy 3-Theme Non-Orthogonal DXF Board Outline Import &
 * Precision Origin Alignment Dialog (Ctrl+Shift+O / PCB Edge.Cuts menu).
 */
class LIXTEEN_DXF_OUTLINE_DIALOG : public wxDialog
{
public:
    LIXTEEN_DXF_OUTLINE_DIALOG(wxWindow*                    aParent,
                               LIXTEEN_WORKBENCH_HOST*      aHost,
                               LixteenDxfOutlineDialogSpec& aSpec);
    ~LIXTEEN_DXF_OUTLINE_DIALOG() override = default;

    const LixteenDxfOutlineDialogSpec& GetSpec() const { return m_spec; }
    const cad::BoardOutlineChainAndOriginResult& GetLastAnalysis() const { return m_analysis; }

    // Programmatic helpers for automated verification
    bool LoadDxfPathForPreview(const std::string& aPathUtf8);
    void SetOriginAnchorMode(int aAnchorIdx);
    void ApplyControlsToSpec();

private:
    void applyTheme(bool aDark);
    void reloadOutlinePreview();
    void updateReadout();

    LIXTEEN_WORKBENCH_HOST*              m_host = nullptr;
    LixteenDxfOutlineDialogSpec          m_spec;
    bool                                 m_dark = true;
    std::vector<cad::OutlinePrimitive2D> m_previewPrims;
    cad::BoardOutlineChainAndOriginResult m_analysis;

    wxStaticText*                        m_titleLbl      = nullptr;
    wxStaticText*                        m_subLbl        = nullptr;
    MacStatusBadge*                      m_loopBadge     = nullptr;
    MacCardPanel*                        m_fileCard      = nullptr;
    wxTextCtrl*                          m_pathCtrl      = nullptr;
    MacToolbarButton*                    m_browseBtn     = nullptr;
    MacToolbarButton*                    m_useBoardBtn   = nullptr;
    MacSegmentedControl*                 m_unitSeg       = nullptr;
    wxTextCtrl*                          m_tolCtrl       = nullptr;
    wxTextCtrl*                          m_lineWCtrl     = nullptr;
    MacToolbarButton*                    m_replaceBtn    = nullptr;
    MacCardPanel*                        m_originCard    = nullptr;
    MacSegmentedControl*                 m_anchorSeg     = nullptr;
    MacSegmentedControl*                 m_actionModeSeg = nullptr;
    wxTextCtrl*                          m_targetXCtrl   = nullptr;
    wxTextCtrl*                          m_targetYCtrl   = nullptr;
    MacCardPanel*                        m_previewCard   = nullptr;
    DxfOutlinePreviewCanvas*             m_previewCanvas = nullptr;
    MacCardPanel*                        m_readoutCard   = nullptr;
    wxStaticText*                        m_readoutTitle  = nullptr;
    wxStaticText*                        m_readoutBody   = nullptr;
    wxStaticText*                        m_statusLbl     = nullptr;
    MacToolbarButton*                    m_cancelBtn     = nullptr;
    MacToolbarButton*                    m_applyBtn      = nullptr;
};

}  // namespace lixteen::wb
