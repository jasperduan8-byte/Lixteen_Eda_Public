#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"

#include <wx/panel.h>
#include <wx/string.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class KIWAY_PLAYER;
class wxBoxSizer;

namespace lixteen::wb
{

enum class WorkbenchSplitMode : std::uint8_t
{
    Single = 0,
    SchPcbHorizontal,
    SchPcbVertical,
    DualSchematic,
    TripleSchSchPcb
};

inline const char* SplitModeLabelUtf8(WorkbenchSplitMode aMode)
{
    switch (aMode)
    {
        case WorkbenchSplitMode::SchPcbHorizontal:
            return "原理图 ⇄ PCB 左右对照";
        case WorkbenchSplitMode::SchPcbVertical:
            return "原理图 ⇅ PCB 上下对照";
        case WorkbenchSplitMode::DualSchematic:
            return "双原理图对比";
        case WorkbenchSplitMode::TripleSchSchPcb:
            return "双原理图 + PCB 三联";
        case WorkbenchSplitMode::Single:
        default:
            return "单视图全屏";
    }
}

struct SplitCompareSheetEntry
{
    std::string           projectName;
    std::string           sheetTitle;
    std::filesystem::path projectPath;
    std::filesystem::path sheetPath;
};

class LIXTEEN_SCH_COMPARE_PANE final : public wxPanel
{
public:
    explicit LIXTEEN_SCH_COMPARE_PANE(wxWindow* aParent);
    ~LIXTEEN_SCH_COMPARE_PANE() override = default;

    bool LoadSheetFile(const std::filesystem::path& aPath, const std::string& aDisplayTitle = {});
    void SetAvailableSheets(std::vector<SplitCompareSheetEntry> aEntries);
    void SetHighlightedNet(const std::string& aNetName);
    void SetHighlightedRef(const std::string& aRefDes);
    void ZoomFit();
    void ApplyTheme(bool aDark);

    void SetSyncHighlightEnabled(bool aEnabled);
    bool IsSyncHighlightEnabled() const { return m_syncHighlight; }

    bool   HasValidSheet() const;
    size_t GetLoadedSymbolCount() const;

    std::filesystem::path GetCurrentSheetPath() const { return m_currentSheetPath; }
    std::string           GetCurrentNetHighlight() const { return m_highlightedNet; }

    void SetOnSelectSheet(std::function<void(const std::filesystem::path&, const std::filesystem::path&)> aCb)
    {
        m_onSelectSheet = std::move(aCb);
    }
    void SetOnPromoteToPrimary(std::function<void(const std::filesystem::path&, const std::filesystem::path&)> aCb)
    {
        m_onPromoteToPrimary = std::move(aCb);
    }
    void SetOnNetClicked(std::function<void(const std::string&)> aCb) { m_onNetClicked = std::move(aCb); }
    void SetOnCloseRequested(std::function<void()> aCb) { m_onCloseRequested = std::move(aCb); }

private:
    class CanvasPanel;
    struct ParsedSheetData;

    void onHeaderSize(wxSizeEvent& aEvt);
    void onHeaderPaint(wxPaintEvent& aEvt);
    void showSheetSelectorMenu();
    void updateSheetButtonLabel();

    wxPanel*                             m_headerBar = nullptr;
    MacToolbarButton*                    m_sheetBtn = nullptr;
    MacToolbarButton*                    m_syncBtn = nullptr;
    MacToolbarButton*                    m_fitBtn = nullptr;
    MacToolbarButton*                    m_promoteBtn = nullptr;
    MacToolbarButton*                    m_closeBtn = nullptr;
    CanvasPanel*                         m_canvas = nullptr;

    std::vector<SplitCompareSheetEntry>  m_entries;
    std::filesystem::path                m_currentProjectPath;
    std::filesystem::path                m_currentSheetPath;
    std::string                          m_currentTitle;
    std::string                          m_highlightedNet;
    std::string                          m_highlightedRef;
    bool                                 m_syncHighlight = true;
    bool                                 m_darkTheme = true;

    std::function<void(const std::filesystem::path&, const std::filesystem::path&)> m_onSelectSheet;
    std::function<void(const std::filesystem::path&, const std::filesystem::path&)> m_onPromoteToPrimary;
    std::function<void(const std::string&)>                                         m_onNetClicked;
    std::function<void()>                                                           m_onCloseRequested;
};

class LIXTEEN_WORKSPACE_STAGE final : public wxPanel
{
public:
    explicit LIXTEEN_WORKSPACE_STAGE(wxWindow* aParent);
    ~LIXTEEN_WORKSPACE_STAGE() override = default;

    wxPanel*                  GetPrimarySlot() const { return m_primarySlot; }
    LIXTEEN_SCH_COMPARE_PANE* GetComparePane() const { return m_comparePane; }
    wxPanel*                  GetPcbEmbedSlot() const { return m_pcbEmbedSlot; }

    WorkbenchSplitMode GetSplitMode() const { return m_splitMode; }
    void               SetSplitMode(WorkbenchSplitMode aMode);

    void AttachLivePcbPlayer(KIWAY_PLAYER* aPcbPlayer);
    void DetachLivePcbPlayer(KIWAY_PLAYER* aPcbPlayer, wxWindow* aRestoreTab);
    void UpdateLivePcbTitle(const wxString& aBoardTitle);

    void ApplyTheme(bool aDark);
    void SyncChildBounds();

    void SetOnFocusPcbFullRequested(std::function<void()> aCb) { m_onFocusPcbFull = std::move(aCb); }
    void SetOnCloseSplitRequested(std::function<void()> aCb) { m_onCloseSplit = std::move(aCb); }
    void SetOnToggleSplitPropRequested(std::function<void()> aCb) { m_onToggleSplitProp = std::move(aCb); }
    void SetSplitPropShown(bool aShown);

private:
    enum class DragSash
    {
        None = 0,
        Sash1,
        Sash2
    };

    void onSize(wxSizeEvent& aEvt);
    void onPaint(wxPaintEvent& aEvt);
    void onLeftDown(wxMouseEvent& aEvt);
    void onLeftUp(wxMouseEvent& aEvt);
    void onMotion(wxMouseEvent& aEvt);
    void onCaptureLost(wxMouseCaptureLostEvent& aEvt);
    void onLeave(wxMouseEvent& aEvt);
    void onPcbHeaderPaint(wxPaintEvent& aEvt);

    DragSash hitTestSash(const wxPoint& aPos) const;

    wxPanel*                  m_primarySlot = nullptr;
    LIXTEEN_SCH_COMPARE_PANE* m_comparePane = nullptr;
    wxPanel*                  m_pcbSplitPane = nullptr;
    wxPanel*                  m_pcbHeaderBar = nullptr;
    wxPanel*                  m_pcbEmbedSlot = nullptr;
    MacToolbarButton*         m_pcbPropBtn = nullptr;
    MacToolbarButton*         m_pcbFocusBtn = nullptr;
    MacToolbarButton*         m_pcbCloseBtn = nullptr;
    bool                      m_splitPropShown = true;
    wxString                  m_pcbTitle = wxString::FromUTF8("PCB 实时对照");

    KIWAY_PLAYER*             m_attachedPcbPlayer = nullptr;
    WorkbenchSplitMode        m_splitMode = WorkbenchSplitMode::Single;
    bool                      m_darkTheme = true;

    double                    m_ratioH = 0.50;
    double                    m_ratioV = 0.50;
    double                    m_tripleRatio1 = 0.34;
    double                    m_tripleRatio2 = 0.67;

    wxRect                    m_sashRect1;
    wxRect                    m_sashRect2;
    DragSash                  m_draggingSash = DragSash::None;
    DragSash                  m_hoverSash = DragSash::None;

    std::function<void()>     m_onFocusPcbFull;
    std::function<void()>     m_onCloseSplit;
    std::function<void()>     m_onToggleSplitProp;
};

}  // namespace lixteen::wb
