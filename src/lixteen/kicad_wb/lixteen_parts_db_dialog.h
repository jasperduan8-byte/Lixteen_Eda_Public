#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_parts_preview_widgets.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/parts_database.h"

#include <wx/dialog.h>
#include <wx/timer.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;
class wxPanel;
class wxWrapSizer;

namespace lixteen::wb
{

class CategoryTreeListBox;
class GlobalSymbolListBox;
class FootprintListBox;
class PartsListBox;
class SchParamsListBox;

class LIXTEEN_PARTS_DB_DIALOG : public wxDialog
{
public:
    enum class Mode
    {
        Studio = 0,
        FootprintPicker
    };

    struct SchParamRow
    {
        std::string uuid;
        std::string ref;
        std::string sheet_name;
        std::string sheet_path;
        std::string lib_id;
        int         pin_count   = 0;
        bool        is_selected = false;
        std::string value;
        std::string footprint;
        std::string lcsc_part;
        std::string mpn;
        std::string manufacturer;
        std::string package_code;
        std::string specs;
        std::string datasheet_url;
        std::string purchase_url;
        std::string part_id;
        bool        dnp                = false;
        bool        exclude_from_bom   = false;
        bool        dirty              = false;
        bool        has_stale_conflict = false;
        std::string conflict_reason;
    };

    struct CategoryTreeRow
    {
        std::string code;          // "" = All, "__fav__" = Favorites, else category code
        std::string parent_code;
        std::string display_name;
        int         depth        = 0;
        int         part_count   = 0;
        bool        has_children = false;
        bool        expanded     = false;
        bool        is_builtin   = true;
    };

    LIXTEEN_PARTS_DB_DIALOG(wxWindow*               aParent,
                            LIXTEEN_WORKBENCH_HOST* aHost,
                            Mode                    aMode = Mode::Studio,
                            const std::string&      aInitialTabOrFpid = {},
                            const std::string&      aSymbolNetlist = {});
    ~LIXTEEN_PARTS_DB_DIALOG() override;

    std::string GetSelectedFootprintResult() const { return m_pickerResultFpid; }
    bool        WantsNativeFallback() const { return m_pickerFallbackNative; }

    // Programmatic inspection & automation helpers (kept 100% compatible with autotests & host)
    void        SelectMainTab(int aTabIndex);
    void        SelectGlobalLibSubMode(int aMode);  // 0=Global Symbols, 1=Global Footprints
    void        SetFootprintFilter(const std::string& aMount,
                                   const std::string& aFamily,
                                   int                aPinBucketMin,
                                   int                aPinBucketMax,
                                   double             aPitchMm,
                                   const std::string& aQuery);
    void        SetPartFilter(const std::string& aCategory,
                              bool               aBasicOnly,
                              const std::string& aQuery);
    void        SetPartFootprintView3D(bool aEnable3D);
    void        SetPartEditMode(bool aEditMode);
    void        RefreshDatabaseViews();
    void        ApplyWorkbenchTheme(bool aDark)
    {
        if (m_dark != aDark || !m_tabSubtreeThemed[std::clamp(m_activeTab, 0, 2)])
            applyTheme(aDark);
    }
    std::size_t GetVisibleFootprintCount() const { return m_filteredFootprints.size(); }
    std::size_t GetVisiblePartCount() const { return m_filteredParts.size(); }
    std::size_t GetSchematicComponentCount() const { return m_schRows.size(); }
    int         GetPreviewPadCount() const;
    int         TriggerAutoMatchSchematicFromDb();
    int         TriggerForceRematchByValueAndFootprint(bool aSelectedOnly = false);
    bool        ApplySchematicChangesToEditor(bool aSyncToPcb = false);
    int         WritebackDirtyOrSelectedSchematicToDb(bool aAllNonExcluded = false);
    void        SetAutoWritebackToDbEnabled(bool aEnabled);
    bool        IsAutoWritebackToDbEnabled() const { return m_schAutoWritebackToDb; }
    bool        ExportVerifiedSchematicBomCsv(const std::filesystem::path& aCsvPath,
                                              bool                         aJlcpcbFormat = true);
    std::string GetSelectedFootprintId() const;

private:
    friend class CategoryTreeListBox;
    friend class GlobalSymbolListBox;
    friend class FootprintListBox;
    friend class PartsListBox;
    friend class SchParamsListBox;

    void applyTheme(bool aDark);
    void ensureTabSubtreeThemed(int aTabIndex);
    void setStatusMessage(const wxString& aMsg, bool aWarn = false, bool aSuccess = false);
    void showImportSuccessBanner(const wxString& aBadgeText, const wxString& aMsg);
    void joinWorker();

    // Flat top tab synchronization (Studio: 0=器件库, 1=符号库, 2=封装库, 3=工程 BOM)
    void selectVisualTab(int aVisualIndex);
    void syncVisualTabSelection();
    void updateActiveTabLayout();
    void ensureActiveTabPopulated();
    void scheduleSearchRefresh(std::uint32_t aMaskBit, bool aImmediate = false);
    void flushPendingSearchRefresh();

    // Header actions & modals
    void openImportNewMenu();
    void openLcscBrowserDialog(const std::string& aInitialQuery = {},
                               const std::string& aTargetPartIdForAlt = {});
    void openLcscImportDialog();
    void openProjectIngestDialog();
    void openDatasheetAiDialog();
    void openLibrarySettingsDialog();
    void openPdfViewerForPart(const library::PartRecord& aPart);
    void openLrcVerifyDialog(const std::string& aPartId,
                             const std::string& aSymbolId,
                             const std::string& aFootprintId,
                             const std::string& aCategory,
                             const std::string& aSourceKind);
    void promptRepartitionSymbol(const std::string& aSymbolId, wxWindow* aAnchorBtn);
    void dockToWorkbenchSidebar();

    // Category tree management
    void rebuildCategoryTree();
    void selectCategoryFromTree(const std::string& aCode);
    void toggleCategoryTreeExpand(const std::string& aCode);
    void openCategoryContextMenu(const CategoryTreeRow& aRow, const wxPoint& aScreenPos);
    void openCreateOrEditCategoryDialog(const std::string& aEditCode = {},
                                        const std::string& aDefaultParentCode = {});

    // Global Symbols
    void updateGlobalLibSubMode();
    void rebuildGlobalSymbolList();
    void updateGlobalSymbolInspector();
    void toggleCustomSymbolCard(bool aCreateNew = false);
    void saveCustomSymbolFromCard();
    void deleteSelectedGlobalSymbol();
    void jumpToPartsReusingSymbol(const std::string& aSymId);
    void createNewPartReusingSymbol(const library::SymbolRecord& aSym);

    // Global Footprints
    void rebuildFootprintDynamicFacets();
    void rebuildFootprintList();
    void updateFootprintInspector();
    void updateFootprintInspectorForRecord(const library::FootprintRecord& aRec);
    void applySelectedFootprintOrPick();
    void placeSelectedFootprintInPcb();
    void bindLocal3dModelForSelectedFootprint();
    void generateParametric3dForSelectedFootprint();
    void unbind3dModelForSelectedFootprint();
    void selectFootprintDensityVariant(const std::string& aTargetTier);
    void switchSelectedFootprintDensityVariant();
    void toggleCustomFootprintCard(bool aCreateNew = false);
    void saveCustomFootprintFromCard();
    void deleteSelectedGlobalFootprint();
    void jumpToPartsReusingFootprint(const std::string& aFpId);
    void createNewPartReusingFootprint(const library::FootprintRecord& aFp);

    // Parts Library (AD 3-Column)
    void rebuildDynamicCategoryFilters();
    void rebuildPartList();
    void updatePartInspector(bool aFillEditor = true);
    void rebuildPartAvlCard(const library::PartRecord& aPart);
    void openAddManualAlternateDialog(const std::string& aPartId);
    void updatePartInspectorEditMode();
    void refreshMarketQuoteForSelectedPart();
    void cloneSelectedPartReusingFootprint();
    void saveCustomPartFromEditor();
    void deleteSelectedPart();
    void toggleFavoriteSelectedPart();
    void toggleFavoritePartById(const std::string& aPartId);
    void openReclassifyMenuForPart(const std::string& aPartId,
                                   wxWindow*          aAnchor,
                                   const wxPoint&     aLocalPos = wxDefaultPosition);
    void openPartRowContextMenu(const std::string& aPartId,
                                wxWindow*          aAnchor,
                                const wxPoint&     aLocalPos);
    void openSymbolRowContextMenu(const std::string& aSymId,
                                  wxWindow*          aAnchor,
                                  const wxPoint&     aLocalPos);
    void openFootprintRowContextMenu(const std::string& aFpId,
                                     wxWindow*          aAnchor,
                                     const wxPoint&     aLocalPos);
    void applySelectedPartToSchematicSelection();
    void placeSelectedPartOnSchematicCanvas(bool aBatchAllUnits = false);
    void placeSelectedPartOnPcbCanvas();

    // Schematic Params & BOM
    void reloadSchematicRows();
    void refreshSchematicConflictStates();
    void rebuildSchParamFilteredList();
    void updateSchSummaryBadges();
    void loadSelectedSchRowIntoEditor();
    void syncEditorToSelectedSchRow();
    void propagateSelectedValueGroup();
    void pickFootprintForSelectedSchRow();
    void matchLibraryPartForSelectedSchRow();
    void toggleDensityForSelectedSchRow();
    void toggleDnpForSelectedSchRow();
    void promptExportPrecisionBom();
    void promptImportOrExportCatalog();

    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
    Mode                    m_mode = Mode::Studio;
    bool                    m_dark = true;
    int                     m_activeTab = 1;      // 0=Global(Sym/Fp), 1=Parts, 2=SchParams
    int                     m_globalLibMode = 0;  // 0=Symbols, 1=Footprints
    int                     m_hintPinCount = 0;
    std::string             m_initialFpid;
    std::string                   m_pickerResultFpid;
    bool                          m_pickerFallbackNative = false;
    bool                          m_fpTabPopulated       = false;
    bool                          m_symTabPopulated      = false;
    bool                          m_partsTabPopulated    = false;
    bool                          m_schTabPopulated      = false;
    wxTimer                       m_searchDebounceTimer;
    std::uint32_t                 m_pendingSearchMask = 0;
    std::shared_ptr<UiAliveState> m_uiAlive = std::make_shared<UiAliveState>();
    std::atomic<bool>             m_quoteBusy{false};
    bool                          m_webModalActive = false;
    std::thread                   m_worker;

    // Header
    wxStaticText*        m_titleLbl = nullptr;
    wxStaticText*        m_hintLbl = nullptr;
    MacStatusBadge*      m_dbBadge = nullptr;
    MacToolbarButton*    m_hdrImportMenuBtn = nullptr;
    MacToolbarButton*    m_hdrLcscBrowserBtn = nullptr;
    MacToolbarButton*    m_hdrLibSettingsBtn = nullptr;
    MacToolbarButton*    m_hdrDockSidebarBtn = nullptr;
    MacSegmentedControl* m_mainTabs = nullptr;

    // Pages container
    wxPanel* m_footprintsPage = nullptr;
    wxPanel* m_partsPage      = nullptr;
    wxPanel* m_paramsPage     = nullptr;

    // --- Global Symbols & Footprints Panels ---
    wxPanel*                              m_globalSymPanel   = nullptr;
    wxPanel*                              m_globalFpPanel    = nullptr;

    // Global Symbols sub-panel
    std::vector<library::SymbolRecord>    m_filteredSymbols;
    std::string                           m_symQuery;
    std::string                           m_symCategory;
    bool                                  m_symMultiUnitOnly = false;
    std::string                           m_selectedSymId;
    int                                   m_symPreviewUnit   = 1;
    MacCardPanel*                         m_symSearchCard    = nullptr;
    wxPanel*                              m_symSearchIcon    = nullptr;
    wxTextCtrl*                           m_symSearchCtrl    = nullptr;
    MacToolbarButton*                     m_symSearchClearBtn = nullptr;
    std::vector<MacToolbarButton*>        m_symCatBtns;
    MacToolbarButton*                     m_symMultiUnitBtn  = nullptr;
    MacToolbarButton*                     m_symNewWizardBtn  = nullptr;
    MacCardPanel*                         m_symListCard      = nullptr;
    GlobalSymbolListBox*                  m_symListBox       = nullptr;
    MacCardPanel*                         m_symInspCard      = nullptr;
    PartSymbolPreviewCanvas*              m_symInspPreview   = nullptr;
    wxPanel*                              m_symInspUnitBar   = nullptr;
    wxBoxSizer*                           m_symInspUnitSizer = nullptr;
    std::vector<MacToolbarButton*>        m_symInspUnitBtns;
    MacToolbarButton*                     m_symRepartBtn     = nullptr;
    wxStaticText*                         m_symInspTitle     = nullptr;
    MacStatusBadge*                       m_symVerifyBadge   = nullptr;
    wxStaticText*                         m_symInspMeta      = nullptr;
    wxStaticText*                         m_symInspReuseLbl  = nullptr;
    MacToolbarButton*                     m_symViewPartsBtn  = nullptr;
    MacToolbarButton*                     m_symReuseNewPartBtn = nullptr;
    std::string                           m_editingExistingSymId;
    MacCardPanel*                         m_symEditCard      = nullptr;
    wxTextCtrl*                           m_edSymLibCtrl     = nullptr;
    wxTextCtrl*                           m_edSymNameCtrl    = nullptr;
    wxTextCtrl*                           m_edSymDispCtrl    = nullptr;
    wxTextCtrl*                           m_edSymPfxCtrl     = nullptr;
    wxTextCtrl*                           m_edSymPinsCtrl    = nullptr;
    wxTextCtrl*                           m_edSymDefFpCtrl   = nullptr;
    wxTextCtrl*                           m_edSymDescCtrl    = nullptr;
    MacToolbarButton*                     m_edSymSaveBtn     = nullptr;
    MacToolbarButton*                     m_symPlaceSchBtn   = nullptr;
    MacToolbarButton*                     m_symLrcBtn        = nullptr;
    MacToolbarButton*                     m_symToggleEditBtn = nullptr;
    MacToolbarButton*                     m_symOpenNativeBtn = nullptr;
    MacToolbarButton*                     m_symDeleteBtn     = nullptr;

    // Global Footprints sub-panel
    std::vector<library::FootprintRecord> m_filteredFootprints;
    std::string                           m_fpQuery;
    std::string                           m_fpMount;
    std::string                           m_fpFamily;
    std::string                           m_fpDensity = "N";  // "N" | "HD" | "ALL"
    int                                   m_fpPinMin = 0;
    int                                   m_fpPinMax = 0;
    double                                m_fpPitchMm = 0.0;
    double                                m_fpMaxHeightMm = 0.0;
    bool                                  m_fpHas3dOnly = false;
    std::string                           m_fpSortMode;
    std::string                           m_selectedFpId;
    library::FootprintComponentFilterSpec m_fpCompFilter;

    MacCardPanel*                        m_fpSearchCard = nullptr;
    wxPanel*                             m_fpSearchIcon = nullptr;
    wxTextCtrl*                          m_fpSearchCtrl = nullptr;
    MacToolbarButton*                    m_fpSearchClearBtn = nullptr;
    MacToolbarButton*                    m_fpSortBtn = nullptr;
    MacToolbarButton*                    m_fpNewQuickBtn = nullptr;
    MacSegmentedControl*                 m_fpMountSeg = nullptr;
    MacSegmentedControl*                 m_fpDensitySeg = nullptr;
    wxPanel*                             m_fpFacetRowPanel = nullptr;
    wxWrapSizer*                         m_fpFacetRowSizer = nullptr;
    MacToolbarButton*                    m_fpCompKindBtn = nullptr;
    MacToolbarButton*                    m_fpFamilyBtn = nullptr;
    std::vector<MacToolbarButton*>       m_fpDynFacetBtns;
    std::vector<library::FacetGroup>     m_fpActiveFacets;
    MacToolbarButton*                    m_fpHintPinBtn = nullptr;
    MacToolbarButton*                    m_fpResetBtn = nullptr;
    MacCardPanel*                        m_fpListCard = nullptr;
    FootprintListBox*                    m_fpListBox = nullptr;
    MacCardPanel*                        m_fpInspCard = nullptr;
    FootprintPreviewCanvas*              m_fpPreview = nullptr;
    wxStaticText*                        m_fpInspTitle = nullptr;
    MacStatusBadge*                      m_fpDensityBadge = nullptr;
    MacStatusBadge*                      m_fpVerifyBadge = nullptr;
    wxStaticText*                        m_fpInspMeta = nullptr;
    wxStaticText*                        m_fpInspPartsLbl = nullptr;
    MacToolbarButton*                    m_fpViewPartsBtn = nullptr;
    MacToolbarButton*                    m_fpReuseNewPartBtn = nullptr;
    MacToolbarButton*                    m_fpImport3dBtn = nullptr;
    MacToolbarButton*                    m_fpGen3dBtn = nullptr;
    MacToolbarButton*                    m_fpUnbind3dBtn = nullptr;
    MacToolbarButton*                    m_fpApplyBtn = nullptr;
    MacToolbarButton*                    m_fpPlacePcbBtn = nullptr;
    MacToolbarButton*                    m_fpLrcBtn = nullptr;
    MacSegmentedControl*                 m_fpVariantSeg = nullptr;
    MacToolbarButton*                    m_fpOpenNativeBtn = nullptr;
    MacToolbarButton*                    m_fpDeleteBtn = nullptr;
    MacToolbarButton*                    m_fpIpcWizardBtn = nullptr;
    MacToolbarButton*                    m_fpToggleNewBtn = nullptr;
    std::string                          m_editingExistingFpId;
    MacCardPanel*                        m_fpNewCard = nullptr;
    wxTextCtrl*                          m_newFpLibCtrl = nullptr;
    wxTextCtrl*                          m_newFpCodeCtrl = nullptr;
    wxTextCtrl*                          m_newFpDispCtrl = nullptr;
    wxTextCtrl*                          m_newFpFamilyCtrl = nullptr;
    wxTextCtrl*                          m_newFpPinsCtrl = nullptr;
    wxTextCtrl*                          m_newFpPitchCtrl = nullptr;
    wxTextCtrl*                          m_newFpSizeCtrl = nullptr;
    MacToolbarButton*                    m_newFpSaveBtn = nullptr;

    // --- Parts Library (AD 3-Column) controls & state ---
    std::vector<CategoryTreeRow>         m_catTreeRows;
    std::set<std::string>                m_expandedCategories;
    bool                                 m_catHideEmpty = false;
    std::vector<library::PartRecord>     m_filteredParts;
    std::string                          m_partQuery;
    std::string                          m_partCategory;
    std::string                          m_partPackageFilter;
    int                                  m_partSourceMode = 0;  // 0=All, 1=Basic, 2=Extended, 3=User
    bool                                 m_partBasicOnly = false;
    bool                                 m_partFavOnly = false;
    double                               m_partMinVoltageV   = 0.0;
    double                               m_partMinCurrentA   = 0.0;
    double                               m_partMaxDcrMohm    = 0.0;
    double                               m_partMinEffPct     = 0.0;
    double                               m_partMaxTolPct     = 0.0;
    double                               m_partMaxRippleMv   = 0.0;
    double                               m_partMaxHeightMm   = 0.0;
    int                                  m_partMinTempC      = 0;
    std::string                          m_partSpecTag;
    std::string                          m_partValueFilter;
    std::string                          m_partVinFilter;
    std::string                          m_partVoutFilter;
    std::string                          m_partVerifyFilter;
    std::string                          m_partSortMode;
    std::map<std::string, std::string>   m_partExtraFacets;
    std::string                          m_partSymbolReuseFilter;
    std::string                          m_partFootprintReuseFilter;
    bool                                 m_partInStockOnly   = false;
    bool                                 m_partEditMode      = false;
    int                                  m_partSymbolUnit    = 1;
    int                                  m_partSymbolMaxUnits = 1;
    std::string                          m_selectedPartId;

    // Left Category Tree column
    MacCardPanel*            m_catTreeCard     = nullptr;
    MacToolbarButton*        m_catHideEmptyBtn = nullptr;
    MacToolbarButton*        m_catAddBtn       = nullptr;
    CategoryTreeListBox*     m_catTreeBox      = nullptr;

    // Middle List + Dynamic Facets column
    MacCardPanel*            m_partSearchCard = nullptr;
    wxPanel*                 m_partSearchIcon = nullptr;
    wxTextCtrl*              m_partSearchCtrl = nullptr;
    MacToolbarButton*        m_partSearchClearBtn = nullptr;
    MacToolbarButton*        m_partSortBtn    = nullptr;
    MacToolbarButton*        m_partNewQuickBtn = nullptr;
    MacCardPanel*            m_paramFilterCard = nullptr;
    wxPanel*                 m_dynFilterPanel = nullptr;
    wxWrapSizer*             m_dynFilterSizer = nullptr;
    std::vector<MacToolbarButton*>   m_partDynFacetBtns;
    std::vector<library::FacetGroup> m_partActiveFacets;
    MacToolbarButton*        m_partSourceBtn = nullptr;
    MacToolbarButton*        m_partStockBtn = nullptr;
    MacToolbarButton*        m_partReuseChipBtn = nullptr;
    MacToolbarButton*        m_partResetBtn = nullptr;
    MacStatusBadge*          m_partMatchBadge = nullptr;
    MacToolbarButton*        m_partNativeSymBtn = nullptr;
    MacCardPanel*            m_partListCard = nullptr;
    PartsListBox*            m_partListBox = nullptr;

    // Right Inspector column
    MacCardPanel*            m_partInspCard = nullptr;
    FootprintPreviewCanvas*  m_partPreview = nullptr;
    PartSymbolPreviewCanvas* m_partSymPreview = nullptr;
    wxPanel*                 m_partSymUnitBar = nullptr;
    wxBoxSizer*              m_partSymUnitSizer = nullptr;
    std::vector<MacToolbarButton*> m_partSymUnitBtns;
    MacToolbarButton*        m_partRepartBtn  = nullptr;
    wxStaticText*            m_partInspTitle = nullptr;
    MacStatusBadge*          m_partVerifyBadge = nullptr;
    MacToolbarButton*        m_partLrcBtn    = nullptr;
    wxStaticText*            m_partMarketLbl = nullptr;
    MacToolbarButton*        m_partRefreshQuoteBtn = nullptr;
    MacToolbarButton*        m_partOpenDsBtn = nullptr;
    MacToolbarButton*        m_partOpenBuyBtn = nullptr;
    MacToolbarButton*        m_partEditToggleBtn = nullptr;
    MacToolbarButton*        m_partReclassBtn = nullptr;
    MacToolbarButton*        m_partDeleteBtn = nullptr;
    StructuredSpecPanel*     m_partSpecPanel = nullptr;
    MacCardPanel*            m_partAvlCard   = nullptr;
    wxStaticText*            m_partAvlTitle  = nullptr;
    MacToolbarButton*        m_partAddAltBtn = nullptr;
    wxPanel*                 m_partAvlListPanel = nullptr;
    wxBoxSizer*              m_partAvlListSizer = nullptr;
    wxPanel*                 m_partEditPanel = nullptr;
    wxTextCtrl*              m_edPartIdCtrl = nullptr;
    wxTextCtrl*              m_edPartCatCtrl = nullptr;
    wxTextCtrl*              m_edPartValCtrl = nullptr;
    wxTextCtrl*              m_edPartFpCtrl = nullptr;
    wxTextCtrl*              m_edPartHeightCtrl = nullptr;
    wxTextCtrl*              m_edPartLcscCtrl = nullptr;
    wxTextCtrl*              m_edPartMpnCtrl = nullptr;
    wxTextCtrl*              m_edPartMfrCtrl = nullptr;
    wxTextCtrl*              m_edPartSpecsCtrl = nullptr;
    wxTextCtrl*              m_edPartDsCtrl = nullptr;
    wxTextCtrl*              m_edPartBuyCtrl = nullptr;
    MacToolbarButton*        m_edPartPickFpBtn = nullptr;
    MacToolbarButton*        m_partFavBtn = nullptr;
    MacToolbarButton*        m_partSaveBtn = nullptr;
    MacToolbarButton*        m_partApplyBtn = nullptr;
    MacToolbarButton*        m_partPlacePcbBtn = nullptr;
    MacToolbarButton*        m_partPlaceBtn = nullptr;
    MacToolbarButton*        m_partPlaceAllBtn = nullptr;

    // --- Tab 2 (Engineering BOM) controls & state ---
    std::vector<SchParamRow> m_schRows;
    std::vector<std::size_t> m_filteredSchIndices;
    std::string              m_schQuery;
    int                      m_schFilterMode = 0;  // 0=All, 1=MissingFP, 2=MissingBOM, 3=Conflict, 4=Selected
    bool                     m_updatingSchEditor = false;

    MacStatusBadge*      m_schTotalBadge = nullptr;
    MacStatusBadge*      m_schFpBadge = nullptr;
    MacStatusBadge*      m_schBomBadge = nullptr;
    MacStatusBadge*      m_schConflictBadge = nullptr;
    MacStatusBadge*      m_schDnpBadge = nullptr;
    MacSegmentedControl* m_schFilterSeg = nullptr;
    MacCardPanel*        m_schSearchCard = nullptr;
    wxTextCtrl*          m_schSearchCtrl = nullptr;
    MacToolbarButton*    m_schRefreshBtn = nullptr;
    MacToolbarButton*    m_schAutoMatchBtn = nullptr;
    MacToolbarButton*    m_schForceRematchBtn = nullptr;
    MacToolbarButton*    m_schDensityToggleBtn = nullptr;
    MacToolbarButton*    m_schSameValBtn = nullptr;
    MacToolbarButton*    m_schToggleDnpBtn = nullptr;
    MacToolbarButton*    m_schWritebackToggleBtn = nullptr;
    MacToolbarButton*    m_schWritebackNowBtn = nullptr;
    bool                 m_schAutoWritebackToDb = true;
    MacCardPanel*        m_schTableCard = nullptr;
    wxPanel*             m_schHeaderBar = nullptr;
    SchParamsListBox*    m_schListBox = nullptr;
    MacCardPanel*        m_schEditCard = nullptr;
    wxStaticText*        m_schEditRefLbl = nullptr;
    wxTextCtrl*          m_schEditValCtrl = nullptr;
    wxTextCtrl*          m_schEditFpCtrl = nullptr;
    MacToolbarButton*    m_schEditPickFpBtn = nullptr;
    MacToolbarButton*    m_schEditMatchBtn = nullptr;
    wxTextCtrl*          m_schEditLcscCtrl = nullptr;
    wxTextCtrl*          m_schEditMpnCtrl = nullptr;
    wxTextCtrl*          m_schEditMfrCtrl = nullptr;
    wxTextCtrl*          m_schEditSpecsCtrl = nullptr;

    // Footer
    MacStatusBadge*   m_importToastBadge = nullptr;
    wxStaticText*     m_statusLabel = nullptr;
    MacToolbarButton* m_ioJsonBtn = nullptr;
    MacToolbarButton* m_exportBomBtn = nullptr;
    MacToolbarButton* m_applySchBtn = nullptr;
    MacToolbarButton* m_applySyncPcbBtn = nullptr;
    MacToolbarButton* m_nativeFallbackBtn = nullptr;
    MacToolbarButton* m_primaryCloseBtn = nullptr;
    bool              m_tabSubtreeThemed[3] = {false, false, false};
};

}  // namespace lixteen::wb
