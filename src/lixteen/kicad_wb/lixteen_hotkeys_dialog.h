#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/workbench/hotkey_keymap.h"

#include <wx/dialog.h>
#include <wx/timer.h>

#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class HotkeyListBox;

class LIXTEEN_HOTKEYS_DIALOG : public wxDialog
{
public:
    struct HotkeyItemEntry
    {
        bool                   is_workbench     = false;
        std::string            id;
        workbench::HotkeyScope scope            = workbench::HotkeyScope::Global;
        bool                   is_core_featured = false;
        std::string            title;
        std::string            description;
        std::string            keywords;
        std::string            default_key;
        std::string            current_key;
        MacIconId              icon = MacIconId::CommandKey;
    };

    LIXTEEN_HOTKEYS_DIALOG(wxWindow* aParent,
                           LIXTEEN_WORKBENCH_HOST* aHost,
                           const std::string& aInitialCategory = {});
    ~LIXTEEN_HOTKEYS_DIALOG() override;

    // Programmatic inspection & verification helpers (also drive inline UX)
    void   SelectCategoryTab(int aIndex);
    void   SetSearchQuery(const std::string& aQuery);
    size_t GetVisibleItemCount() const { return m_filteredIndices.size(); }
    size_t GetTotalItemCount() const { return m_allItems.size(); }
    bool   StartRecordingVisibleRow(int aVisibleRow);
    bool   IsRecording() const { return m_recordingAllIndex >= 0; }
    bool   SimulateKeyCapture(const std::string& aCanonicalKey);
    bool   HasPendingConflict() const { return m_conflictPending; }
    bool   AcceptConflictReplace();
    bool   AcceptConflictSwap();
    void   CancelConflict();
    void   ResetAllDefaultsImmediate();
    std::string GetVisibleItemKey(int aVisibleRow) const;

private:
    enum class CategoryTab
    {
        Core = 0,
        Global,
        Schematic,
        Pcb,
        Modified,
        All
    };

    void reloadAllItems();
    void rebuildFilteredList();
    void rebuildSuggestionChips();
    void updateHeaderStats();
    void applyTheme(bool aDark);
    void setStatusMessage(const wxString& aMsg, bool aWarning = false);

    void startRecordingByAllIndex(int aAllIdx);
    void stopRecording();
    void clearRowByVisibleIndex(int aVisibleRow);
    void resetRowByVisibleIndex(int aVisibleRow);

    bool handleCapturedKeyForRecording(const std::string& aCanonicalKey);
    bool applyNewKeyDirect(int aAllIdx, const std::string& aCanonicalKey);
    void showConflictBanner(int aTargetAllIdx, int aOtherAllIdx, const std::string& aPendingKey);

    void onCharHook(wxKeyEvent& aEvent);
    void onKeyUp(wxKeyEvent& aEvent);
    void onSearchText(wxCommandEvent& aEvent);
    void onSearchClear(wxCommandEvent& aEvent);
    void onKeyLookupToggle(wxCommandEvent& aEvent);
    void onImportClicked(wxCommandEvent& aEvent);
    void onExportClicked(wxCommandEvent& aEvent);
    void onResetAllClicked(wxCommandEvent& aEvent);

    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
    bool                    m_dark = true;

    std::vector<HotkeyItemEntry> m_allItems;
    std::vector<size_t>          m_filteredIndices;
    CategoryTab                  m_activeTab = CategoryTab::Core;
    std::string                  m_searchQuery;
    std::string                  m_keyLookupFilter;
    bool                         m_keyLookupArmed    = false;
    int                          m_recordingAllIndex = -1;
    std::string                  m_recordingModPreview;

    bool        m_conflictPending     = false;
    int         m_conflictTargetAll   = -1;
    int         m_conflictOtherAll    = -1;
    std::string m_conflictPendingKey;

    bool m_resetArmed = false;

    wxStaticText*       m_titleLbl            = nullptr;
    wxStaticText*       m_hintLbl             = nullptr;
    MacStatusBadge*     m_modifiedBadge       = nullptr;
    MacCardPanel*       m_searchCard          = nullptr;
    wxWindow*           m_searchIconCtrl      = nullptr;
    wxTextCtrl*         m_searchCtrl          = nullptr;
    MacToolbarButton*   m_searchClearBtn      = nullptr;
    MacToolbarButton*   m_keyLookupBtn        = nullptr;
    wxPanel*            m_suggestPanel        = nullptr;
    wxBoxSizer*         m_suggestSizer        = nullptr;
    MacSegmentedControl* m_catSeg             = nullptr;
    MacCardPanel*       m_conflictCard        = nullptr;
    wxStaticText*       m_conflictLabel       = nullptr;
    MacToolbarButton*   m_conflictReplaceBtn  = nullptr;
    MacToolbarButton*   m_conflictSwapBtn     = nullptr;
    MacToolbarButton*   m_conflictCancelBtn   = nullptr;
    MacCardPanel*       m_listCard            = nullptr;
    HotkeyListBox*      m_listBox             = nullptr;
    wxStaticText*       m_statusLabel         = nullptr;
    MacToolbarButton*   m_importBtn           = nullptr;
    MacToolbarButton*   m_exportBtn           = nullptr;
    MacToolbarButton*   m_resetAllBtn         = nullptr;
    MacToolbarButton*   m_doneBtn             = nullptr;
    wxTimer             m_searchDebounceTimer;

    friend class HotkeyListBox;
};

}  // namespace lixteen::wb
