#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/lcsc_importer.h"

#include <wx/bitmap.h>
#include <wx/dialog.h>

#include <atomic>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;
class wxPanel;

namespace lixteen::wb
{

class LcscSearchResultsListBox;
class LcscPhotoPreviewPanel;

/// Apple-styled dialog for importing LCSC / EasyEDA components (Symbol + Footprint + 3D + Live Stock/Price + Photo)
/// with automatic Lixteen unified naming, DFM sanitization, and existing-footprint reuse check.
class LIXTEEN_LCSC_IMPORT_DIALOG : public wxDialog
{
public:
    LIXTEEN_LCSC_IMPORT_DIALOG(wxWindow*               aParent,
                               LIXTEEN_WORKBENCH_HOST* aHost,
                               const std::string&      aInitialQuery = {});
    ~LIXTEEN_LCSC_IMPORT_DIALOG() override;

    std::string                  GetImportedPartId() const { return m_importedPartId; }
    std::string                  GetImportedFootprintFpid() const { return m_importedFpFpid; }
    const std::set<std::string>& GetImportedLcscCodes() const { return m_importedSessionCodes; }
    bool                         DidImportAny() const { return m_didImport; }

private:
    friend class LcscSearchResultsListBox;

    void applyTheme();
    void setStatus(const wxString& aMsg, bool aWarn = false, bool aSuccess = false);
    void joinWorker();

    void onFetchOrSearch();
    void startFetchComponent(const std::string& aCodeOrUrl);
    void startCatalogSearch(const std::string& aKeyword, bool aAutoFetchExactMatch = false);
    void onFetchCompleted(const library::LcscFetchedComponent& aFetched);
    void onSearchCompleted(const std::vector<library::LcscSearchItem>& aItems, const std::string& aErr);
    void onCommitImport();
    bool isBatchChecked(const std::string& aLcscCode) const;
    bool isImportedInSession(const std::string& aLcscCode) const;
    bool isCodeInLibrary(const std::string& aLcscCode) const;
    void toggleBatchChecked(const std::string& aLcscCode);
    void updateBatchToolbarUi();
    void onBatchImportChecked();

    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
    LIXTEEN_THEME_MODE      m_themeMode = LIXTEEN_THEME_MODE::DARK;

    std::shared_ptr<UiAliveState> m_uiAlive = std::make_shared<UiAliveState>();
    std::atomic<bool>             m_busy{false};
    std::thread                   m_worker;

    library::LcscFetchedComponent        m_fetched;
    std::vector<library::LcscSearchItem> m_searchItems;
    std::vector<std::string>             m_batchCheckedCodes;
    std::set<std::string>                m_importedSessionCodes;
    bool                                 m_didImport = false;
    std::string                          m_lastSearchQuery;
    bool                                 m_autoFetchAfterSearch = false;
    bool                                 m_reuseExistingFp = true;
    bool                                 m_download3d      = true;
    std::string                          m_importedPartId;
    std::string                          m_importedFpFpid;

    // UI widgets
    wxStaticText*             m_titleLbl            = nullptr;
    wxStaticText*             m_subtitleLbl         = nullptr;
    MacCardPanel*             m_queryCard           = nullptr;
    wxTextCtrl*               m_queryCtrl           = nullptr;
    MacToolbarButton*         m_fetchBtn            = nullptr;
    MacToolbarButton*         m_searchBtn           = nullptr;
    MacCardPanel*             m_hitsCard            = nullptr;
    MacToolbarButton*         m_batchSelectAllBtn   = nullptr;
    MacToolbarButton*         m_batchClearBtn       = nullptr;
    MacStatusBadge*           m_batchCountBadge     = nullptr;
    MacToolbarButton*         m_batchImportBtn      = nullptr;
    LcscSearchResultsListBox* m_hitsList            = nullptr;

    MacCardPanel*             m_previewCard    = nullptr;
    LcscPhotoPreviewPanel*    m_photoPanel     = nullptr;
    MacStatusBadge*           m_3dBadge        = nullptr;
    MacStatusBadge*           m_dfmBadge       = nullptr;
    MacStatusBadge*           m_reuseBadge     = nullptr;
    wxStaticText*             m_commercialLbl  = nullptr;
    MacToolbarButton*         m_openDsBtn      = nullptr;
    MacToolbarButton*         m_openLcscBtn    = nullptr;

    MacCardPanel*             m_formCard       = nullptr;
    wxStaticText*             m_rawFpLbl       = nullptr;
    wxTextCtrl*               m_stdFpCtrl      = nullptr;
    wxTextCtrl*               m_stdSymCtrl     = nullptr;
    wxTextCtrl*               m_catCtrl        = nullptr;
    wxTextCtrl*               m_valCtrl        = nullptr;
    wxTextCtrl*               m_mpnCtrl        = nullptr;
    wxTextCtrl*               m_specsCtrl      = nullptr;
    wxTextCtrl*               m_purchaseCtrl   = nullptr;
    MacToolbarButton*         m_reuseToggleBtn = nullptr;
    MacToolbarButton*         m_3dToggleBtn    = nullptr;

    MacStatusBadge*           m_importSuccessBadge = nullptr;
    wxStaticText*             m_statusLbl          = nullptr;
    MacToolbarButton*         m_commitBtn          = nullptr;
    MacToolbarButton*         m_cancelBtn          = nullptr;
};

}  // namespace lixteen::wb
