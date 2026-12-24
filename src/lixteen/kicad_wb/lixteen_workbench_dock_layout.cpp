#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_dock_ux_controller.h"
#include "kicad_wb/lixteen_quick_grid_dialog.h"
#include "kicad_wb/lixteen_snap_popover.h"
#include <lixteen_snap_runtime.h>
#include <wx/popupwin.h>

using namespace lixteen::wb::host_detail;

namespace
{
std::string FriendlyPaneDisplayName(const std::string& aPaneKey)
{
    if (aPaneKey == "ProjectTree")
        return "工程树导航栏";
    if (aPaneKey == "LocalHistory")
        return "本地历史快照";
    if (aPaneKey == "LixteenMessagesPane")
        return "系统消息栏";
    if (aPaneKey == "LixteenCheckInspectorPane")
        return "规则与 AI 检查器";
    if (aPaneKey == "LixteenGlobalNetPane")
        return "全局网络查找侧边栏";
    if (aPaneKey == "LixteenAgentPane")
        return "AI 设计助手";
    if (aPaneKey == "ActiveProperties" || aPaneKey == "sch:Properties" || aPaneKey == "pcb:Properties")
        return "属性检查器面板";
    if (aPaneKey == "ActiveLayers" || aPaneKey == "pcb:LayersManager")
        return "PCB 图层与外观面板";
    if (aPaneKey == "ActiveSelectionFilter" || aPaneKey == "sch:SelectionFilter" || aPaneKey == "pcb:SelectionFilter")
        return "对象选择筛选器";
    return aPaneKey;
}

}  // namespace

bool LIXTEEN_WORKBENCH_HOST::restoreLeftHostedExtraPane(const std::string& aKey)
{
    auto it = m_leftHostedExtras.find(aKey);
    if (it == m_leftHostedExtras.end())
    {
        return false;
    }
    LeftHostedExtraPane rec = it->second;
    m_leftHostedExtras.erase(it);

    if (m_managerFrame && !m_managerFrame->IsBeingDeleted() && m_managerFrame->GetLeftDockHost())
    {
        m_managerFrame->GetLeftDockHost()->DetachExtraPanelTab(aKey);
        if (!m_appClosing && !m_managerFrame->IsClosing())
        {
            m_managerFrame->SyncLeftDockCaption();
        }
    }
    wxWindow* win        = rec.window.get();
    wxWindow* origParent = rec.originalParent.get();
    wxWindow* placeholder = rec.placeholder.get();
    // AUI still consults the pane on Update() and UnInit() while the
    // application is closing. Return its actual window before destroying the
    // temporary slot. If the owner is already tearing down, leave that child
    // under its parent instead of invalidating an outstanding pane pointer.
    if (origParent && !origParent->IsBeingDeleted() && rec.originalAui)
    {
        wxAuiPaneInfo& pane = rec.originalAui->GetPane(rec.originalPaneName);
        if (win && !win->IsBeingDeleted() && win->GetParent() != origParent)
            win->Reparent(origParent);

        if (pane.IsOk() && pane.window == placeholder)
        {
            if (!win || win->IsBeingDeleted() || win->GetParent() != origParent)
                return false;
            pane.window = win;
        }

        if (placeholder && !placeholder->IsBeingDeleted())
            placeholder->Destroy();
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CloseActiveLeftDockTab()
{
    if (!m_managerFrame || !m_managerFrame->GetLeftDockHost())
    {
        return false;
    }

    auto* leftHost = m_managerFrame->GetLeftDockHost();
    const std::string extraKey = leftHost->ActiveExtraTabKey();
    if (!extraKey.empty())
    {
        if (restoreLeftHostedExtraPane(extraKey))
        {
            // Ensure the detached pane stays hidden rather than popping back up on its original dock
            const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, extraKey);
            if (resolved.aui && resolved.hostWin)
            {
                wxAuiPaneInfo& p = resolved.aui->GetPane(resolved.paneName);
                if (p.IsOk())
                {
                    p.Show(false);
                    resolved.aui->Update();
                }
            }
            m_managerFrame->SyncLeftDockCaption();
            SyncToolbarChromeState();
            NotifyAuiLayoutChanged();
            return true;
        }
        return false;
    }

    if (leftHost->CloseActiveBuiltInTab())
    {
        m_managerFrame->SyncLeftDockCaption();
        SyncToolbarChromeState();
        NotifyAuiLayoutChanged();
        return true;
    }
    return false;
}

void LIXTEEN_WORKBENCH_HOST::restoreAllLeftHostedExtraPanes()
{
    std::vector<std::string> keys;
    keys.reserve(m_leftHostedExtras.size());
    for (const auto& [k, _] : m_leftHostedExtras)
    {
        keys.push_back(k);
    }
    for (const auto& k : keys)
    {
        restoreLeftHostedExtraPane(k);
    }
}

void LIXTEEN_WORKBENCH_HOST::restoreLeftHostedExtraPanesForParent(wxWindow* aParent)
{
    if (!aParent || m_leftHostedExtras.empty())
    {
        return;
    }
    std::vector<std::string> keys;
    for (const auto& [k, rec] : m_leftHostedExtras)
    {
        wxWindow* origParent = rec.originalParent.get();
        if (!origParent || origParent == aParent)
        {
            keys.push_back(k);
        }
    }
    for (const auto& k : keys)
    {
        restoreLeftHostedExtraPane(k);
    }
}

std::string LIXTEEN_WORKBENCH_HOST::ResolveStorageKeyForPane(
    wxAuiManager* aAui, const wxString& aPaneName) const
{
    if (!aAui || !m_managerFrame)
    {
        return {};
    }
    const wxScopedCharBuffer nb = aPaneName.ToUTF8();
    const std::string raw = nb ? std::string(nb.data(), nb.length()) : std::string();
    if (raw.empty())
    {
        return {};
    }
    if (aAui == &m_managerFrame->GetAuiManager())
    {
        if (raw == "ProjectTree" && m_managerFrame->GetLeftDockHost())
        {
            const std::string activeExtra = m_managerFrame->GetLeftDockHost()->ActiveExtraTabKey();
            if (!activeExtra.empty())
            {
                return activeExtra;
            }
        }
        return raw;
    }
    if (KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
        pcbPl && aAui == &pcbPl->GetAuiManager())
    {
        if (aPaneName == EDA_DRAW_FRAME::PropertiesPaneName())
            return "pcb:Properties";
        return "pcb:" + raw;
    }
    if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false);
        schPl && aAui == &schPl->GetAuiManager())
    {
        if (aPaneName == EDA_DRAW_FRAME::PropertiesPaneName())
            return "sch:Properties";
        return "sch:" + raw;
    }
    return raw;
}

wxString LIXTEEN_WORKBENCH_HOST::GetFriendlyTitleForKey(const std::string& aKey) const
{
    return wxString::FromUTF8(FriendlyPaneDisplayName(aKey));
}

wxString LIXTEEN_WORKBENCH_HOST::GetShortTabLabelForKey(const std::string& aKey) const
{
    if (aKey == "pcb:LayersManager" || aKey == "ActiveLayers")
        return wxString::FromUTF8("外观");
    if (aKey == "pcb:Properties" || aKey == "sch:Properties" || aKey == "ActiveProperties")
        return wxString::FromUTF8("属性");
    if (aKey == "LixteenAgentPane")
        return wxString::FromUTF8("AI助手");
    if (aKey == "LixteenMessagesPane")
        return wxString::FromUTF8("消息");
    if (aKey == "pcb:SelectionFilter" || aKey == "sch:SelectionFilter" || aKey == "ActiveSelectionFilter")
        return wxString::FromUTF8("筛选");
    if (aKey == "LocalHistory")
        return wxString::FromUTF8("历史");
    return wxString::FromUTF8(FriendlyPaneDisplayName(aKey));
}

bool LIXTEEN_WORKBENCH_HOST::IsPaneMovableKey(const std::string& aKey) const
{
    // Left single dock core ("ProjectTree" when viewing 工程/检查/查找) stays fixed on Left;
    // any other panel (外观 / 属性 / AI助手 / 消息 / 筛选) can freely move between Left tab / Right stack / Float!
    if (aKey.empty() || aKey == "ProjectTree" || aKey == "LixteenCheckInspectorPane" ||
        aKey == "LixteenGlobalNetPane")
    {
        return false;
    }
    return true;
}

int LIXTEEN_WORKBENCH_HOST::GetDefaultWidthDipForPane(const std::string& aKey) const
{
    if (aKey == "ProjectTree" || aKey == "LixteenCheckInspectorPane" || aKey == "LixteenGlobalNetPane")
        return std::min(LixteenScaleUiDip(272), 362);
    if (aKey == "LixteenAgentPane")
        return std::min(LixteenScaleUiDip(336), 442);
    if (aKey == "LixteenMessagesPane")
        return std::min(LixteenScaleUiDip(280), 360);
    if (aKey == "pcb:LayersManager" || aKey == "ActiveLayers")
        return std::min(LixteenScaleUiDip(224), 296);
    if (aKey == "pcb:Properties" || aKey == "sch:Properties" || aKey == "ActiveProperties")
        return std::min(LixteenScaleUiDip(236), 312);
    return std::min(LixteenScaleUiDip(240), 320);
}

int LIXTEEN_WORKBENCH_HOST::GetMinWidthDipForPane(const std::string& aKey) const
{
    if (aKey == "ProjectTree" || aKey == "LixteenCheckInspectorPane" || aKey == "LixteenGlobalNetPane")
        return 200;
    if (aKey == "LixteenAgentPane")
        return 250;
    if (aKey == "pcb:LayersManager" || aKey == "ActiveLayers" ||
        aKey == "pcb:Properties" || aKey == "sch:Properties" || aKey == "ActiveProperties" ||
        aKey == "pcb:SelectionFilter" || aKey == "sch:SelectionFilter")
        return 185;
    return 200;
}

bool LIXTEEN_WORKBENCH_HOST::HasOtherRightDockedPanes(const std::string& aExcludeKey) const
{
    if (!m_managerFrame)
    {
        return false;
    }
    auto checkAui = [&](wxAuiManager& aAui) -> bool
    {
        for (size_t i = 0; i < aAui.GetAllPanes().GetCount(); ++i)
        {
            const wxAuiPaneInfo& p = aAui.GetAllPanes().Item(i);
            if (!p.IsOk() || !p.IsShown() || !p.IsDocked() || p.IsToolbar() || !p.HasCaption())
            {
                continue;
            }
            if (p.dock_direction == wxAUI_DOCK_RIGHT)
            {
                const std::string k = ResolveStorageKeyForPane(&aAui, p.name);
                if (!k.empty() && k != aExcludeKey)
                {
                    return true;
                }
            }
        }
        return false;
    };

    if (checkAui(m_managerFrame->GetAuiManager()))
    {
        return true;
    }
    if (KIWAY_PLAYER* activePl = ActivePlayer())
    {
        if (checkAui(activePl->GetAuiManager()))
        {
            return true;
        }
    }
    return false;
}

void LIXTEEN_WORKBENCH_HOST::SetLiveSashResizing(bool aActive)
{
    m_liveSashResizing = aActive;
}

void LIXTEEN_WORKBENCH_HOST::CommitLiveSashResize(wxAuiManager& aAui)
{
    for (size_t i = 0; i < aAui.GetAllPanes().GetCount(); ++i)
    {
        wxAuiPaneInfo& p = aAui.GetAllPanes().Item(i);
        if (!p.IsOk() || !p.IsShown() || !p.IsDocked() || p.IsToolbar() || !p.window)
        {
            continue;
        }
        if (p.dock_direction == wxAUI_DOCK_LEFT || p.dock_direction == wxAUI_DOCK_RIGHT)
        {
            const wxSize actual = p.window->GetSize();
            if (actual.x > 80)
            {
                const int keepH = (actual.y > 60) ? actual.y : p.best_size.y;
                p.BestSize(actual.x, keepH);
                const std::string key = ResolveStorageKeyForPane(&aAui, p.name);
                if (!key.empty())
                {
                    m_userCustomWidthKeys.insert(key);
                }
            }
        }
    }
    if (m_dockUxController)
    {
        m_dockUxController->SyncAllStackedOrders();
    }
    if (!m_suppressLayoutSave && !isAutoTestModeActive())
    {
        CaptureCurrentPaneLayoutsToPrefs();
        SaveUiPreferences();
    }
}

void LIXTEEN_WORKBENCH_HOST::AutoFitWorkbenchPaneColumn(const std::string& aKey)
{
    if (!m_managerFrame)
    {
        return;
    }
    const bool inLeftHost = (aKey == "ProjectTree" || m_leftHostedExtras.count(aKey) > 0);
    const std::string targetKey = inLeftHost ? "ProjectTree" : aKey;
    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, targetKey);
    if (!resolved.aui || !resolved.hostWin)
    {
        return;
    }
    wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
    if (!pane.IsOk() || !pane.IsDocked() || !pane.window)
    {
        return;
    }

    int idealPx = resolved.hostWin->FromDIP(GetDefaultWidthDipForPane(aKey));

    // Measure actual content width for true content-aware auto-fit
    if (targetKey == "ProjectTree" && m_managerFrame->GetLeftDockHost())
    {
        auto* host = m_managerFrame->GetLeftDockHost();
        if (host->ActiveExtraTabKey().empty() && host->ActiveTab() == lixteen::wb::LeftDockTab::Projects)
        {
            if (PROJECT_TREE_PANE* tp = m_managerFrame->GetProjectTreePane(); tp && tp->GetTree())
            {
                wxInfoDC dc(tp->GetTree());
                dc.SetFont(tp->GetTree()->GetFont());
                int maxRowW = 0;
                auto walkTree = [&](auto& self, const wxTreeItemId& aId, int aDepth) -> void
                {
                    if (!aId.IsOk()) return;
                    const wxString lbl = tp->GetTree()->GetItemText(aId);
                    if (!lbl.IsEmpty())
                    {
                        int tw = 0, th = 0;
                        dc.GetTextExtent(lbl, &tw, &th);
                        maxRowW = std::max(maxRowW, tw + tp->FromDIP(42 + aDepth * 16));
                    }
                    if (!tp->GetTree()->IsExpanded(aId))
                    {
                        return;
                    }
                    wxTreeItemIdValue cookie;
                    for (wxTreeItemId ch = tp->GetTree()->GetFirstChild(aId, cookie);
                         ch.IsOk(); ch = tp->GetTree()->GetNextChild(aId, cookie))
                    {
                        self(self, ch, aDepth + 1);
                    }
                };
                walkTree(walkTree, tp->GetTree()->GetRootItem(), 0);
                if (maxRowW > 0)
                {
                    idealPx = maxRowW + tp->FromDIP(18);
                }
            }
        }
        else if (wxWindow* contentW = host->ContentParent())
        {
            const int bestX = contentW->GetBestSize().x;
            if (bestX > 0)
            {
                idealPx = std::max(idealPx, bestX + resolved.hostWin->FromDIP(16));
            }
        }
    }
    else
    {
        const int bestX = pane.window->GetBestSize().x;
        if (bestX > 0)
        {
            idealPx = std::max(resolved.hostWin->FromDIP(GetMinWidthDipForPane(aKey)),
                               bestX + resolved.hostWin->FromDIP(14));
        }
    }

    const int minPx = resolved.hostWin->FromDIP(GetMinWidthDipForPane(targetKey));
    const int hostW = resolved.hostWin->GetClientSize().x;
    const int maxPx = std::max(minPx + resolved.hostWin->FromDIP(60),
                               std::min({resolved.hostWin->FromDIP(420),
                                         static_cast<int>(std::lround(hostW * 0.36)),
                                         hostW - resolved.hostWin->FromDIP(360)}));
    const int finalPx = std::clamp(idealPx, minPx, maxPx);

    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    lixteen::wb::LixteenDockUxController::SetDockedColumnWidthPx(
        *resolved.aui, pane.dock_direction, pane.dock_layer, pane.dock_row, finalPx);
    m_userCustomWidthKeys.insert(targetKey);
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
    m_managerFrame->SetStatusText(
        wxString::Format(wxString::FromUTF8("已自适应「%s」栏宽：%d px"),
                         GetFriendlyTitleForKey(aKey), finalPx),
        0);
}

void LIXTEEN_WORKBENCH_HOST::ResetWorkbenchPaneWidth(const std::string& aKey)
{
    if (!m_managerFrame)
    {
        return;
    }
    const bool inLeftHost = (aKey == "ProjectTree" || m_leftHostedExtras.count(aKey) > 0);
    const std::string targetKey = inLeftHost ? "ProjectTree" : aKey;
    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, targetKey);
    if (!resolved.aui || !resolved.hostWin)
    {
        return;
    }
    wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
    if (!pane.IsOk() || !pane.IsDocked())
    {
        return;
    }

    const int defPx = resolved.hostWin->FromDIP(GetDefaultWidthDipForPane(targetKey));
    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    lixteen::wb::LixteenDockUxController::SetDockedColumnWidthPx(
        *resolved.aui, pane.dock_direction, pane.dock_layer, pane.dock_row, defPx);
    m_userCustomWidthKeys.erase(targetKey);
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
    m_managerFrame->SetStatusText(
        wxString::Format(wxString::FromUTF8("已恢复「%s」默认栏宽：%d px"),
                         GetFriendlyTitleForKey(targetKey), defPx),
        0);
}

void LIXTEEN_WORKBENCH_HOST::MoveStackedPaneVertical(const std::string& aKey, int aDelta)
{
    if (aDelta == 0)
    {
        return;
    }
    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, aKey);
    if (!resolved.aui)
    {
        return;
    }

    struct Slot { wxAuiPaneInfo* pane; int y; };
    std::vector<Slot> rightSlots;
    for (size_t i = 0; i < resolved.aui->GetAllPanes().GetCount(); ++i)
    {
        wxAuiPaneInfo& p = resolved.aui->GetAllPanes().Item(i);
        if (p.IsOk() && p.IsShown() && p.IsDocked() && !p.IsToolbar() && p.HasCaption() &&
            p.dock_direction == wxAUI_DOCK_RIGHT && p.window)
        {
            rightSlots.push_back({&p, p.window->GetPosition().y});
        }
    }
    if (rightSlots.size() < 2)
    {
        return;
    }
    std::sort(rightSlots.begin(), rightSlots.end(), [](const Slot& a, const Slot& b)
    {
        if (a.pane->dock_layer != b.pane->dock_layer) return a.pane->dock_layer < b.pane->dock_layer;
        if (a.pane->dock_row != b.pane->dock_row) return a.pane->dock_row < b.pane->dock_row;
        if (a.pane->dock_pos != b.pane->dock_pos) return a.pane->dock_pos < b.pane->dock_pos;
        return a.y < b.y;
    });

    int curIdx = -1;
    for (int i = 0; i < static_cast<int>(rightSlots.size()); ++i)
    {
        if (rightSlots[static_cast<size_t>(i)].pane->name == resolved.paneName)
        {
            curIdx = i;
            break;
        }
    }
    const int nextIdx = curIdx + (aDelta < 0 ? -1 : 1);
    if (curIdx < 0 || nextIdx < 0 || nextIdx >= static_cast<int>(rightSlots.size()))
    {
        return;
    }

    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    std::swap(rightSlots[static_cast<size_t>(curIdx)], rightSlots[static_cast<size_t>(nextIdx)]);
    const int baseLayer = rightSlots.front().pane->dock_layer;
    for (int i = 0; i < static_cast<int>(rightSlots.size()); ++i)
    {
        rightSlots[static_cast<size_t>(i)].pane->Layer(baseLayer).Row(0).Position(i);
    }
    resolved.aui->Update();
    if (m_dockUxController)
    {
        m_dockUxController->SyncAllStackedOrders();
    }
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
}

void LIXTEEN_WORKBENCH_HOST::TogglePaneFloatOrRestore(const std::string& aKey)
{
    if (!IsPaneMovableKey(aKey))
    {
        return;
    }
    const auto cur = GetWorkbenchPaneDock(aKey);
    if (!cur.has_value())
    {
        return;
    }
    if (*cur == LixteenPaneDockTarget::Floating)
    {
        LixteenPaneDockTarget restore = LixteenPaneDockTarget::Right;
        if (auto it = m_lastNonFloatDock.find(aKey); it != m_lastNonFloatDock.end() &&
            it->second != LixteenPaneDockTarget::Floating)
        {
            restore = it->second;
        }
        if (restore == LixteenPaneDockTarget::Left)
        {
            MovePaneToLeftSingleTab(aKey);
        }
        else
        {
            MovePaneToRightStacked(aKey, false);
        }
    }
    else
    {
        m_lastNonFloatDock[aKey] = *cur;
        const wxPoint pt = m_managerFrame
                               ? (m_managerFrame->GetScreenPosition() + m_managerFrame->FromDIP(wxPoint(260, 140)))
                               : wxPoint(200, 140);
        FloatPaneAtScreenPos(aKey, pt);
    }
}

bool LIXTEEN_WORKBENCH_HOST::MovePaneToLeftSingleTab(const std::string& aKey, bool aActivate)
{
    if (!m_managerFrame || !m_managerFrame->GetLeftDockHost())
    {
        return false;
    }
    if (aKey == "ProjectTree" || aKey == "LixteenCheckInspectorPane" || aKey == "LixteenGlobalNetPane")
    {
        if (aActivate && !m_managerFrame->ProjectTreePaneShown())
        {
            m_managerFrame->ToggleProjectTreePane();
        }
        if (aActivate)
        {
            if (aKey == "LixteenCheckInspectorPane")
                m_managerFrame->GetLeftDockHost()->SetActiveTab(lixteen::wb::LeftDockTab::Inspector, true);
            else if (aKey == "LixteenGlobalNetPane")
                m_managerFrame->GetLeftDockHost()->SetActiveTab(lixteen::wb::LeftDockTab::Search, true);
            else
                m_managerFrame->GetLeftDockHost()->SetActiveTab(lixteen::wb::LeftDockTab::Projects, true);
        }
        return true;
    }

    // Already hosted in Left single sidebar -> ensure original AUI slot stays hidden and activate its tab!
    if (m_leftHostedExtras.count(aKey) > 0)
    {
        const auto& rec = m_leftHostedExtras[aKey];
        if (rec.originalAui)
        {
            wxAuiPaneInfo& origPane = rec.originalAui->GetPane(rec.originalPaneName);
            if (origPane.IsOk() && origPane.IsShown())
            {
                origPane.Show(false);
                rec.originalAui->Update();
            }
        }
        if (aActivate)
        {
            if (!m_managerFrame->ProjectTreePaneShown())
            {
                m_managerFrame->ToggleProjectTreePane();
            }
            m_managerFrame->GetLeftDockHost()->SetActiveExtraTabByKey(aKey, true);
            m_managerFrame->SyncLeftDockCaption();
        }
        return true;
    }

    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, aKey);
    if (!resolved.aui || !resolved.hostWin)
    {
        return false;
    }
    wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
    if (!pane.IsOk() || !pane.window)
    {
        return false;
    }

    const bool restoring = m_suppressLayoutSave;
    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    LeftHostedExtraPane rec;
    rec.storageKey       = resolved.storageKey;
    rec.originalParent   = pane.window->GetParent();
    rec.originalAui      = resolved.aui;
    rec.originalPaneName = resolved.paneName;
    rec.window           = pane.window;

    // Swap original AUI slot to a hidden 0x0 placeholder BEFORE reparenting rec.window
    // into LeftDockHost, so subsequent originalAui->Update() calls NEVER hide rec.window!
    wxWindow* placeholder = new wxWindow(rec.originalParent, wxID_ANY, wxDefaultPosition, wxSize(0, 0), wxNO_BORDER);
    placeholder->Hide();
    rec.placeholder = placeholder;
    pane.window     = placeholder;
    pane.Dock().Show(false);
    resolved.aui->Update();

    auto* leftHost = m_managerFrame->GetLeftDockHost();
    syncLeftDockDocumentScopes(ActiveDocumentKind());
    if (!leftHost->AttachExtraPanelTab(rec.storageKey,
                                       GetShortTabLabelForKey(rec.storageKey),
                                       GetFriendlyTitleForKey(rec.storageKey),
                                       rec.window, aActivate))
    {
        pane.window = rec.window;
        if (!placeholder->IsBeingDeleted())
            placeholder->Destroy();
        pane.Show(true);
        resolved.aui->Update();
        return false;
    }

    m_leftHostedExtras[rec.storageKey] = rec;
    m_lastNonFloatDock[rec.storageKey] = LixteenPaneDockTarget::Left;

    if (aActivate && !m_managerFrame->ProjectTreePaneShown())
    {
        m_managerFrame->ToggleProjectTreePane();
    }
    m_managerFrame->SyncLeftDockCaption();
    m_managerFrame->GetAuiManager().Update();

    // The outer restore will sync all docks. Do not rewrite saved layout
    // preferences from the partially attached editor during that operation.
    if (restoring)
        return true;

    if (m_dockUxController)
    {
        m_dockUxController->SyncAllStackedOrders();
    }
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
    SyncToolbarChromeState();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::MovePaneToRightStacked(const std::string& aKey, bool aInsertTop)
{
    if (!IsPaneMovableKey(aKey))
    {
        return false;
    }
    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    restoreLeftHostedExtraPane(aKey);

    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, aKey);
    if (!resolved.aui || !resolved.hostWin)
    {
        return false;
    }
    wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
    if (!pane.IsOk())
    {
        return false;
    }

    resolved.aui->SetFlags(SanitizeSmoothAuiFlags(resolved.aui->GetFlags()));
    pane.Movable(true)
        .Floatable(true)
        .LeftDockable(false)
        .RightDockable(true)
        .BottomDockable(false)
        .TopDockable(false)
        .CloseButton(true);

    int maxPos = -1;
    for (size_t i = 0; i < resolved.aui->GetAllPanes().GetCount(); ++i)
    {
        wxAuiPaneInfo& other = resolved.aui->GetAllPanes().Item(i);
        if (other.IsOk() && other.IsShown() && other.IsDocked() && !other.IsToolbar() &&
            other.dock_direction == wxAUI_DOCK_RIGHT && other.name != pane.name)
        {
            if (aInsertTop)
            {
                other.Position(other.dock_pos + 1);
            }
            maxPos = std::max(maxPos, other.dock_pos);
        }
    }

    const int minW  = resolved.hostWin->FromDIP(GetMinWidthDipForPane(resolved.storageKey));
    const int defW  = resolved.hostWin->FromDIP(GetDefaultWidthDipForPane(resolved.storageKey));
    const int keepW = (pane.best_size.x >= minW) ? pane.best_size.x : defW;
    pane.Dock()
        .Right()
        .Layer(resolved.defaultLayer)
        .Row(0)
        .Position(aInsertTop ? 0 : (maxPos + 1))
        .MinSize(minW, resolved.hostWin->FromDIP(110))
        .BestSize(keepW, pane.best_size.y > 80 ? pane.best_size.y : resolved.hostWin->FromDIP(240))
        .Show(true);

    m_lastNonFloatDock[resolved.storageKey] = LixteenPaneDockTarget::Right;
    resolved.aui->Update();
    if (m_dockUxController)
    {
        m_dockUxController->SyncAllStackedOrders();
    }
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
    SyncToolbarChromeState();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::FloatPaneAtScreenPos(const std::string& aKey, const wxPoint& aScreenPos)
{
    if (!IsPaneMovableKey(aKey))
    {
        return false;
    }
    if (const auto prev = GetWorkbenchPaneDock(aKey); prev.has_value() && *prev != LixteenPaneDockTarget::Floating)
    {
        m_lastNonFloatDock[aKey] = *prev;
    }

    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    restoreLeftHostedExtraPane(aKey);

    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, aKey);
    if (!resolved.aui || !resolved.hostWin)
    {
        return false;
    }
    wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
    if (!pane.IsOk())
    {
        return false;
    }

    resolved.aui->SetFlags(SanitizeSmoothAuiFlags(resolved.aui->GetFlags()));
    pane.Movable(true)
        .Floatable(true)
        .LeftDockable(false)
        .RightDockable(true)
        .BottomDockable(false)
        .TopDockable(false)
        .CloseButton(true);

    wxSize fltSz = pane.floating_size;
    if (!fltSz.IsFullySpecified() || fltSz.x < 160 || fltSz.y < 160)
    {
        fltSz = (resolved.storageKey == "LixteenMessagesPane")
                    ? resolved.hostWin->FromDIP(wxSize(560, 240))
                    : resolved.hostWin->FromDIP(wxSize(360, 520));
    }

    wxPoint fltPos(aScreenPos.x - fltSz.x / 2, aScreenPos.y - resolved.hostWin->FromDIP(18));
    if (int dIdx = wxDisplay::GetFromPoint(aScreenPos); dIdx != wxNOT_FOUND)
    {
        const wxRect work = wxDisplay(static_cast<unsigned>(dIdx)).GetClientArea();
        fltPos.x = std::clamp(fltPos.x, work.GetLeft() + 8, std::max(work.GetLeft() + 8, work.GetRight() - fltSz.x - 8));
        fltPos.y = std::clamp(fltPos.y, work.GetTop() + 8, std::max(work.GetTop() + 8, work.GetBottom() - fltSz.y - 8));
    }

    pane.Float().FloatingSize(fltSz).FloatingPosition(fltPos).Show(true);
    resolved.aui->Update();
    SyncAllFloatingFramesChrome(this, m_uiPrefs.dark_ui);
    if (m_dockUxController)
    {
        m_dockUxController->SyncAllStackedOrders();
    }
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
    SyncToolbarChromeState();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::QueryEditorStatusReadout(FRAME_T aFrameType, EditorStatusReadout& aOut) const
{
    aOut = {};
    if (!m_managerFrame)
    {
        return false;
    }
    KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(aFrameType, false);
    if (!pl)
    {
        return false;
    }
    wxStatusBar* sb = pl->GetStatusBar();
    if (!sb || sb->GetFieldsCount() < 6)
    {
        return false;
    }
    aOut.zoom   = sb->GetStatusText(1).Trim(true).Trim(false);
    aOut.coords = sb->GetStatusText(2).Trim(true).Trim(false);
    aOut.delta  = sb->GetStatusText(3).Trim(true).Trim(false);
    aOut.grid   = sb->GetStatusText(4).Trim(true).Trim(false);
    aOut.units  = sb->GetStatusText(5).Trim(true).Trim(false);
    return !aOut.coords.IsEmpty() || !aOut.grid.IsEmpty() || !aOut.zoom.IsEmpty();
}

void LIXTEEN_WORKBENCH_HOST::ShowEditorGridPickerMenu(
    FRAME_T aFrameType, wxWindow* aAnchor, const wxPoint& aPos)
{
    if (!m_managerFrame)
    {
        return;
    }
    KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(aFrameType, false);
    auto* df = dynamic_cast<EDA_DRAW_FRAME*>(pl);
    if (!df || !df->config())
    {
        return;
    }
    auto* winCfg = df->GetWindowSettings(df->config());
    if (!winCfg)
    {
        return;
    }
    const GRID_SETTINGS& gs = winCfg->grid;
    if (gs.grids.empty())
    {
        return;
    }

    using lixteen::wb::LixteenMenuEntry;
    using lixteen::wb::MacIconId;
    using lixteen::wb::MacSemanticTint;

    std::vector<LixteenMenuEntry> items;
    LixteenMenuEntry hdr;
    hdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
    hdr.label = wxString::FromUTF8("切换画布栅格 (G 循环切换)");
    hdr.tint  = MacSemanticTint::Blue;
    items.push_back(std::move(hdr));

    const int maxItems = std::min(static_cast<int>(gs.grids.size()), 12);
    for (int i = 0; i < maxItems; ++i)
    {
        LixteenMenuEntry e;
        e.kind      = LixteenMenuEntry::Kind::Action;
        e.label     = gs.grids[static_cast<size_t>(i)].UserUnitsMessageText(df, false);
        e.icon      = MacIconId::GridUnit;
        e.checkable = true;
        e.radio     = true;
        e.checked   = (i == gs.last_size_idx);
        e.action    = [this, aFrameType, idx = i]()
        {
            if (!m_managerFrame)
                return;
            if (auto* ed = dynamic_cast<EDA_DRAW_FRAME*>(m_managerFrame->Kiway().Player(aFrameType, false)))
            {
                if (TOOL_MANAGER* tm = ed->GetToolManager())
                {
                    tm->RunAction(ACTIONS::gridPreset, idx);
                    ed->UpdateGridSelectBox();
                    ed->DisplayGridMsg();
                    RefreshEditorBottomStrips(false);
                }
            }
        };
        items.push_back(std::move(e));
    }

    LixteenMenuEntry sep;
    sep.kind = LixteenMenuEntry::Kind::Separator;
    items.push_back(std::move(sep));

    LixteenMenuEntry visItem;
    visItem.kind      = LixteenMenuEntry::Kind::Action;
    visItem.label     = wxString::FromUTF8("显示背景栅格");
    visItem.icon      = MacIconId::GridUnit;
    visItem.checkable = true;
    visItem.checked   = gs.show;
    visItem.action    = [this, aFrameType]()
    {
        if (!m_managerFrame) return;
        if (auto* ed = dynamic_cast<EDA_DRAW_FRAME*>(m_managerFrame->Kiway().Player(aFrameType, false)))
        {
            if (TOOL_MANAGER* tm = ed->GetToolManager())
            {
                tm->RunAction(ACTIONS::toggleGrid, true);
                ed->Refresh();
            }
        }
    };
    items.push_back(std::move(visItem));

    LixteenMenuEntry propsItem;
    propsItem.kind         = LixteenMenuEntry::Kind::Action;
    propsItem.label        = wxString::FromUTF8("栅格属性与自定义...");
    propsItem.shortcutHint = wxS("Shift+G");
    propsItem.icon     = MacIconId::SettingsGear;
    propsItem.action   = [this, aFrameType]()
    {
        OpenQuickGridPropertiesDialog(aFrameType);
    };
    items.push_back(std::move(propsItem));

    wxWindow* anchor = aAnchor ? aAnchor : static_cast<wxWindow*>(m_managerFrame);
    lixteen::wb::ShowLixteenPopupMenu(anchor, items, aPos);
}

void LIXTEEN_WORKBENCH_HOST::ShowEditorSnapPopover(
    FRAME_T aFrameType, wxWindow* aAnchor, const wxPoint& aPos)
{
    wxWindow* anchor = aAnchor ? aAnchor : static_cast<wxWindow*>(m_managerFrame);
    if (!anchor)
        return;

    lixteen::wb::ShowLixteenSnapPopover(aFrameType, anchor, aPos, this);
    RefreshEditorBottomStrips(false);
}

void LIXTEEN_WORKBENCH_HOST::ApplyAndPersistSnapConfig(
    const lixteen::contracts::SnapConfigState& aCfg, bool aBroadcast)
{
    lixteen::contracts::SnapConfigState clean = aCfg;
    lixteen::contracts::SanitizeSnapConfig(clean);
    LixteenSetSnapConfig(clean);
    m_uiPrefs.snap_config_json = lixteen::contracts::EncodeSnapConfigJson(clean);
    SaveUiPreferences();
    RefreshEditorBottomStrips(false);

    if (aBroadcast && m_managerFrame)
    {
        for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
        {
            if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
            {
                pl->Refresh();
            }
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::ApplyLeftDragDirectMove(bool aDirectMove)
{
    if (COMMON_SETTINGS* cfg = Pgm().GetCommonSettings())
    {
        cfg->m_Input.drag_left =
            aDirectMove ? MOUSE_DRAG_ACTION::DRAG_ANY : MOUSE_DRAG_ACTION::DRAG_SELECTED;
        Pgm().GetSettingsManager().Save(cfg);
    }

    if (m_managerFrame)
    {
        for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
        {
            if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
            {
                std::string syncMsg = "LIXTEEN_SYNC_PREFS";
                m_managerFrame->Kiway().ExpressMail(ft, MAIL_CROSS_PROBE, syncMsg, m_managerFrame);
            }
        }
    }
}

bool LIXTEEN_WORKBENCH_HOST::IsLeftDragDirectMove() const
{
    if (const COMMON_SETTINGS* cfg = Pgm().GetCommonSettings())
        return cfg->m_Input.drag_left == MOUSE_DRAG_ACTION::DRAG_ANY;
    return true;
}

void LIXTEEN_WORKBENCH_HOST::OpenQuickGridPropertiesDialog(FRAME_T aFrameType)
{
    if (!m_managerFrame)
    {
        return;
    }
    auto* df = dynamic_cast<EDA_DRAW_FRAME*>(m_managerFrame->Kiway().Player(aFrameType, false));
    if (!df)
    {
        df = dynamic_cast<EDA_DRAW_FRAME*>(ActivePlayer());
    }
    if (!df)
    {
        return;
    }
    lixteen::wb::ShowLixteenQuickGridDialog(m_managerFrame, df, this);
}

bool LIXTEEN_WORKBENCH_HOST::IsWorkbenchPaneShown(const std::string& aPaneKey) const
{
    if (!m_managerFrame)
    {
        return false;
    }
    const ResolvedAuiPane resolved =
        ResolveWorkbenchAuiPane(const_cast<LIXTEEN_WORKBENCH_HOST*>(this), aPaneKey);
    const std::string key = !resolved.storageKey.empty() ? resolved.storageKey : aPaneKey;

    if (m_leftHostedExtras.count(key) > 0)
    {
        return m_managerFrame->ProjectTreePaneShown() &&
               m_managerFrame->GetLeftDockHost() &&
               m_managerFrame->GetLeftDockHost()->ActiveExtraTabKey() == key;
    }
    if (!resolved.aui)
    {
        return false;
    }
    const wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
    return pane.IsOk() && pane.IsShown();
}

bool LIXTEEN_WORKBENCH_HOST::SetWorkbenchPaneShown(const std::string& aPaneKey, bool aShow)
{
    if (!m_managerFrame)
    {
        return false;
    }
    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, aPaneKey);
    const std::string key = !resolved.storageKey.empty() ? resolved.storageKey : aPaneKey;
    const bool inLeftHost = (m_leftHostedExtras.count(key) > 0);

    if (aShow)
    {
        if (inLeftHost)
        {
            // Never open the original Right/Floating AUI slot while the window is reparented
            // inside LeftDockHost (prevents duplicate left + right rendering).
            return MovePaneToLeftSingleTab(key, true);
        }
        const auto prefIt = m_lastNonFloatDock.find(key);
        if (IsPaneMovableKey(key) && prefIt != m_lastNonFloatDock.end() &&
            prefIt->second == LixteenPaneDockTarget::Left)
        {
            return MovePaneToLeftSingleTab(key, true);
        }
        if (!resolved.aui)
        {
            return false;
        }
        wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
        if (!pane.IsOk())
        {
            return false;
        }
        if (pane.window && resolved.hostWin && pane.window->GetParent() != resolved.hostWin)
        {
            pane.window->Reparent(resolved.hostWin);
        }
        ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
        pane.Show(true);
        resolved.aui->Update();
        if (m_dockUxController)
        {
            m_dockUxController->SyncAllStackedOrders();
        }
        CaptureCurrentPaneLayoutsToPrefs();
        SaveUiPreferences();
        SyncToolbarChromeState();
        return true;
    }

    // Hide cleanly without leaving an orphaned duplicate slot on either side.
    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    if (inLeftHost)
    {
        m_lastNonFloatDock[key] = LixteenPaneDockTarget::Left;
        restoreLeftHostedExtraPane(key);
    }
    if (resolved.aui)
    {
        wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
        if (pane.IsOk() && pane.IsShown())
        {
            pane.Show(false);
            resolved.aui->Update();
        }
    }
    if (inLeftHost)
    {
        m_managerFrame->SyncLeftDockCaption();
        m_managerFrame->GetAuiManager().Update();
    }
    if (m_dockUxController)
    {
        m_dockUxController->SyncAllStackedOrders();
    }
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
    SyncToolbarChromeState();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SetWorkbenchPaneDock(
    const std::string& aPaneKey, LixteenPaneDockTarget aTarget)
{
    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, aPaneKey);
    const std::string key = !resolved.storageKey.empty() ? resolved.storageKey : aPaneKey;

    if (aTarget == LixteenPaneDockTarget::Left)
    {
        return MovePaneToLeftSingleTab(key);
    }
    if (aTarget == LixteenPaneDockTarget::Floating)
    {
        const wxPoint pt = m_managerFrame
                               ? (m_managerFrame->GetScreenPosition() + m_managerFrame->FromDIP(wxPoint(260, 140)))
                               : wxPoint(200, 140);
        return FloatPaneAtScreenPos(key, pt);
    }
    // Bottom dock is disabled (bottom strip is fixed to sheet tabs / PCB layers + coords/grid):
    // route Right (and any legacy Bottom request) cleanly to Right stacked dock!
    return MovePaneToRightStacked(key, false);
}

std::optional<LixteenPaneDockTarget> LIXTEEN_WORKBENCH_HOST::GetWorkbenchPaneDock(
    const std::string& aPaneKey) const
{
    const ResolvedAuiPane resolved =
        ResolveWorkbenchAuiPane(const_cast<LIXTEEN_WORKBENCH_HOST*>(this), aPaneKey);
    const std::string key = !resolved.storageKey.empty() ? resolved.storageKey : aPaneKey;

    if (m_leftHostedExtras.count(key) > 0)
    {
        return LixteenPaneDockTarget::Left;
    }
    if (!resolved.aui)
    {
        return std::nullopt;
    }
    const wxAuiPaneInfo& pane = resolved.aui->GetPane(resolved.paneName);
    if (!pane.IsOk())
    {
        return std::nullopt;
    }
    if (pane.IsFloating())
    {
        return LixteenPaneDockTarget::Floating;
    }
    if (pane.dock_direction == wxAUI_DOCK_LEFT)
    {
        return LixteenPaneDockTarget::Left;
    }
    return LixteenPaneDockTarget::Right;
}

bool LIXTEEN_WORKBENCH_HOST::ShowPaneDockPopupMenu(
    const std::string& aPaneKey, wxWindow* aAnchor, const wxPoint& aPos)
{
    const ResolvedAuiPane resolved = ResolveWorkbenchAuiPane(this, aPaneKey);
    const std::string key = !resolved.storageKey.empty() ? resolved.storageKey : aPaneKey;
    const bool inLeftExtra = (m_leftHostedExtras.count(key) > 0);
    if (!inLeftExtra && !resolved.aui)
    {
        return false;
    }
    const wxAuiPaneInfo* panePtr = resolved.aui ? &resolved.aui->GetPane(resolved.paneName) : nullptr;
    if (!inLeftExtra && (!panePtr || !panePtr->IsOk()))
    {
        return false;
    }

    const auto curDir   = GetWorkbenchPaneDock(key);
    const bool shown    = inLeftExtra ? true : (panePtr && panePtr->IsShown());
    const bool movable  = IsPaneMovableKey(key);

    using lixteen::wb::LixteenMenuEntry;
    using lixteen::wb::MacIconId;
    using lixteen::wb::MacSemanticTint;

    auto mkHdr = [](const std::string& aText, MacSemanticTint aTint)
    {
        LixteenMenuEntry e;
        e.kind  = LixteenMenuEntry::Kind::SectionHeader;
        e.label = wxString::FromUTF8(aText);
        e.tint  = aTint;
        return e;
    };
    auto mkSep = []()
    {
        LixteenMenuEntry e;
        e.kind = LixteenMenuEntry::Kind::Separator;
        return e;
    };
    auto mkRadio = [](const char* aText, bool aChecked, MacIconId aIcon, MacSemanticTint aTint,
                      std::function<void()> aFn)
    {
        LixteenMenuEntry e;
        e.kind      = LixteenMenuEntry::Kind::Action;
        e.label     = wxString::FromUTF8(aText);
        e.icon      = aIcon;
        e.tint      = aTint;
        e.checkable = true;
        e.checked   = aChecked;
        e.radio     = true;
        e.action    = std::move(aFn);
        return e;
    };
    auto mkAct = [](const char* aText, MacIconId aIcon, MacSemanticTint aTint,
                    std::function<void()> aFn, bool aEnabled = true)
    {
        LixteenMenuEntry e;
        e.kind    = LixteenMenuEntry::Kind::Action;
        e.label   = wxString::FromUTF8(aText);
        e.icon    = aIcon;
        e.tint    = aTint;
        e.enabled = aEnabled;
        e.action  = std::move(aFn);
        return e;
    };

    std::vector<LixteenMenuEntry> items;
    const std::string hdr = "停靠与栏宽 · " + FriendlyPaneDisplayName(key);
    items.push_back(mkHdr(hdr, MacSemanticTint::Blue));

    if (movable)
    {
        // 3-way dock choices ONLY (No Bottom — bottom is dedicated to sheets/layers + coords/grid!)
        items.push_back(mkRadio(
            "并入左侧单栏（下部标签切换）",
            curDir == LixteenPaneDockTarget::Left,
            MacIconId::SidebarLeft,
            MacSemanticTint::None,
            [this, key]() { MovePaneToLeftSingleTab(key); }));
        items.push_back(mkRadio(
            "停靠在工作台右侧",
            curDir == LixteenPaneDockTarget::Right,
            MacIconId::SidebarRight,
            MacSemanticTint::None,
            [this, key]() { MovePaneToRightStacked(key, false); }));
        items.push_back(mkRadio(
            "独立浮动窗口（双击标题栏可归位）",
            curDir == LixteenPaneDockTarget::Floating,
            MacIconId::SplitScreen,
            MacSemanticTint::Blue,
            [this, key]() { TogglePaneFloatOrRestore(key); }));
    }

    // Stacked layer vertical reorder (↑ 上移一层 / ↓ 下移一层) when stacked on Right side
    if (!inLeftExtra && resolved.aui && curDir == LixteenPaneDockTarget::Right)
    {
        if (auto* art = dynamic_cast<lixteen::wb::LixteenAuiDockArt*>(resolved.aui->GetArtProvider()))
        {
            if (m_dockUxController)
            {
                m_dockUxController->SyncAllStackedOrders();
            }
            int stackIdx = -1, stackCnt = 0;
            if (art->GetPaneStackPosition(resolved.paneName, stackIdx, stackCnt) && stackCnt > 1)
            {
                items.push_back(mkSep());
                items.push_back(mkHdr("分层上下顺序", MacSemanticTint::None));
                items.push_back(mkAct(
                    "↑ 上移一层",
                    MacIconId::None,
                    MacSemanticTint::None,
                    [this, key]() { MoveStackedPaneVertical(key, -1); },
                    stackIdx > 0));
                items.push_back(mkAct(
                    "↓ 下移一层",
                    MacIconId::None,
                    MacSemanticTint::None,
                    [this, key]() { MoveStackedPaneVertical(key, +1); },
                    stackIdx + 1 < stackCnt));
            }
        }
    }

    items.push_back(mkSep());
    items.push_back(mkAct(
        "自适应内容栏宽（双击分割条）",
        MacIconId::ZoomFit,
        MacSemanticTint::None,
        [this, key]() { AutoFitWorkbenchPaneColumn(key); }));
    items.push_back(mkAct(
        "恢复默认栏宽",
        MacIconId::Refresh,
        MacSemanticTint::None,
        [this, key]() { ResetWorkbenchPaneWidth(key); }));

    items.push_back(mkSep());
    items.push_back(mkAct(
        shown ? "隐藏 / 收起此面板" : "显示此面板",
        MacIconId::None,
        MacSemanticTint::None,
        [this, resolved, key, inLeftExtra, shown]()
        {
            if (inLeftExtra)
            {
                restoreLeftHostedExtraPane(key);
                if (resolved.aui)
                {
                    wxAuiPaneInfo& p = resolved.aui->GetPane(resolved.paneName);
                    if (p.IsOk())
                    {
                        p.Show(false);
                        resolved.aui->Update();
                    }
                }
            }
            else if (resolved.aui)
            {
                wxAuiPaneInfo& p = resolved.aui->GetPane(resolved.paneName);
                if (p.IsOk())
                {
                    p.Show(!shown);
                    resolved.aui->Update();
                }
            }
            if (m_dockUxController)
            {
                m_dockUxController->SyncAllStackedOrders();
            }
            CaptureCurrentPaneLayoutsToPrefs();
            SaveUiPreferences();
            SyncToolbarChromeState();
        }));

    items.push_back(mkSep());
    items.push_back(mkAct(
        "恢复默认工作台布局",
        MacIconId::SplitScreen,
        MacSemanticTint::Amber,
        [this]() { ResetWorkbenchLayoutToDefault(); }));

    wxWindow* anchor = aAnchor ? aAnchor : static_cast<wxWindow*>(m_managerFrame);
    if (!anchor)
    {
        return false;
    }
    lixteen::wb::ShowLixteenPopupMenu(anchor, items, aPos);
    return true;
}

void LIXTEEN_WORKBENCH_HOST::NotifyAuiLayoutChanged()
{
    if (!m_uiLayoutInitialized || !m_managerFrame || m_liveSashResizing)
    {
        return;
    }
    if (m_suppressLayoutSave || isAutoTestModeActive())
    {
        return;
    }
    m_layoutSaveDirty = true;
    if (!m_layoutSaveTimer)
    {
        m_layoutSaveTimer = new wxTimer();
        m_layoutSaveTimer->Bind(wxEVT_TIMER, [this](wxTimerEvent&)
        {
            FlushAuiLayoutPersistence();
        });
    }
    m_layoutSaveTimer->StartOnce(350);
}

void LIXTEEN_WORKBENCH_HOST::FlushAuiLayoutPersistence()
{
    if (!m_layoutSaveDirty || !m_uiLayoutInitialized || m_suppressLayoutSave || isAutoTestModeActive())
    {
        return;
    }
    m_layoutSaveDirty = false;
    CaptureCurrentPaneLayoutsToPrefs();
    SaveUiPreferences();
}

void LIXTEEN_WORKBENCH_HOST::CaptureCurrentPaneLayoutsToPrefs()
{
    if (!m_managerFrame)
    {
        return;
    }
    nlohmann::json obj = ParsePaneLayoutsObject(m_uiPrefs.pane_layouts_json);

    auto recordPane = [this, &obj](const std::string& aKey, const wxAuiPaneInfo& aPane)
    {
        if (m_leftHostedExtras.count(aKey) > 0)
        {
            obj[aKey] = {
                {"dir", "left_tab"},
                {"shown", true},
            };
            return;
        }
        if (!aPane.IsOk())
        {
            return;
        }
        std::string dir = "right";
        if (aPane.IsFloating())
            dir = "floating";
        else if (aPane.dock_direction == wxAUI_DOCK_LEFT)
            dir = "left";
        else if (aPane.dock_direction == wxAUI_DOCK_TOP)
            dir = "top";

        int saveBestW = aPane.best_size.x;
        int saveBestH = aPane.best_size.y;
        if (aPane.IsDocked() && aPane.IsShown() && aPane.window)
        {
            const wxSize actual = aPane.window->GetSize();
            if (actual.x > 80)
                saveBestW = actual.x;
            if (actual.y > 60)
                saveBestH = actual.y;
        }

        obj[aKey] = {
            {"dir", dir},
            {"layer", aPane.dock_layer},
            {"pos", aPane.dock_pos},
            {"row", aPane.dock_row},
            {"proportion", aPane.dock_proportion},
            {"float_x", aPane.floating_pos.x},
            {"float_y", aPane.floating_pos.y},
            {"float_w", aPane.floating_size.x},
            {"float_h", aPane.floating_size.y},
            {"best_w", saveBestW},
            {"best_h", saveBestH},
            {"shown", aPane.IsShown()},
        };
    };

    wxAuiManager& mgrAui = m_managerFrame->GetAuiManager();
    for (const char* name : {"ProjectTree", "LocalHistory", "LixteenMessagesPane", "LixteenAgentPane"})
    {
        recordPane(name, mgrAui.GetPane(wxString::FromUTF8(name)));
    }
    obj.erase("LixteenCheckInspectorPane");
    obj.erase("LixteenGlobalNetPane");

    for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
    {
        KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false);
        if (!pl)
        {
            continue;
        }
        const std::string prefix = (ft == FRAME_PCB_EDITOR) ? "pcb:" : "sch:";
        wxAuiManager&     edAui  = pl->GetAuiManager();
        recordPane(prefix + "Properties", edAui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName()));
        recordPane(prefix + "SelectionFilter", edAui.GetPane(wxS("SelectionFilter")));
        if (ft == FRAME_PCB_EDITOR)
        {
            recordPane(prefix + "LayersManager", edAui.GetPane(wxS("LayersManager")));
        }
    }

    m_uiPrefs.pane_layouts_json = obj.dump();
}

void LIXTEEN_WORKBENCH_HOST::ApplySavedPaneLayoutsFromPrefs()
{
    if (!m_managerFrame)
    {
        return;
    }
    const nlohmann::json obj = ParsePaneLayoutsObject(m_uiPrefs.pane_layouts_json);
    if (obj.empty())
    {
        return;
    }

    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    wxAuiManager&            mgrAui     = m_managerFrame->GetAuiManager();
    bool                     mgrChanged = false;
    for (const char* name : {"ProjectTree", "LocalHistory", "LixteenMessagesPane", "LixteenAgentPane"})
    {
        if (obj.contains(name) && obj[name].is_object())
        {
            const std::string savedDir = obj[name].value("dir", std::string());
            if (savedDir == "left_tab" && std::string(name) != "ProjectTree")
            {
                m_lastNonFloatDock[name] = LixteenPaneDockTarget::Left;
                if (obj[name].value("shown", true))
                {
                    MovePaneToLeftSingleTab(name, false);
                    mgrChanged = true;
                }
                else
                {
                    wxAuiPaneInfo& p = mgrAui.GetPane(wxString::FromUTF8(name));
                    if (p.IsOk() && p.IsShown())
                    {
                        p.Show(false);
                        mgrChanged = true;
                    }
                }
                continue;
            }
            wxAuiPaneInfo& p = mgrAui.GetPane(wxString::FromUTF8(name));
            if (ApplySavedEntryToAuiPane(p, obj[name]))
            {
                if (obj[name].value("best_w", -1) > 100)
                {
                    m_userCustomWidthKeys.insert(name);
                }
                mgrChanged = true;
            }
        }
    }
    if (mgrChanged)
    {
        mgrAui.Update();
        SyncAllFloatingFramesChrome(this, m_uiPrefs.dark_ui);
        if (m_dockUxController)
        {
            m_dockUxController->SyncAllStackedOrders();
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::ResetWorkbenchLayoutToDefault()
{
    if (!m_managerFrame)
    {
        return;
    }

    ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
    restoreAllLeftHostedExtraPanes();
    m_userCustomWidthKeys.clear();
    m_lastNonFloatDock.clear();
    wxAuiManager&            mgrAui = m_managerFrame->GetAuiManager();

    auto unlockPane = [](wxAuiPaneInfo& aPane, bool aIsLeftCore = false)
    {
        if (aPane.IsOk())
        {
            aPane.Movable(true)
                .Floatable(!aIsLeftCore)
                .LeftDockable(aIsLeftCore)
                .RightDockable(!aIsLeftCore)
                .BottomDockable(false)
                .TopDockable(false)
                .CloseButton(true);
        }
    };

    if (wxAuiPaneInfo& tree = mgrAui.GetPane(wxS("ProjectTree")); tree.IsOk())
    {
        const int treeW = std::min(LixteenScaleUiDip(272), 362);
        unlockPane(tree, true);
        tree.Dock().Left().Layer(1).Row(0).Position(0)
            .MinSize(m_managerFrame->FromDIP(wxSize(200, 80)))
            .BestSize(m_managerFrame->FromDIP(wxSize(treeW, -1)))
            .Show(true);
    }
    if (m_managerFrame->GetLeftDockHost())
    {
        m_managerFrame->GetLeftDockHost()->SetActiveTab(lixteen::wb::LeftDockTab::Projects, false);
        m_managerFrame->SyncLeftDockCaption();
    }
    if (wxAuiPaneInfo& hist = mgrAui.GetPane(wxS("LocalHistory")); hist.IsOk())
    {
        unlockPane(hist);
        hist.Dock().Right().Layer(1).Row(0).Position(1).Show(false);
    }
    if (wxAuiPaneInfo& msg = mgrAui.GetPane(wxS("LixteenMessagesPane")); msg.IsOk())
    {
        unlockPane(msg);
        msg.Dock().Right().Layer(1).Row(0).Position(2)
            .MinSize(m_managerFrame->FromDIP(wxSize(200, 120)))
            .BestSize(m_managerFrame->FromDIP(wxSize(280, 220)))
            .Show(false);
    }
    if (wxAuiPaneInfo& ag = mgrAui.GetPane(wxS("LixteenAgentPane")); ag.IsOk())
    {
        const int agW = std::min(LixteenScaleUiDip(336), 442);
        unlockPane(ag);
        ag.Dock().Right().Layer(1).Row(0).Position(0)
            .MinSize(m_managerFrame->FromDIP(wxSize(250, 200)))
            .BestSize(m_managerFrame->FromDIP(wxSize(agW, -1)))
            .Show(false);
    }

    m_uiPrefs.net_search_dock_left = true;
    if (m_globalNetPane)
    {
        m_globalNetPane->SyncDockSideButton(true);
    }
    m_uiPrefs.pane_layouts_json = "{}";
    m_playerCustomLayoutChecked.clear();
    m_layoutSaveDirty = false;
    mgrAui.Update();

    for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
    {
        KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false);
        if (!pl)
        {
            continue;
        }
        wxAuiManager& edAui = pl->GetAuiManager();
        if (ft == FRAME_PCB_EDITOR)
        {
            if (wxAuiPaneInfo& layers = edAui.GetPane(wxS("LayersManager")); layers.IsOk())
            {
                unlockPane(layers);
                layers.Dock().Left().Layer(4).Row(0).Position(0)
                    .MinSize(pl->FromDIP(wxSize(185, 180)))
                    .BestSize(pl->FromDIP(wxSize(240, 420)))
                    .Show(false);
                layers.dock_proportion = 70000;
            }
            if (wxAuiPaneInfo& prop = edAui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName()); prop.IsOk())
            {
                unlockPane(prop);
                prop.Dock().Right().Layer(4).Row(0).Position(1)
                    .MinSize(pl->FromDIP(wxSize(185, 110)))
                    .BestSize(pl->FromDIP(wxSize(236, 420)))
                    .Show(true);
                prop.dock_proportion = 68000;
            }
        }
        else if (wxAuiPaneInfo& prop = edAui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName()); prop.IsOk())
        {
            unlockPane(prop);
            prop.Dock().Right().Layer(4).Row(0).Position(0)
                .MinSize(pl->FromDIP(wxSize(185, 110)))
                .BestSize(pl->FromDIP(wxSize(236, -1)))
                .Show(true);
        }
        if (wxAuiPaneInfo& sf = edAui.GetPane(wxS("SelectionFilter")); sf.IsOk())
        {
            unlockPane(sf);
            sf.Dock().Right().Layer(4).Row(0).Position(2)
                .MinSize(pl->FromDIP(wxSize(176, 84)))
                .BestSize(pl->FromDIP(wxSize(224, 210)))
                .Show(false);
            sf.dock_proportion = 32000;
        }
        edAui.Update();
    }

    SaveUiPreferences();
    SyncToolbarChromeState();
}
