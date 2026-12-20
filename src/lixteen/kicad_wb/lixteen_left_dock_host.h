#pragma once

#include <lixteen_theme_bridge.h>

#include <wx/panel.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace lixteen::wb
{

enum class LeftDockTab
{
    Projects = 0,
    Inspector = 1,
    Search = 2,
};

/**
 * Unified Single Left Workbench Sidebar Host housing three built-in views:
 *   - 工程 (Project Tree)
 *   - 检查 (Context-scoped ERC / DRC & AI Check Inspector)
 *   - 查找 (Global Net Search)
 * plus any dynamically docked panels (e.g. 外观, 属性·库, AI 助手) seamlessly
 * appended to the bottom switcher strip so the left side stays a clean single column.
 */
class LIXTEEN_LEFT_DOCK_HOST : public wxPanel
{
public:
    explicit LIXTEEN_LEFT_DOCK_HOST(wxWindow* aParent);

    wxWindow* ContentParent() const { return m_contentHost; }

    void SetPages(wxWindow* aProjectsPage, wxWindow* aInspectorPage, wxWindow* aSearchPage);
    void SetActiveTab(LeftDockTab aTab, bool aNotify = true);
    LeftDockTab ActiveTab() const { return m_activeTab; }

    // Dynamic extra panel tab hosting (Single Left Sidebar rule)
    bool      AttachExtraPanelTab(const std::string& aKey,
                                  const wxString& aShortLabel,
                                  const wxString& aCaptionTitle,
                                  wxWindow* aWindow,
                                  bool aActivate = true);
    wxWindow* DetachExtraPanelTab(const std::string& aKey);
    bool      HasExtraPanelTab(const std::string& aKey) const;
    void      SetActiveExtraTabByIndex(int aExtraIdx, bool aNotify = true);
    void      SetActiveExtraTabByKey(const std::string& aKey, bool aNotify = true);
    void SetVisibleDocumentScopes(bool aAllowSchExtras, bool aAllowPcbExtras);
    bool IsExtraTabVisibleInScope(const std::string& aKey) const;
    void SetBuiltInTabVisible(LeftDockTab aTab, bool aVisible);
    bool IsBuiltInTabVisible(LeftDockTab aTab) const;
    int  VisibleTabCount() const;
    bool CloseActiveBuiltInTab();
    std::string ActiveExtraTabKey() const;
    wxString    ActiveCaptionOverride() const;
    std::size_t ExtraTabCount() const { return m_extraTabs.size(); }

    void SetCheckBadge(std::size_t aErrors, std::size_t aWarnings);
    void SetCheckTabLabel(const wxString& aLabel);
    void SetOnTabChanged(std::function<void(LeftDockTab)> aCallback)
    {
        m_onTabChanged = std::move(aCallback);
    }
    void SetOnExtraTabChanged(std::function<void(const std::string&)> aCallback)
    {
        m_onExtraTabChanged = std::move(aCallback);
    }

    void ApplyTheme(bool aDark);

private:
    class BottomTabStrip;

    struct ExtraTabEntry
    {
        std::string key;
        wxString    shortLabel;
        wxString    captionTitle;
        wxWindow*   window = nullptr;
    };

    void             syncVisiblePages();
    void             syncStripExtraTabs();
    std::vector<int> visibleExtraIndices() const;

    wxPanel*                                m_contentHost       = nullptr;
    wxWindow*                               m_projectsPage      = nullptr;
    wxWindow*                               m_inspectorPage     = nullptr;
    wxWindow*                               m_searchPage        = nullptr;
    BottomTabStrip*                         m_tabStrip          = nullptr;
    LeftDockTab                             m_activeTab         = LeftDockTab::Projects;
    bool                                    m_builtInVisible[3] = {true, true, true};
    int                                     m_activeExtraIdx    = -1;
    bool                                    m_allowSchExtras    = false;
    bool                                    m_allowPcbExtras    = false;
    bool                                    m_savedPcbWasExtra  = false;
    bool                                    m_savedSchWasExtra  = false;
    std::string                             m_savedPcbExtraKey;
    std::string                             m_savedSchExtraKey;
    std::vector<ExtraTabEntry>              m_extraTabs;
    std::function<void(LeftDockTab)>        m_onTabChanged;
    std::function<void(const std::string&)> m_onExtraTabChanged;
};

}  // namespace lixteen::wb
