#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/lcsc_importer.h"

#include <wx/dialog.h>
#include <wx/timer.h>

#include <atomic>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;
class wxWebView;

namespace lixteen::wb
{

/// Embedded LCSC Mall browser powered by Edge WebView2.
/// Users can search by component name/MPN/C-code, use native LCSC parametric filters,
/// automatically capture the Cxxxxx product code from any opened product page, open PDF datasheets
/// inline, add as an AVL alternate vendor to an existing part, or one-click import (Symbol+FP+3D).
class LIXTEEN_LCSC_BROWSER_DIALOG : public wxDialog
{
public:
    LIXTEEN_LCSC_BROWSER_DIALOG(wxWindow*               aParent,
                                LIXTEEN_WORKBENCH_HOST* aHost,
                                const std::string&      aInitialQuery       = {},
                                const std::string&      aTargetPartIdForAlt = {});
    ~LIXTEEN_LCSC_BROWSER_DIALOG() override;

    bool        DidMutateLibrary() const { return m_didMutate; }
    int         GetImportedCount() const { return m_importedCount; }
    std::string GetLastImportedPartId() const { return m_lastImportedPartId; }

private:
    void applyTheme();
    void setStatus(const wxString& aMsg, bool aWarn = false, bool aSuccess = false);
    void setBusyUi(bool aBusy);
    void joinWorker();
    void requestSafeClose(int aModalCode);
    void finishSafeClose();
    void openPdfModalSafe(const std::string& aUrl, const std::string& aTitle);
    bool isLcscInLibrary(const std::string& aLcscCode) const;
    void refreshDetectedImportBadge();

    void navigateToSearch(const std::string& aKeyword);
    void probeActivePageForLcscCode();
    void injectBatchCheckboxesJs();
    void syncBatchSelectionToWebView();
    void toggleBatchCode(const std::string& aLcscCode, bool aForceSet = false, bool aChecked = true);
    void clearBatchCodes();
    void updateBatchBarUi();
    void setDetectedProduct(const std::string& aLcscCode,
                            const std::string& aTitleHint,
                            const std::string& aPdfUrl = {});
    void onImportDetectedPart();
    void onBatchImportChecked();
    void onAddDetectedAsAlternate();
    void onOpenDetectedDatasheet();
    void onOpenApiQuickDialog();

    LIXTEEN_WORKBENCH_HOST* m_host      = nullptr;
    LIXTEEN_THEME_MODE      m_themeMode = LIXTEEN_THEME_MODE::DARK;
    std::string             m_targetPartIdForAlt;
    std::string             m_detectedLcsc;
    std::string             m_detectedTitle;
    std::string             m_detectedPdfUrl;
    std::vector<std::string> m_batchCodes;
    std::set<std::string>    m_importedSessionCodes;
    bool                    m_didMutate     = false;
    int                     m_importedCount = 0;
    std::string             m_lastImportedPartId;

    std::shared_ptr<UiAliveState> m_uiAlive = std::make_shared<UiAliveState>();
    std::atomic<bool>             m_busy{false};
    std::thread                   m_worker;

    bool                    m_webViewReady        = false;
    bool                    m_webViewCreateFailed = false;
    bool                    m_closing             = false;
    bool                    m_finishedClose       = false;
    bool                    m_allowFinalClose     = false;
    bool                    m_pdfModalOpen        = false;
    int                     m_pendingModalCode    = wxID_OK;
    int                     m_closeWaitTicks      = 0;
    wxTimer                 m_closeWaitTimer;

    MacToolbarButton*       m_backBtn           = nullptr;
    MacToolbarButton*       m_fwdBtn            = nullptr;
    MacToolbarButton*       m_reloadBtn         = nullptr;
    MacToolbarButton*       m_homeBtn           = nullptr;
    MacCardPanel*           m_searchCard        = nullptr;
    wxTextCtrl*             m_searchCtrl        = nullptr;
    MacToolbarButton*       m_searchBtn         = nullptr;
    MacToolbarButton*       m_apiModeBtn        = nullptr;

    MacCardPanel*           m_actionCard        = nullptr;
    MacStatusBadge*         m_codeBadge         = nullptr;
    MacStatusBadge*         m_importResultBadge = nullptr;
    wxStaticText*           m_detectedLbl       = nullptr;
    MacToolbarButton*       m_viewPdfBtn        = nullptr;
    MacToolbarButton*       m_addAltBtn         = nullptr;
    MacToolbarButton*       m_toggleBatchBtn    = nullptr;
    MacToolbarButton*       m_importBtn         = nullptr;

    MacCardPanel*           m_batchCard         = nullptr;
    MacStatusBadge*         m_batchBadge        = nullptr;
    MacStatusBadge*         m_batchResultBadge  = nullptr;
    wxStaticText*           m_batchListLbl      = nullptr;
    MacToolbarButton*       m_batchClearBtn     = nullptr;
    MacToolbarButton*       m_batchImportBtn    = nullptr;

    wxWebView*              m_webView      = nullptr;
    wxStaticText*           m_fallbackLbl  = nullptr;
    wxStaticText*           m_statusLbl    = nullptr;
};

}  // namespace lixteen::wb
