#pragma once

#include "lixteen/workbench/net_occurrence_dedup.h"
#include <lixteen_theme_bridge.h>

#include <wx/panel.h>
#include <wx/timer.h>

#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class MacCardPanel;
class MacStatusBadge;
class MacToolbarButton;

using ProjectNetOccurrence = lixteen::workbench::NetOccurrenceItem;

class LIXTEEN_GLOBAL_NET_SEARCH_PANE : public wxPanel
{
public:
    using KindFilter = lixteen::workbench::NetOccurrenceKindFilter;

    LIXTEEN_GLOBAL_NET_SEARCH_PANE(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);
    ~LIXTEEN_GLOBAL_NET_SEARCH_PANE() override = default;

    void OpenWithQuery(const std::string& aInitialNet = {}, bool aPreserveQueryIfEmpty = false);
    void ReloadOccurrences();
    void ApplyTheme();
    void SyncDockSideButton(bool aDockedLeft);

    void                                      SetFilterForTesting(const std::string& aQuery,
                                                                  bool aExact = false);
    void                                      SetSmartMergeForTesting(bool aEnable);
    size_t                                    OccurrenceCount() const { return m_filtered.size(); }
    size_t                                    FoldedCount() const { return m_foldedCount; }
    const std::vector<ProjectNetOccurrence>& FilteredOccurrences() const { return m_filtered; }
    bool                                      ActivateOccurrenceForTesting(size_t aFilteredIdx);
    bool                                      SimulateDoubleClickRowForTesting(size_t aFilteredIdx);
    bool                                      IsDarkTheme() const { return m_dark; }

private:
    class OccurrenceListBox;
    void ensureControls();

    void applyFilters();
    void updateSummaryBadge();
    void updateSelectionButtons();
    void activateRow(int aRowIdx);
    void highlightSelectedNet();
    void locateSelectedNetInPcb();
    void stepSelection(int aDelta);

    LIXTEEN_WORKBENCH_HOST*           m_host = nullptr;
    LIXTEEN_THEME_MODE                m_themeMode = LIXTEEN_THEME_MODE::DARK;
    bool                              m_dark = true;

    std::vector<ProjectNetOccurrence> m_allOccurrences;
    std::vector<ProjectNetOccurrence> m_filtered;
    KindFilter                        m_kindFilter = KindFilter::All;
    bool                              m_exactMatch = false;
    bool                              m_smartMerge = true;
    size_t                            m_foldedCount = 0;
    size_t                            m_foldedLabelCount = 0;
    size_t                            m_foldedPowerCount = 0;
    size_t                            m_mergedPinExtras = 0;

    MacStatusBadge*                   m_summaryBadge = nullptr;
    MacToolbarButton*                 m_dockSideBtn = nullptr;
    MacToolbarButton*                 m_dedupBtn = nullptr;
    MacToolbarButton*                 m_refreshBtn = nullptr;

    MacCardPanel*                     m_searchCard = nullptr;
    wxPanel*                          m_lensPanel = nullptr;
    wxTextCtrl*                       m_queryCtrl = nullptr;
    MacToolbarButton*                 m_exactBtn = nullptr;

    MacToolbarButton*                 m_catAllBtn = nullptr;
    MacToolbarButton*                 m_catLabelBtn = nullptr;
    MacToolbarButton*                 m_catPinBtn = nullptr;
    MacToolbarButton*                 m_catPowerBtn = nullptr;

    MacCardPanel*                     m_listCard = nullptr;
    wxPanel*                          m_headerStrip = nullptr;
    OccurrenceListBox*                m_listBox = nullptr;

    wxStaticText*                     m_hintLbl = nullptr;
    MacToolbarButton*                 m_jumpBtn = nullptr;
    MacToolbarButton*                 m_highlightNetBtn = nullptr;
    MacToolbarButton*                 m_clearHighlightBtn = nullptr;
    MacToolbarButton*                 m_locatePcbBtn = nullptr;
    wxTimer                           m_searchDebounceTimer;
};

using LIXTEEN_GLOBAL_NET_SEARCH_DIALOG = LIXTEEN_GLOBAL_NET_SEARCH_PANE;

}  // namespace lixteen::wb
