#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/workbench/messages_model.h"

#include <lixteen_theme_bridge.h>

#include <wx/panel.h>
#include <wx/timer.h>

#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

class wxTextCtrl;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

class MacCardPanel;
class MacSegmentedControl;
class MacToolbarButton;

/**
 * High-depth dockable Check Inspector sidebar ("规则与 AI 检查 (Inspector)")
 * organizing ERC, DRC, AI design review, and import diagnostics into
 * collapsible severity-sorted rule groups with wrapped detail card and
 * Prev/Next cross-probing navigation.
 */
class LIXTEEN_CHECK_INSPECTOR_PANE : public wxPanel
{
public:
    enum class EditorCheckContext
    {
        All = 0,
        SchematicErc = 1,
        PcbDrc = 2,
    };

    LIXTEEN_CHECK_INSPECTOR_PANE(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);

    void RefreshFromBoard();
    void ApplyTheme(bool aDark);
    void SetEditorCheckContext(EditorCheckContext aContext);
    EditorCheckContext CurrentCheckContext() const { return m_editorContext; }
    lixteen::workbench::DiagnosticCounts ScopedCounts() const;
    void SetAiReviewRunning(bool aRunning,
                            const wxString& aBannerText = wxString::FromUTF8("AI 正在深度审查原理图与 PCB..."));
    lixteen::ai::AiReviewScope SelectedAiReviewScope() const { return m_aiScope; }
    void SetAiReviewScope(lixteen::ai::AiReviewScope aScope);
    void SetSourceFilterSelection(int aSelection);
    void MarkChecksExecuted();

    int  DisplayedViolationCount() const;
    int  VisibleGroupCount() const;
    void CollapseAllGroups(bool aCollapse);
    bool StepSelection(int aDelta);
    bool HasClearedSnapshot() const { return !m_clearedSnapshot.empty(); }
    void RestoreClearedSnapshot();

private:
    void ensureControls();
    void applyEditorContext(EditorCheckContext aContext);
    struct VisibleRow
    {
        bool   is_group  = false;
        size_t group_idx = 0;
        size_t item_idx  = 0;
    };

    class AlertBannerCtrl;
    class FilterIconCtrl;
    class GroupedCheckListBox;
    class DetailCardCtrl;

    void rebuildVisibleRows(const std::string& aPreferredItemKey = {});
    void onSeverityDropdown();
    void onAiScopeDropdown();
    void onClearClicked();
    void onRowActivated(int aRow, bool aNavigate);
    void toggleGroupAtRow(size_t aRow);
    void updateActionStates();
    void updateResponsiveWidthLayout(int aWidthPx, bool aForce = false);
    std::optional<lixteen::workbench::DiagnosticSource> activeSourceFilter() const;
    const lixteen::workbench::DiagnosticEntry* selectedEntry() const;
    bool isDrcScopeActive() const;
    std::string buildCompactDrcCoverageNote() const;
    static std::string itemIdentityKey(const lixteen::workbench::DiagnosticEntry& aEntry);

    LIXTEEN_WORKBENCH_HOST* m_host       = nullptr;
    LIXTEEN_THEME_MODE      m_themeMode  = LIXTEEN_THEME_MODE::DARK;
    bool                    m_darkTheme  = true;
    EditorCheckContext      m_editorContext = EditorCheckContext::All;
    bool                    m_aiRunning  = false;
    wxString                m_aiBannerText = wxString::FromUTF8("AI 正在深度审查原理图与 PCB...");
    lixteen::ai::AiReviewScope m_aiScope = lixteen::ai::AiReviewScope::AutoStage;
    bool                    m_hasRunOnce = false;
    int                     m_sevFilter  = 0;  // 0=All, 1=Error, 2=Warning, 3=Unconnected, 4=Info

    AlertBannerCtrl*     m_alertBanner    = nullptr;
    MacToolbarButton*    m_toAgentBtn     = nullptr;
    MacToolbarButton*    m_dockPosBtn     = nullptr;
    MacToolbarButton*    m_runBothBtn     = nullptr;
    MacToolbarButton*    m_runErcBtn      = nullptr;
    MacToolbarButton*    m_drcConfigBtn   = nullptr;
    MacToolbarButton*    m_runDrcBtn      = nullptr;
    MacToolbarButton*    m_aiScopeBtn     = nullptr;
    MacToolbarButton*    m_aiCheckBtn     = nullptr;
    MacCardPanel*        m_filterCard     = nullptr;
    MacSegmentedControl* m_sourceSeg      = nullptr;
    FilterIconCtrl*      m_searchIcon     = nullptr;
    wxTextCtrl*          m_searchInput    = nullptr;
    MacToolbarButton*    m_severityBtn    = nullptr;
    MacToolbarButton*    m_collapseAllBtn = nullptr;
    GroupedCheckListBox* m_groupList      = nullptr;
    DetailCardCtrl*      m_detailCard     = nullptr;
    MacToolbarButton*    m_prevBtn        = nullptr;
    MacToolbarButton*    m_nextBtn        = nullptr;
    MacToolbarButton*    m_exportBtn      = nullptr;
    MacToolbarButton*    m_clearDrcBtn    = nullptr;
    MacToolbarButton*    m_undoClearBtn   = nullptr;
    MacToolbarButton*    m_clearBtn       = nullptr;

    std::vector<MacToolbarButton*>                     m_buttons;
    std::vector<lixteen::workbench::DiagnosticRuleGroup> m_groups;
    std::vector<lixteen::workbench::DiagnosticEntry>   m_clearedSnapshot;
    std::vector<VisibleRow>                            m_rows;
    std::unordered_set<std::string>                    m_collapsedKeys;
    int                                                m_displayedViolationCount = 0;
    int                                                m_lastResponsiveW         = -1;
    int                                                m_responsiveTier          = 0;
    wxTimer                                            m_filterDebounceTimer;
};

}  // namespace lixteen::wb

using LIXTEEN_CHECK_INSPECTOR_PANE = lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE;
