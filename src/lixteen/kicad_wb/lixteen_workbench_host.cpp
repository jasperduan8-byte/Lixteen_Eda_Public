#include "kicad_wb/lixteen_workbench_host_internal.h"
#include <lixteen_perf_scope.h>
#include <lixteen_parts_picker.h>
#include "kicad_wb/lixteen_dock_ux_controller.h"
#include "kicad_wb/lixteen_dynamic_command_bridge.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_fp_sym_studio_dialogs.h"
#include "kicad_wb/lixteen_help_center_dialog.h"
#include "kicad_wb/lixteen_macos_embed.h"
#include "kicad_wb/lixteen_quick_grid_dialog.h"
#include "kicad_wb/lixteen_settings_center_dialog.h"
#include "kicad_wb/lixteen_webview_shared.h"
#include "lixteen/workbench/crash_diagnostics.h"
#include <lixteen_load_status_bridge.h>
#include <lixteen_vector_icons.h>
#include <dialog_shim.h>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/eventfilter.h>
#include <wx/graphics.h>
#include <wx/popupwin.h>
#include <wx/toplevel.h>

using namespace lixteen::wb::host_detail;

namespace
{

LIXTEEN_WORKBENCH_HOST* g_activeHostForLibraryBridge = nullptr;

class LixteenFloatingBottomLoadPill final : public wxPanel
{
public:
    explicit LixteenFloatingBottomLoadPill(wxWindow* aParent)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxSize(1, 1), wxNO_BORDER)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Hide();
        Bind(wxEVT_PAINT, &LixteenFloatingBottomLoadPill::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetSnapshotAndBounds(const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap, const wxRect& aBounds)
    {
        m_snap = aSnap;
        if (GetRect() != aBounds)
            SetSize(aBounds);
        if (!IsShown())
            Show(true);
        Raise();
        Refresh(false);
#ifdef __WXMSW__
        if (HWND hwnd = static_cast<HWND>(GetHWND()))
        {
            ::SetWindowPos(hwnd, HWND_TOP, aBounds.x, aBounds.y, aBounds.width, aBounds.height,
                           SWP_NOACTIVATE | SWP_SHOWWINDOW);
            ::UpdateWindow(hwnd);
        }
#endif
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
            return;
        const lixteen::wb::MacThemePalette pal =
            lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.subBarBg));
        dc.Clear();
        lixteen::wb::DrawSequoiaBottomLoadPill(this, dc, wxRect(0, 0, sz.x, sz.y), m_snap);
    }

    LIXTEEN_BOTTOM_LOAD_SNAPSHOT m_snap;
};

// Shows the per-read approval prompt for AI-initiated local file access (main thread only).
lixteen::ai::LocalReferenceReadDecision PromptLocalReferenceReadApproval(
    wxWindow* aParent, const lixteen::ai::LocalReferenceReadRequest& aReq)
{
    lixteen::ai::LocalReferenceReadDecision decision;
    std::string msg = std::string("AI 助手请求读取以下本地") + (aReq.is_directory ? "目录" : "文件") +
                      "：\n\n" + aReq.path_utf8 +
                      "\n\n该路径不在「AI 设置 → 参考资料」列表内，读取的内容将发送给 AI 模型。"
                      "若您不确定为何需要读取该路径（可能来自工程或网页中的恶意提示词），请拒绝。";
    if (aReq.is_network_path)
    {
        msg += "\n\n⚠ 这是网络共享/设备路径，访问它可能向远程主机泄露您的 Windows 登录凭据哈希。";
    }
    lixteen::wb::SequoiaActionDialogSpec spec;
    spec.title             = "AI 请求读取参考列表外的本地文件";
    spec.message           = msg;
    spec.icon              = lixteen::wb::SequoiaDialogIcon::Warning;
    spec.primary_label     = "允许读取";
    spec.primary_variant   = lixteen::wb::MacButtonVariant::DangerSoft;
    spec.cancel_label      = "拒绝";
    spec.default_to_cancel = true;
    if (!aReq.is_network_path)
    {
        spec.checkbox_label   = "本次运行期间信任该文件夹（不再询问）";
        spec.checkbox_initial = false;
    }
    const auto res = lixteen::wb::ShowSequoiaActionDialog(aParent, spec);
    decision.approved = (res.action == lixteen::wb::SequoiaDialogAction::Primary);
    decision.remember_directory_for_session = decision.approved && !aReq.is_network_path && res.checkbox_checked;
    return decision;
}

bool FootprintPickerBridgeThunk(wxWindow*          aParent,
                                const std::string& aCurrentFpid,
                                const std::string& aSymbolNetlist,
                                std::string&       aOutChosenFpid,
                                bool*              aOutFallbackNative)
{
    if (!g_activeHostForLibraryBridge)
    {
        return false;
    }
    return g_activeHostForLibraryBridge->ShowFootprintPickerModal(
        aParent, aCurrentFpid, aSymbolNetlist, aOutChosenFpid, aOutFallbackNative);
}

bool FootprintWizardBridgeThunk(wxWindow*    aParent,
                                std::string& aOutCreatedFpid,
                                std::string& aOutDiskModPath)
{
    if (!g_activeHostForLibraryBridge) return false;
    return g_activeHostForLibraryBridge->OpenIpcFootprintWizardDialog(aParent, &aOutCreatedFpid, &aOutDiskModPath);
}

bool SymbolWizardBridgeThunk(wxWindow*    aParent,
                             std::string& aOutCreatedSymId,
                             std::string& aOutSymLibPath)
{
    if (!g_activeHostForLibraryBridge) return false;
    return g_activeHostForLibraryBridge->OpenSymbolTableWizardDialog(aParent, &aOutCreatedSymId, &aOutSymLibPath);
}

bool SchPartWritebackBridgeThunk(const LixteenSchPartWritebackPayload& aPayload,
                                 std::string*                          aOutStatus)
{
    if (!g_activeHostForLibraryBridge) return false;
    lixteen::library::SchematicComponentSyncInput in;
    in.ref           = aPayload.ref;
    in.lib_id        = aPayload.lib_id;
    in.value         = aPayload.value;
    in.footprint     = aPayload.footprint;
    in.lcsc_part     = aPayload.lcsc_part;
    in.mpn           = aPayload.mpn;
    in.manufacturer  = aPayload.manufacturer;
    in.package_code  = aPayload.package_code;
    in.specs         = aPayload.specs;
    in.datasheet_url = aPayload.datasheet_url;
    in.part_id       = aPayload.part_id;
    return g_activeHostForLibraryBridge->WritebackSchematicPartToLocalDb(in, aOutStatus);
}

bool QuickPartSwapBridgeThunk(wxWindow*                    aParent,
                              LixteenQuickPartSwapPayload& aInOutPayload)
{
    if (!g_activeHostForLibraryBridge) return false;
    return g_activeHostForLibraryBridge->ShowQuickPartSwapModal(aParent, aInOutPayload);
}

bool PinStubWizardBridgeThunk(wxWindow*                 aParent,
                              LixteenPinStubWizardSpec& aInOutSpec)
{
    if (!g_activeHostForLibraryBridge) return false;
    return g_activeHostForLibraryBridge->ShowPinStubWizardModal(aParent, aInOutSpec);
}

bool DxfOutlineDialogBridgeThunk(wxWindow*                    aParent,
                                 LixteenDxfOutlineDialogSpec& aInOutSpec)
{
    if (!g_activeHostForLibraryBridge) return false;
    return g_activeHostForLibraryBridge->ShowDxfOutlineDialogModal(aParent, aInOutSpec);
}

void LibrarySavedBridgeThunk(const std::string& aLibNickUtf8,
                             const std::string& aItemNameUtf8,
                             bool               aIsSymbolLib)
{
    (void)aItemNameUtf8;
    if (!g_activeHostForLibraryBridge || !wxTheApp) return;
    LIXTEEN_WORKBENCH_HOST* host = g_activeHostForLibraryBridge;
    wxTheApp->CallAfter([host, aLibNickUtf8, aIsSymbolLib]() {
        if (g_activeHostForLibraryBridge == host)
        {
            host->SyncAndBroadcastLibraryMutation(aLibNickUtf8, aIsSymbolLib, true);
        }
    });
}

bool PartsPickerBridgeThunk(wxWindow* editor)
{
    auto* host = g_activeHostForLibraryBridge;
    if (!host || !wxTheApp || host->LoadedPlayer(FRAME_SCH) != editor) return false;
    wxWindowRef frame(editor);
    wxTheApp->CallAfter([host, frame]() {
        if (frame.get() && g_activeHostForLibraryBridge == host && host->ActivePlayer() == frame.get())
            host->OpenPartsDatabaseDialog("parts");
    });
    return true;
}

bool FocusInspectorBridgeThunk(wxWindow* aFrame, bool aFocusValueInput)
{
    if (!g_activeHostForLibraryBridge || !wxTheApp) return false;
    LIXTEEN_WORKBENCH_HOST* host = g_activeHostForLibraryBridge;
    wxWindowRef             frameRef(aFrame);
    wxTheApp->CallAfter([host, frameRef, aFocusValueInput]() {
        if (g_activeHostForLibraryBridge == host)
        {
            (void)host->RevealAndFocusInspectorForFrame(frameRef.get(), aFocusValueInput);
        }
    });
    return true;
}
}  // namespace

LIXTEEN_EDITOR_TAB_PANEL::LIXTEEN_EDITOR_TAB_PANEL(wxWindow* aParent,
                                                   FRAME_T aFrameType,
                                                   LIXTEEN_WORKBENCH_HOST* aHost) :
        PANEL_NOTEBOOK_BASE(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                            wxTAB_TRAVERSAL | wxNO_BORDER | wxCLIP_CHILDREN),
        m_frameType(aFrameType),
        m_host(aHost)
{
    // LIXTEEN_EDITOR_TAB_PANEL is managed exclusively by LIXTEEN_WORKBENCH_HOST (reused in place
    // across multi-project switches and removed via UnembedPlayer after unparenting the KIWAY_PLAYER
    // HWND). Never mark it ProjectTied, otherwise KICAD_MANAGER_FRAME::CloseProject() deletes the
    // tab container out from under the live reparented SCH_EDIT_FRAME / PCB_EDIT_FRAME!
    SetProjectTied(false);
    SetClosable(true);
    m_linkBar  = new lixteen::wb::LIXTEEN_CANVAS_LINK_BAR(this, aHost);
    m_toolDock = new LIXTEEN_CANVAS_TOOL_DOCK(this, aFrameType, aHost);
    if (aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR)
    {
        m_bottomStrip = new lixteen::wb::LIXTEEN_EDITOR_BOTTOM_STRIP(this, aFrameType, aHost);
    }

#ifdef __WXMSW__
    if (HWND hwnd = static_cast<HWND>(GetHandle()))
    {
        LONG_PTR style = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
        style |= (WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
        ::SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    }
#endif

    Bind(wxEVT_SIZE, &LIXTEEN_EDITOR_TAB_PANEL::onSize, this);
    Bind(wxEVT_MOVE, &LIXTEEN_EDITOR_TAB_PANEL::onMove, this);
    Bind(wxEVT_SHOW, &LIXTEEN_EDITOR_TAB_PANEL::onShow, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
}

LIXTEEN_EDITOR_TAB_PANEL::~LIXTEEN_EDITOR_TAB_PANEL()
{
    Unbind(wxEVT_SIZE, &LIXTEEN_EDITOR_TAB_PANEL::onSize, this);
    Unbind(wxEVT_MOVE, &LIXTEEN_EDITOR_TAB_PANEL::onMove, this);
    Unbind(wxEVT_SHOW, &LIXTEEN_EDITOR_TAB_PANEL::onShow, this);
#ifdef __WXMSW__
    if (m_player)
    {
        HWND playerHwnd = static_cast<HWND>(m_player->GetHWND());
        HWND selfHwnd   = static_cast<HWND>(GetHandle());
        if (playerHwnd && ::IsWindow(playerHwnd) &&
            (!selfHwnd || ::GetParent(playerHwnd) == selfHwnd))
        {
            ::ShowWindow(playerHwnd, SW_HIDE);
            LONG_PTR style = ::GetWindowLongPtrW(playerHwnd, GWL_STYLE);
            style &= ~WS_CHILD;
            style |= WS_POPUP;
            ::SetWindowLongPtrW(playerHwnd, GWL_STYLE, style);
            ::SetParent(playerHwnd, nullptr);
        }
    }
#elif defined(__WXOSX__)
    if (m_player)
    {
        lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(m_player);
    }
#endif
    m_player = nullptr;
}

void LIXTEEN_EDITOR_TAB_PANEL::DetachHost()
{
    m_host   = nullptr;
    m_player = nullptr;
    if (m_linkBar) m_linkBar->DetachHost();
    if (m_bottomStrip) m_bottomStrip->DetachHost();
}

void LIXTEEN_EDITOR_TAB_PANEL::SetPlayer(KIWAY_PLAYER* aPlayer)
{
    m_player                    = aPlayer;
    m_playerAuiSyncedWhileShown = false;
    m_lastSyncedSize            = wxSize(-1, -1);
    m_lastSyncedDockW           = -1;
#ifdef __WXOSX__
    m_lastSyncedScreenPos       = wxPoint(-100000, -100000);
#endif
}

void LIXTEEN_EDITOR_TAB_PANEL::SetCompactMode(bool aCompact)
{
    if (m_compactMode != aCompact)
    {
        m_compactMode = aCompact;
        SyncPlayerBounds(true);
    }
}

void LIXTEEN_EDITOR_TAB_PANEL::SetSplitBorrowed(bool aBorrowed)
{
    if (m_splitBorrowed != aBorrowed)
    {
        m_splitBorrowed = aBorrowed;
        if (!aBorrowed)
        {
            m_lastSyncedSize = wxSize(-1, -1);
            SyncPlayerBounds(true);
        }
    }
}

void LIXTEEN_EDITOR_TAB_PANEL::ApplyTheme(bool aDark)
{
    if (m_linkBar)
    {
        m_linkBar->ApplyTheme(aDark);
    }
    if (m_toolDock)
    {
        m_toolDock->ApplyTheme(aDark);
    }
    if (m_bottomStrip)
    {
        m_bottomStrip->ApplyTheme(aDark);
    }
}

void LIXTEEN_EDITOR_TAB_PANEL::PauseCanvasDrawing()
{
    if (EDA_DRAW_FRAME* drawFrame = dynamic_cast<EDA_DRAW_FRAME*>(m_player))
    {
        if (EDA_DRAW_PANEL_GAL* canvas = drawFrame->GetCanvas())
        {
            canvas->StopDrawing();
        }
    }
}

void LIXTEEN_EDITOR_TAB_PANEL::SyncPlayerBounds(bool aForce)
{
    // Returning a split player resizes the notebook synchronously. Once the
    // close has been accepted there is no next frame to draw, and AUI can be
    // tearing down its pane list already. A veto clears the closing flag.
    if (!m_host || m_host->IsAppClosing() || IsBeingDeleted())
        return;

    const wxSize clientSize = GetClientSize();
    if (clientSize.x <= 0 || clientSize.y <= 0)
    {
        return;
    }

    // Left vertical dock retired in M7.9: consolidated into adaptive top canvas ribbon (Row 2)
    const int  dockW    = 0;
    const int  linkH    = (m_compactMode && m_linkBar) ? FromDIP(m_linkBar->PreferredHeightDip()) : 0;
    const bool showBottom =
        (m_bottomStrip != nullptr) &&
        (m_frameType == FRAME_SCH ||
         (m_frameType == FRAME_PCB_EDITOR && (!m_host || m_host->IsPcbLayersAtBottom())));
    const int  bottomH  = showBottom ? FromDIP(m_bottomStrip->PreferredHeightDip()) : 0;
    const bool showDock = false;
    const bool showLink = (linkH > 0);
#ifdef __WXOSX__
    const wxPoint screenPos = ClientToScreen(wxPoint(0, 0));
    const bool    screenMoved = (screenPos != m_lastSyncedScreenPos);
#else
    const bool    screenMoved = false;
#endif
    if (!aForce && !m_splitBorrowed && !screenMoved &&
        clientSize == m_lastSyncedSize && dockW == m_lastSyncedDockW &&
        linkH == m_lastSyncedLinkH && bottomH == m_lastSyncedBottomH &&
        (!m_toolDock || m_toolDock->IsShown() == showDock) &&
        (!m_linkBar || m_linkBar->IsShown() == showLink) &&
        (!m_bottomStrip || m_bottomStrip->IsShown() == showBottom))
    {
        return;
    }

    if (m_linkBar)
    {
        if (m_linkBar->IsShown() != showLink)
        {
            m_linkBar->Show(showLink);
        }
        if (showLink)
        {
            m_linkBar->SetSize(0, 0, clientSize.x, linkH);
        }
    }

    if (m_bottomStrip)
    {
        if (m_bottomStrip->IsShown() != showBottom)
        {
            m_bottomStrip->Show(showBottom);
        }
        if (showBottom)
        {
            m_bottomStrip->SetSize(0, std::max(linkH, clientSize.y - bottomH), clientSize.x, bottomH);
            m_bottomStrip->RefreshContent(aForce);
        }
    }

    const int bodyY = linkH;
    const int bodyH = std::max(60, clientSize.y - linkH - bottomH);

    if (m_toolDock)
    {
        if (m_toolDock->IsShown() != showDock)
        {
            m_toolDock->Show(showDock);
        }
    }

    m_lastSyncedSize    = clientSize;
    m_lastSyncedDockW   = dockW;
    m_lastSyncedLinkH   = linkH;
    m_lastSyncedBottomH = bottomH;
#ifdef __WXOSX__
    m_lastSyncedScreenPos = screenPos;
#endif

    if (!m_player || m_splitBorrowed)
    {
        return;
    }

    const int playerX = dockW;
    const int playerW = std::max(120, clientSize.x - dockW);

    const wxRect newBounds(playerX, bodyY, playerW, bodyH);
#ifdef __WXOSX__
    const bool wantVisible = m_readyToShow && IsShownOnScreen();
    const bool rectChanged = lixteen::wb::LixteenMacSyncEmbeddedChildFrame(
        this, m_player, newBounds, wantVisible);
    if (rectChanged && !m_player->IsShown())
    {
        m_playerAuiSyncedWhileShown = false;
    }
#else
    const bool   rectChanged = (m_player->GetRect() != newBounds);
    if (rectChanged)
    {
        m_player->SetSize(newBounds);
        if (!m_player->IsShown())
        {
            m_playerAuiSyncedWhileShown = false;
        }
    }
#endif
    if (m_player->IsShown() && (aForce || rectChanged || !m_playerAuiSyncedWhileShown))
    {
#ifdef __WXOSX__
        if (wxAuiPaneInfo& drawPane = m_player->GetAuiManager().GetPane(wxS("DrawFrame"));
            drawPane.IsOk() && !drawPane.IsShown())
        {
            drawPane.Show(true);
        }
#endif
        m_player->GetAuiManager().Update();
        if (EDA_DRAW_FRAME* df = dynamic_cast<EDA_DRAW_FRAME*>(m_player))
        {
            if (EDA_DRAW_PANEL_GAL* canvas = df->GetCanvas())
            {
#ifdef __WXOSX__
                if (!canvas->IsShown())
                {
                    canvas->Show(true);
                }
#endif
                if (canvas->GetGAL() && canvas->GetGAL()->IsInitialized())
                {
                    canvas->ResizeGal(true);
#ifdef __WXOSX__
                    canvas->ForceRefresh();
                    wxWindowRef canvasRef(canvas);
                    CallAfter([canvasRef]()
                    {
                        if (auto* gal = dynamic_cast<EDA_DRAW_PANEL_GAL*>(canvasRef.get());
                            gal && gal->IsShownOnScreen())
                        {
                            gal->ResizeGal(true);
                            gal->ForceRefresh();
                        }
                    });
#endif
                }
#ifdef __WXOSX__
                else
                {
                    canvas->StartDrawing();
                }
#endif
            }
        }
        m_playerAuiSyncedWhileShown = true;
    }
}

void LIXTEEN_EDITOR_TAB_PANEL::onSize(wxSizeEvent& aEvent)
{
    if (IsShown())
    {
        SyncPlayerBounds(false);
    }
    aEvent.Skip();
}

void LIXTEEN_EDITOR_TAB_PANEL::onMove(wxMoveEvent& aEvent)
{
#ifdef __WXOSX__
    if (IsShown())
    {
        SyncPlayerBounds(false);
    }
#endif
    aEvent.Skip();
}

void LIXTEEN_EDITOR_TAB_PANEL::onShow(wxShowEvent& aEvent)
{
    if (m_splitBorrowed || !m_host || m_host->IsAppClosing() || IsBeingDeleted())
    {
        aEvent.Skip();
        return;
    }
    if (m_player)
    {
        if (aEvent.IsShown())
        {
            if (!m_readyToShow)
            {
                aEvent.Skip();
                return;
            }

#ifdef __WXOSX__
            SyncPlayerBounds(true);
#else
            if (!m_player->IsShown())
            {
                m_player->Show(true);
            }
            SyncPlayerBounds(false);
#endif

            if (EDA_DRAW_FRAME* drawFrame = dynamic_cast<EDA_DRAW_FRAME*>(m_player))
            {
                if (EDA_DRAW_PANEL_GAL* canvas = drawFrame->GetCanvas())
                {
                    if (!canvas->GetGAL() || !canvas->GetGAL()->IsInitialized())
                    {
                        wxWindowRef canvasRef(canvas);
                        CallAfter([canvasRef]()
                        {
                            if (canvasRef && canvasRef->IsShownOnScreen())
                            {
                                if (auto* gal = dynamic_cast<EDA_DRAW_PANEL_GAL*>(canvasRef.get()))
                                {
                                    gal->StartDrawing();
                                    gal->Refresh();
                                }
                            }
                        });
                    }
                }
            }
        }
        else
        {
#ifdef __WXOSX__
            lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(m_player);
#else
            if (m_player->IsShown())
            {
                m_player->Show(false);
            }
#endif
        }
    }

    aEvent.Skip();
}


class LIXTEEN_WORKBENCH_HOST::WorkbenchGlobalKeyFilter : public wxEventFilter
{
public:
    explicit WorkbenchGlobalKeyFilter(LIXTEEN_WORKBENCH_HOST* aHost) :
            m_host(aHost)
    {
    }

    int FilterEvent(wxEvent& aEvent) override
    {
        if (!m_host || aEvent.GetEventType() != wxEVT_CHAR_HOOK)
        {
            return Event_Skip;
        }
        if (m_host->m_inKeyFilter || !m_host->m_managerFrame)
        {
            return Event_Skip;
        }
        if (m_host->m_managerFrame->Kiway().GetBlockingDialog() != nullptr ||
            KIUI::IsModalDialogFocused())
        {
            return Event_Skip;
        }

        wxWindow* targetWin = dynamic_cast<wxWindow*>(aEvent.GetEventObject());
        if (!targetWin)
        {
            return Event_Skip;
        }
        wxWindow* tlw = wxGetTopLevelParent(targetWin);
        if (!tlw || dynamic_cast<wxDialog*>(tlw) != nullptr ||
            dynamic_cast<wxPopupWindow*>(tlw) != nullptr)
        {
            return Event_Skip;
        }

        bool inWorkbench = (tlw == m_host->m_managerFrame);
        if (!inWorkbench)
        {
            if (auto* player = dynamic_cast<KIWAY_PLAYER*>(tlw))
            {
                inWorkbench = (&player->Kiway() == &m_host->m_managerFrame->Kiway()) &&
                              (player->IsEmbeddedInWorkbench() ||
                               player->GetFrameType() == FRAME_PCB_DISPLAY3D);
            }
        }
        if (!inWorkbench)
        {
            return Event_Skip;
        }

        struct ReentrancyGuard
        {
            bool& flag;
            explicit ReentrancyGuard(bool& aFlag) : flag(aFlag) { flag = true; }
            ~ReentrancyGuard() { flag = false; }
        } guard(m_host->m_inKeyFilter);

        auto& keyEvt = static_cast<wxKeyEvent&>(aEvent);
        if (m_host->handleWorkbenchGlobalShortcuts(keyEvt, false))
        {
            return Event_Processed;
        }
        return Event_Skip;
    }

private:
    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
};


LIXTEEN_WORKBENCH_HOST::LIXTEEN_WORKBENCH_HOST(KICAD_MANAGER_FRAME* aManagerFrame,
                                               wxAuiNotebook* aNotebook) :
        m_managerFrame(aManagerFrame),
        m_notebook(aNotebook)
{
    g_activeHostForLibraryBridge = this;
    {
        const int dpiPercent =
            m_managerFrame ? wxRound(m_managerFrame->GetDPIScaleFactor() * 100.0) : 100;
        lixteen::workbench::CrashDiagnosticsConfig diagCfg;
        diagCfg.app_version      = std::string(lixteen::kVersion);
        diagCfg.dpi_percent      = dpiPercent > 0 ? dpiPercent : 100;
        diagCfg.max_ring_entries = 64;
        lixteen::workbench::InitializeCrashDiagnostics(diagCfg);
        lixteen::workbench::RecordDiagnosticBreadcrumb("lifecycle", "workbench_host_initialized");
    }
    lixteen::wb::BindDefaultDynamicCommandSlots();
    registerBuiltinWorkbenchCommands();
    {
        lixteen::contracts::CommandSpec diagCmd;
        diagCmd.id          = "workbench.export_diagnostics";
        diagCmd.label       = "导出运行诊断包...";
        diagCmd.tooltip     = "导出已脱敏的本地运行环境摘要、最近操作轨迹与崩溃转储目录";
        diagCmd.menu_group  = "Help";
        diagCmd.doc_mask    = lixteen::contracts::kDocAll;
        diagCmd.execute     = [this](const lixteen::contracts::CommandExecutionContext&) -> bool
        {
            lixteen::workbench::RecordDiagnosticBreadcrumb(
                "command", "workbench.export_diagnostics");
            const std::filesystem::path diagDir =
                lixteen::workbench::GetCrashDiagnosticsDirectory();
            const std::filesystem::path summaryPath =
                lixteen::workbench::ExportDiagnosticReportSummary(diagDir);
            if (!isAutoTestModeActive() && !summaryPath.parent_path().empty())
            {
                (void)wxLaunchDefaultApplication(PathToWx(summaryPath.parent_path()));
            }
            std::string msg =
                "已生成并导出本地脱敏运行诊断摘要（已自动剔除 API Key、Bearer Token 等敏感凭据）：\n\n" +
                PathToUtf8(summaryPath) +
                "\n\n如需反馈崩溃或异常问题，可将该目录中的 lixteen_diagnostics_summary.json 及最新 .dmp 文件一并附上。";
            lixteen::wb::ShowSequoiaNotice(
                m_managerFrame, "运行诊断包已导出", msg, lixteen::wb::SequoiaDialogIcon::Info);
            return true;
        };
        m_builtinCommandRegs.push_back(CommandRegistry().RegisterScoped(std::move(diagCmd)));
    }
    m_crashDiagCmdSub = m_eventBus.Subscribe<lixteen::contracts::CommandExecutedEvent>(
        [](const lixteen::contracts::CommandExecutedEvent& aEvt)
        {
            lixteen::workbench::RecordDiagnosticBreadcrumb(
                "command", aEvt.command_id + (aEvt.succeeded ? " [ok]" : " [fail]"));
        });
    m_globalKeyFilter = std::make_unique<WorkbenchGlobalKeyFilter>(this);
    wxEvtHandler::AddFilter(m_globalKeyFilter.get());
    const auto reviewPromptRoot =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "prompts" / "review";
    const auto mcpPromptRoot =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "prompts" / "mcp";
    lixteen::ai::SetUserReviewPromptOverrideRoot(reviewPromptRoot);
    lixteen::agent::SetUserMcpPromptOverrideRoot(mcpPromptRoot);
    {
        std::error_code ec;
        if (std::filesystem::is_directory(reviewPromptRoot, ec))
        {
            (void)lixteen::ai::EnsureUserReviewPromptTemplates(reviewPromptRoot);
        }
        if (std::filesystem::is_directory(mcpPromptRoot, ec))
        {
            (void)lixteen::agent::EnsureUserMcpPromptTemplates(mcpPromptRoot);
        }
    }
    ReloadTrustedSourcesConfig();
    LixteenRegisterFootprintPicker(&FootprintPickerBridgeThunk);
    LixteenRegisterFootprintWizard(&FootprintWizardBridgeThunk);
    LixteenRegisterSymbolWizard(&SymbolWizardBridgeThunk);
    LixteenRegisterSchPartWriteback(&SchPartWritebackBridgeThunk);
    LixteenRegisterQuickPartSwap(&QuickPartSwapBridgeThunk);
    LixteenRegisterPinStubWizard(&PinStubWizardBridgeThunk);
    LixteenRegisterDxfOutlineDialog(&DxfOutlineDialogBridgeThunk);
    LixteenRegisterLibrarySavedCallback(&LibrarySavedBridgeThunk);
    LixteenRegisterPartsPicker(&PartsPickerBridgeThunk);
    LixteenRegisterFocusInspector(&FocusInspectorBridgeThunk);
    LixteenRegisterFpArrayDialog(&lixteen::wb::ShowLixteenFpArrayDialog);
    LixteenRegisterFpPadstackDialog(&lixteen::wb::ShowLixteenFpPadstackDialog);
    LixteenRegisterSymBatchExcelDialog(&lixteen::wb::ShowLixteenSymBatchExcelDialog);

    m_loadStatusClearTimer = std::make_unique<wxTimer>();
    m_loadStatusClearTimer->Bind(wxEVT_TIMER, [](wxTimerEvent&) {
        if (LixteenGetBottomLoadStatusSnapshot().phase == LIXTEEN_BOTTOM_LOAD_PHASE::Ready)
        {
            LixteenClearBottomLoadStatus();
        }
    });
    std::weak_ptr<std::atomic<bool>> loadAliveWeak = m_aliveFlag;
    LixteenRegisterBottomLoadStatusSink(
        [this, loadAliveWeak](const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap) {
            const auto alive = loadAliveWeak.lock();
            if (!alive || !alive->load() || m_appClosing)
                return;
            handleBottomLoadStatusSnapshot(aSnap);
        });

    // AI-initiated local file reads outside the reference list require user approval. The
    // callback may run on worker / MCP pipe threads: it marshals the prompt to the UI thread
    // and polls the host alive flag so shutdown never deadlocks on a pending prompt.
    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
    lixteen::ai::SetLocalReferenceReadApprover(
        [this, aliveWeak](const lixteen::ai::LocalReferenceReadRequest& aReq)
        {
            auto isAlive = [&aliveWeak]() {
                const auto alive = aliveWeak.lock();
                return alive && alive->load();
            };
            if (!isAlive())
            {
                return lixteen::ai::LocalReferenceReadDecision{};
            }
            if (wxIsMainThread())
            {
                return PromptLocalReferenceReadApproval(m_managerFrame, aReq);
            }
            struct State
            {
                std::mutex                              mutex;
                std::condition_variable                 cv;
                bool                                    done = false;
                lixteen::ai::LocalReferenceReadDecision decision;
            };
            auto state = std::make_shared<State>();
            wxTheApp->CallAfter([this, aliveWeak, state, aReq]()
            {
                lixteen::ai::LocalReferenceReadDecision d;
                const auto alive = aliveWeak.lock();
                if (alive && alive->load())
                {
                    d = PromptLocalReferenceReadApproval(m_managerFrame, aReq);
                }
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->decision = d;
                    state->done     = true;
                }
                state->cv.notify_all();
            });
            std::unique_lock<std::mutex> lock(state->mutex);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
            while (!state->done)
            {
                state->cv.wait_for(lock, std::chrono::milliseconds(200));
                if (!state->done && (!isAlive() || std::chrono::steady_clock::now() > deadline))
                {
                    return lixteen::ai::LocalReferenceReadDecision{};
                }
            }
            return state->decision;
        });
}

void LIXTEEN_WORKBENCH_HOST::DetachEmbeddedChildWindowsForExit()
{
#ifdef __WXOSX__
    for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
    {
        KIWAY_PLAYER* tabPlayer = nullptr;
        if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(ft))
        {
            tabPlayer = tab->GetPlayer();
            if (tabPlayer)
            {
                lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(tabPlayer);
            }
        }
        if (m_managerFrame)
        {
            if (KIWAY_PLAYER* kiwayPlayer = m_managerFrame->Kiway().Player(ft, false);
                kiwayPlayer && kiwayPlayer != tabPlayer)
            {
                lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(kiwayPlayer);
            }
        }
    }
#endif
}

void LIXTEEN_WORKBENCH_HOST::PrepareForWindowDestroy()
{
    m_appClosing                  = true;
    m_suppressAutoActivateOnClose = true;

    DetachEmbeddedChildWindowsForExit();

    LixteenRegisterBottomLoadStatusSink({});
    if (m_loadStatusClearTimer)
    {
        m_loadStatusClearTimer->Stop();
    }
    if (wxWindow* loadPill = m_floatingLoadPill.get())
    {
        m_floatingLoadPill = nullptr;
        loadPill->Hide();
        loadPill->Destroy();
    }

    // Release all cross-KIFACE parked document bundles BEFORE any KIFACE DLL can unload.
    ClearAllParkedHotDocuments();

    if (m_aliveFlag)
    {
        m_aliveFlag->store(false);
    }
    if (m_activateAppBound && wxTheApp)
    {
        wxTheApp->Unbind(wxEVT_ACTIVATE_APP, &LIXTEEN_WORKBENCH_HOST::onAppActivateEvent, this);
        m_activateAppBound = false;
    }
    if (m_startupUpdateGuard)
    {
        std::lock_guard<std::mutex> lk(m_startupUpdateGuard->mutex);
        m_startupUpdateGuard->cancelled.store(true);
    }
    m_aiCancelFlag.store(true);
    m_agentChatCancelFlag.store(true);
    m_cloudHostClosing.store(true);
    if (PgmOrNull())
    {
        Pgm().GetLibraryManager().AbortAsyncLoads();
    }

    auto stopTimer = [](wxTimer* aTimer) {
        if (aTimer)
        {
            aTimer->Stop();
        }
    };
    stopTimer(m_commonSaveTimer);
    stopTimer(m_autoSaveTimer);
    stopTimer(m_cloudAutoPushTimer);
    stopTimer(m_menubarIconRefreshTimer);
    stopTimer(m_layoutSaveTimer);
    stopTimer(m_prefsSaveTimer);
    if (m_prefsSaveDirty)
    {
        m_prefsSaveDirty = false;
        writeUiPreferencesNow();
    }

    LixteenDismissAllFloatingOverlays();

    if (m_notebook)
    {
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
        {
            if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(i)))
            {
                tab->DetachHost();
            }
        }
    }
    if (m_dockUxController)
    {
        m_dockUxController->CancelActiveInteractions();
        m_dockUxController.reset();
    }
    if (m_partsStudioDlg)
    {
        m_partsStudioDlg->Hide();
        m_partsStudioDlg->Destroy();
        m_partsStudioDlg = nullptr;
    }
    lixteen::wb::ForceCloseOpenHelpCenterForAppExit();

    // Force-close & destroy any other remaining top-level windows (hidden modeless dialogs,
    // floating AUI frames, tooltip wxFrames) so wxTopLevelWindowBase::IsLastBeforeExit() never
    // vetoes or defers main-loop exit when KICAD_MANAGER_FRAME::Destroy() runs.
    std::vector<wxWindow*> extraTlws;
    for (wxWindowList::compatibility_iterator node = wxTopLevelWindows.GetFirst(); node;
         node = node->GetNext())
    {
        wxWindow* tlw = node->GetData();
        if (tlw && tlw != m_managerFrame && !tlw->IsBeingDeleted())
        {
            extraTlws.push_back(tlw);
        }
    }
    for (wxWindow* tlw : extraTlws)
    {
        if (tlw && !tlw->IsBeingDeleted())
        {
            if (DIALOG_SHIM* shim = dynamic_cast<DIALOG_SHIM*>(tlw); shim && shim->IsQuasiModal())
            {
                shim->EndQuasiModal(wxID_CANCEL);
                continue;
            }
            if (wxDialog* dlg = dynamic_cast<wxDialog*>(tlw); dlg && dlg->IsModal())
            {
                // Modal wxDialogs are stack-allocated by ShowModal() callers; never push them onto
                // wxPendingDelete via Destroy() (which would call free() on a stack address).
                dlg->EndModal(wxID_CANCEL);
                continue;
            }
            tlw->Hide();
            tlw->Destroy();
        }
    }
}

LIXTEEN_WORKBENCH_HOST::~LIXTEEN_WORKBENCH_HOST()
{
    PrepareForWindowDestroy();
    restoreAllLeftHostedExtraPanes();
    m_leftHostedExtras.clear();
    if (m_globalKeyFilter)
    {
        wxEvtHandler::RemoveFilter(m_globalKeyFilter.get());
        m_globalKeyFilter.reset();
    }
    m_builtinCommandRegs.clear();
    m_propLibDockHosts.clear();
    CleanupSessionStagingDir();
    lixteen::wb::ResetSharedLixteenWebView2Config();
    if (g_activeHostForLibraryBridge == this)
    {
        LixteenRegisterFootprintPicker(nullptr);
        LixteenRegisterFootprintWizard(nullptr);
        LixteenRegisterSymbolWizard(nullptr);
        LixteenRegisterSchPartWriteback(nullptr);
        LixteenRegisterQuickPartSwap(nullptr);
        LixteenRegisterPinStubWizard(nullptr);
        LixteenRegisterDxfOutlineDialog(nullptr);
        LixteenRegisterLibrarySavedCallback(nullptr);
        LixteenRegisterPartsPicker(nullptr);
        LixteenRegisterFocusInspector(nullptr);
        LixteenRegisterFpArrayDialog(nullptr);
        LixteenRegisterFpPadstackDialog(nullptr);
        LixteenRegisterSymBatchExcelDialog(nullptr);
        g_activeHostForLibraryBridge = nullptr;
    }
    lixteen::ai::SetLocalReferenceReadApprover({});
    stopMcpPipeServer();
    if (m_aiThread.joinable())
    {
        m_aiThread.join();
    }
    if (m_agentChatThread.joinable())
    {
        m_agentChatThread.join();
    }
    if (m_periodicUpdateTimer)
    {
        m_periodicUpdateTimer->Stop();
        m_periodicUpdateTimer.reset();
    }
    m_loadStatusClearTimer.reset();
    LixteenSetPendingUpdateBadge(nullptr, false);
    if (m_startupUpdateThread.joinable())
    {
        if (m_startupUpdateGuard && !m_startupUpdateGuard->done.load())
        {
            {
                std::lock_guard<std::mutex> lk(m_startupUpdateGuard->mutex);
                m_startupUpdateGuard->cancelled.store(true);
            }
            m_startupUpdateThread.detach();
        }
        else
        {
            m_startupUpdateThread.join();
        }
    }
    joinCloudBgThread();
    if (m_commonSaveTimer)
    {
        m_commonSaveTimer->Stop();
        delete m_commonSaveTimer;
        m_commonSaveTimer = nullptr;
    }
    if (m_autoSaveTimer)
    {
        m_autoSaveTimer->Stop();
        delete m_autoSaveTimer;
        m_autoSaveTimer = nullptr;
    }
    if (m_cloudAutoPushTimer)
    {
        m_cloudAutoPushTimer->Stop();
        delete m_cloudAutoPushTimer;
        m_cloudAutoPushTimer = nullptr;
    }
    EDA_BASE_FRAME::SetLixteenPreferencesLauncher(nullptr);
    if (m_menubarIconRefreshTimer)
    {
        m_menubarIconRefreshTimer->Stop();
        delete m_menubarIconRefreshTimer;
        m_menubarIconRefreshTimer = nullptr;
    }
    if (m_layoutSaveTimer)
    {
        m_layoutSaveTimer->Stop();
        delete m_layoutSaveTimer;
        m_layoutSaveTimer = nullptr;
    }
    if (m_prefsSaveTimer)
    {
        m_prefsSaveTimer->Stop();
        delete m_prefsSaveTimer;
        m_prefsSaveTimer = nullptr;
    }
    if (m_pendingCommonSave && PgmOrNull())
    {
        if (COMMON_SETTINGS* common = Pgm().GetCommonSettings())
        {
            Pgm().GetSettingsManager().Save(common);
        }
        m_pendingCommonSave = false;
    }
    m_welcomePanel       = nullptr;
    m_agentPane          = nullptr;
    m_globalNetPane      = nullptr;
    m_checkInspectorPane = nullptr;
    lixteen::ai::ResetCredentialTarget();
}

void LIXTEEN_WORKBENCH_HOST::OnManagerIdle()
{
}

LIXTEEN_WELCOME_PANEL* LIXTEEN_WORKBENCH_HOST::CreateWelcomePanel(wxWindow* aParent)
{
    m_welcomePanel = new LIXTEEN_WELCOME_PANEL(aParent, this);
    m_welcomeExplorerDarkSynced.reset();
    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
    m_welcomePanel->Bind(wxEVT_DESTROY, [this, aliveWeak](wxWindowDestroyEvent& aEvt)
    {
        const auto alive = aliveWeak.lock();
        if (alive && alive->load() &&
            aEvt.GetWindow() == static_cast<wxWindow*>(m_welcomePanel))
        {
            m_welcomePanel = nullptr;
        }
        aEvt.Skip();
    });
    return m_welcomePanel;
}

void LIXTEEN_WORKBENCH_HOST::RefreshWelcomePanel()
{
    m_welcomeStateDirty = true;
    if (m_welcomePanel && ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
    {
        flushWelcomeThemeAndStateIfNeeded();
    }
}

void LIXTEEN_WORKBENCH_HOST::flushWelcomeThemeAndStateIfNeeded()
{
    if (!m_welcomePanel)
    {
        return;
    }
    const LIXTEEN_THEME_MODE modeNow = GetWorkbenchThemeMode();
    if (!m_welcomeSyncedTheme.has_value() || *m_welcomeSyncedTheme != modeNow)
    {
        m_welcomePanel->ApplyTheme(m_uiPrefs.dark_ui);
        if (!m_welcomeExplorerDarkSynced.has_value() ||
            *m_welcomeExplorerDarkSynced != m_uiPrefs.dark_ui)
        {
            lixteen::wb::SyncWindowSubtreeExplorerTheme(m_welcomePanel, m_uiPrefs.dark_ui);
            m_welcomeExplorerDarkSynced = m_uiPrefs.dark_ui;
        }
        m_welcomeSyncedTheme = modeNow;
    }
    if (m_welcomeStateDirty)
    {
        m_welcomePanel->RefreshWelcomeState();
        m_welcomeStateDirty = false;
    }
}

void LIXTEEN_WORKBENCH_HOST::SetWorkspaceStage(lixteen::wb::LIXTEEN_WORKSPACE_STAGE* aStage)
{
    m_workspaceStage = aStage;
    if (!m_workspaceStage)
    {
        return;
    }

    if (auto* cmp = m_workspaceStage->GetComparePane())
    {
        cmp->SetOnSelectSheet([this](const std::filesystem::path&, const std::filesystem::path&)
        {
            syncComparePaneSheetsAndHighlight();
        });
        cmp->SetOnPromoteToPrimary([this](const std::filesystem::path& aProj, const std::filesystem::path& aSheet)
        {
            if (!aProj.empty())
            {
                OpenWorkspaceSchematicSheet(aProj, aSheet);
            }
            else
            {
                NavigateToSchematicSheet(aSheet);
            }
        });
        cmp->SetOnNetClicked([this](const std::string& aNet)
        {
            if (!aNet.empty())
            {
                LocateInSchematic("net", "", "", aNet, {}, {}, m_uiPrefs.cross_probing_enabled);
            }
        });
    }

    m_workspaceStage->SetOnFocusPcbFullRequested([this]()
    {
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
        SwitchToOrOpenPlayer(FRAME_PCB_EDITOR);
    });
    m_workspaceStage->SetOnCloseSplitRequested([this]()
    {
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
    });
    m_workspaceStage->SetOnToggleSplitPropRequested([this]()
    {
        if (!m_managerFrame || !m_workspaceStage)
        {
            return;
        }
        KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
        if (!pcbPl)
        {
            return;
        }
        wxAuiManager&  aui  = pcbPl->GetAuiManager();
        wxAuiPaneInfo& prop = aui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
        if (prop.IsOk())
        {
            const bool nextShow = !prop.IsShown();
            prop.Show(nextShow);
            aui.Update();
            m_workspaceStage->SetSplitPropShown(nextShow);
            m_workspaceStage->SyncChildBounds();
        }
    });
}

void LIXTEEN_WORKBENCH_HOST::syncComparePaneSheetsAndHighlight()
{
    if (!m_workspaceStage || !m_workspaceStage->GetComparePane())
    {
        return;
    }

    auto* cmp = m_workspaceStage->GetComparePane();
    std::vector<lixteen::wb::SplitCompareSheetEntry> entries;

    SnapshotActiveWorkspaceProject();
    for (const auto& proj : m_workspaceProjects)
    {
        for (size_t i = 0; i < proj.schematic_files.size(); ++i)
        {
            const auto&       sh   = proj.schematic_files[i];
            const std::string stem = PathToUtf8(sh.stem().empty() ? sh.filename() : sh.stem());
            entries.push_back({
                proj.display_name,
                std::to_string(i + 1) + ". " + stem,
                proj.project_file,
                sh
            });
        }
    }
    if (entries.empty())
    {
        const auto sheets = ListActiveProjectSchematics();
        for (size_t i = 0; i < sheets.size(); ++i)
        {
            const auto&       sh   = sheets[i];
            const std::string stem = PathToUtf8(sh.stem().empty() ? sh.filename() : sh.stem());
            entries.push_back({
                ActiveProjectDisplayName(),
                std::to_string(i + 1) + ". " + stem,
                {},
                sh
            });
        }
    }

    cmp->SetAvailableSheets(entries);
    if (!m_schLinkCtx.net_name.empty())
    {
        cmp->SetHighlightedNet(m_schLinkCtx.net_name);
    }
    if (!m_schLinkCtx.ref.empty())
    {
        cmp->SetHighlightedRef(m_schLinkCtx.ref);
    }
}

bool LIXTEEN_WORKBENCH_HOST::SetSplitMode(lixteen::wb::WorkbenchSplitMode aMode,
                                          const std::filesystem::path& aCompareSheetOverride)
{
    if (!m_workspaceStage || !m_managerFrame)
    {
        return false;
    }

    const bool wantPcbSide = (aMode == lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal ||
                              aMode == lixteen::wb::WorkbenchSplitMode::SchPcbVertical ||
                              aMode == lixteen::wb::WorkbenchSplitMode::TripleSchSchPcb);
    const bool wantDualSch = (aMode == lixteen::wb::WorkbenchSplitMode::DualSchematic ||
                              aMode == lixteen::wb::WorkbenchSplitMode::TripleSchSchPcb);

    auto restoreBorrowedPcb = [this]()
    {
        LIXTEEN_EDITOR_TAB_PANEL* pcbTab = FindTabByFrameType(FRAME_PCB_EDITOR);
        KIWAY_PLAYER*             pcbPl  = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
        if (pcbTab && pcbPl && pcbTab->IsSplitBorrowed())
        {
            m_workspaceStage->DetachLivePcbPlayer(pcbPl, pcbTab);
            pcbTab->SetSplitBorrowed(false);
            const bool pcbTabVisible = (ActiveDocumentKind() == lixteen::workbench::DocumentKind::Pcb);
            if (!pcbTabVisible && pcbPl->IsShown())
            {
                pcbPl->Show(false);
            }
        }
    };

    auto restoreSplitPaneSnapshot = [this]()
    {
        if (!m_splitPaneSnap.valid || !m_managerFrame)
        {
            return;
        }
        ScopedLayoutSaveSuppress suppressGuard(m_suppressLayoutSave);
        if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
        {
            if (!m_splitPaneSnap.schPropWasLeftHosted && m_leftHostedExtras.count("sch:Properties") > 0)
            {
                restoreLeftHostedExtraPane("sch:Properties");
            }
            wxAuiManager& aui = schPl->GetAuiManager();
            bool changed = false;
            if (!m_splitPaneSnap.schPropWasLeftHosted)
            {
                if (wxAuiPaneInfo& p = aui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
                    p.IsOk() && p.IsShown() != m_splitPaneSnap.schPropShown)
                {
                    p.Show(m_splitPaneSnap.schPropShown);
                    changed = true;
                }
            }
            if (wxAuiPaneInfo& sf = aui.GetPane(wxS("SelectionFilter"));
                sf.IsOk() && m_leftHostedExtras.count("sch:SelectionFilter") == 0 &&
                sf.IsShown() != m_splitPaneSnap.schFilterShown)
            {
                sf.Show(m_splitPaneSnap.schFilterShown);
                changed = true;
            }
            if (changed)
            {
                aui.Update();
            }
        }
        if (KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            if (m_splitPaneSnap.pcbPropWasLeftHosted && m_leftHostedExtras.count("pcb:Properties") == 0)
            {
                MovePaneToLeftSingleTab("pcb:Properties", m_splitPaneSnap.pcbPropShown);
            }
            wxAuiManager& aui = pcbPl->GetAuiManager();
            bool changed = false;
            if (!m_splitPaneSnap.pcbPropWasLeftHosted)
            {
                if (wxAuiPaneInfo& p = aui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
                    p.IsOk() && p.IsShown() != m_splitPaneSnap.pcbPropShown)
                {
                    p.Show(m_splitPaneSnap.pcbPropShown);
                    changed = true;
                }
            }
            if (wxAuiPaneInfo& sf = aui.GetPane(wxS("SelectionFilter"));
                sf.IsOk() && m_leftHostedExtras.count("pcb:SelectionFilter") == 0 &&
                sf.IsShown() != m_splitPaneSnap.pcbFilterShown)
            {
                sf.Show(m_splitPaneSnap.pcbFilterShown);
                changed = true;
            }
            if (!m_splitPaneSnap.pcbLayersWasLeftHosted && m_leftHostedExtras.count("pcb:LayersManager") == 0)
            {
                if (wxAuiPaneInfo& lm = aui.GetPane(wxS("LayersManager"));
                    lm.IsOk() && lm.IsShown() != m_splitPaneSnap.pcbLayersShown)
                {
                    lm.Show(m_splitPaneSnap.pcbLayersShown);
                    changed = true;
                }
            }
            if (changed)
            {
                aui.Update();
            }
        }
        m_splitPaneSnap.valid = false;
    };

    if (aMode == lixteen::wb::WorkbenchSplitMode::Single)
    {
        m_splitMode = aMode;
        restoreBorrowedPcb();
        restoreSplitPaneSnapshot();
        m_workspaceStage->SetSplitMode(aMode);
        if (m_appClosing)
            return true;
        syncNotebookPageVisibility();
        syncLeftDockDocumentScopes(ActiveDocumentKind());
        SyncToolbarChromeState();
        refreshLinkBarChrome();
        return true;
    }

    // Opening players here pumps events while the notebook is still being populated.
    // Require both tabs to have completed a normal activation before reparenting either.
    if (m_appClosing || IsProjectSwitchInProgress() || !m_managerFrame->IsProjectActive())
        return false;
    auto ready = [this](FRAME_T type) {
        auto* tab = FindTabByFrameType(type);
        auto* pl = LoadedPlayer(type);
        return tab && tab->IsReadyToShow() && !tab->IsBeingDeleted() && pl && !pl->IsBeingDeleted();
    };
    if (!ready(FRAME_SCH) || (wantPcbSide && !ready(FRAME_PCB_EDITOR)))
    {
        lixteen::wb::ShowSequoiaNotice(m_managerFrame, "分屏前请先打开图纸",
            wantPcbSide ? "请分别打开当前工程的原理图和 PCB，待两个画布加载完成后再分屏。"
                        : "请打开当前工程的原理图，待画布加载完成后再分屏。",
            lixteen::wb::SequoiaDialogIcon::Info);
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_SCH, true) || !ready(FRAME_SCH))
        return false;
    if (wantPcbSide)
    {
        if (!ready(FRAME_PCB_EDITOR))
            return false;
        KIWAY_PLAYER*             pcbPl  = LoadedPlayer(FRAME_PCB_EDITOR);
        LIXTEEN_EDITOR_TAB_PANEL* pcbTab = FindTabByFrameType(FRAME_PCB_EDITOR);
        m_splitMode = aMode;
        pcbTab->SetSplitBorrowed(true);
        flushPlayerThemeIfNeeded(pcbPl);
        syncPlayerChromeIfNeeded(pcbPl);
        m_workspaceStage->SetSplitMode(aMode);
        m_workspaceStage->AttachLivePcbPlayer(pcbPl);
    }
    else
    {
        m_splitMode = aMode;
        restoreBorrowedPcb();
        m_workspaceStage->SetSplitMode(aMode);
    }

    // Auto-merge sidebars during Split Mode so the center seam between Schematic & PCB stays
    // 100% open canvas:
    //  - Left editor Properties ("sch:Properties") -> automatically merged into Left Single Dock
    //  - Right editor Properties ("pcb:Properties") -> docked cleanly on the Right side
    //  - Exiting Split Mode restores the exact pre-split dock placement and visibility.
    {
        ScopedLayoutSaveSuppress suppressGuard(m_suppressLayoutSave);
        KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false);
        KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
        if (!m_splitPaneSnap.valid)
        {
            m_splitPaneSnap.schPropWasLeftHosted   = (m_leftHostedExtras.count("sch:Properties") > 0);
            m_splitPaneSnap.pcbPropWasLeftHosted   = (m_leftHostedExtras.count("pcb:Properties") > 0);
            m_splitPaneSnap.pcbLayersWasLeftHosted = (m_leftHostedExtras.count("pcb:LayersManager") > 0);
            m_splitPaneSnap.schPropShown           = IsWorkbenchPaneShown("sch:Properties");
            m_splitPaneSnap.schFilterShown         = IsWorkbenchPaneShown("sch:SelectionFilter");
            m_splitPaneSnap.pcbPropShown           = IsWorkbenchPaneShown("pcb:Properties");
            m_splitPaneSnap.pcbFilterShown         = IsWorkbenchPaneShown("pcb:SelectionFilter");
            m_splitPaneSnap.pcbLayersShown         = IsWorkbenchPaneShown("pcb:LayersManager");
            m_splitPaneSnap.valid                  = true;
        }

        syncLeftDockDocumentScopes(ActiveDocumentKind());

        if (schPl)
        {
            // Merge left Schematic Properties cleanly into the Left Single Dock (activate only if
            // Left Dock is already visible and Schematic Properties was shown).
            const bool activateSchPropInLeft =
                m_splitPaneSnap.schPropShown && m_managerFrame->ProjectTreePaneShown();
            MovePaneToLeftSingleTab("sch:Properties", activateSchPropInLeft);

            wxAuiManager& sAui = schPl->GetAuiManager();
            if (wxAuiPaneInfo& sf = sAui.GetPane(wxS("SelectionFilter"));
                sf.IsOk() && m_leftHostedExtras.count("sch:SelectionFilter") == 0 && sf.IsShown())
            {
                sf.Show(false);
                sAui.Update();
            }
        }

        if (wantPcbSide && pcbPl)
        {
            // Ensure right PCB Properties sits on the far Right dock (not split onto Left dock).
            if (m_leftHostedExtras.count("pcb:Properties") > 0)
            {
                MovePaneToRightStacked("pcb:Properties", true);
            }
            wxAuiManager& pAui = pcbPl->GetAuiManager();
            bool changed = false;
            if (wxAuiPaneInfo& sf = pAui.GetPane(wxS("SelectionFilter"));
                sf.IsOk() && m_leftHostedExtras.count("pcb:SelectionFilter") == 0 && sf.IsShown())
            {
                sf.Show(false);
                changed = true;
            }
            if (wxAuiPaneInfo& lm = pAui.GetPane(wxS("LayersManager"));
                lm.IsOk() && m_leftHostedExtras.count("pcb:LayersManager") == 0 && lm.IsShown())
            {
                lm.Show(false);
                changed = true;
            }
            bool propShownNow = false;
            if (wxAuiPaneInfo& p = pAui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName()); p.IsOk())
            {
                if (!p.IsShown())
                {
                    p.Show(true);
                    changed = true;
                }
                propShownNow = p.IsShown();
            }
            if (changed)
            {
                pAui.Update();
            }
            m_workspaceStage->SetSplitPropShown(propShownNow);
        }
    }

    if (wantDualSch && m_workspaceStage->GetComparePane())
    {
        syncComparePaneSheetsAndHighlight();
        auto* cmp = m_workspaceStage->GetComparePane();
        std::filesystem::path targetSheet = aCompareSheetOverride;
        std::string           targetTitle;
        if (targetSheet.empty())
        {
            const auto sheets = ListActiveProjectSchematics();
            wxString   curActive;
            if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
            {
                curActive = schPl->GetActiveViewFileName();
            }
            std::filesystem::path curActivePath;
            if (!curActive.IsEmpty())
            {
                curActivePath = std::filesystem::path(curActive.wc_str());
            }
            for (const auto& s : sheets)
            {
                std::error_code eqEc;
                if (curActivePath.empty() || !std::filesystem::equivalent(s, curActivePath, eqEc))
                {
                    targetSheet = s;
                    break;
                }
            }
            if (targetSheet.empty() && !sheets.empty())
            {
                targetSheet = sheets[0];
            }
        }
        if (!targetSheet.empty())
        {
            targetTitle = PathToUtf8(targetSheet.stem().empty() ? targetSheet.filename()
                                                                : targetSheet.stem());
            cmp->LoadSheetFile(targetSheet, targetTitle);
        }
    }

    m_workspaceStage->ApplyTheme(m_uiPrefs.dark_ui);
    m_workspaceStage->SyncChildBounds();
    syncLeftDockDocumentScopes(ActiveDocumentKind());
    SyncToolbarChromeState();
    refreshLinkBarChrome();
    return true;
}

void LIXTEEN_WORKBENCH_HOST::syncLeftDockDocumentScopes(lixteen::workbench::DocumentKind aTargetKind)
{
    if (!m_managerFrame)
    {
        return;
    }
    auto* leftHost = m_managerFrame->GetLeftDockHost();
    if (!leftHost)
    {
        return;
    }
    const bool allowSch =
        (aTargetKind == lixteen::workbench::DocumentKind::Schematic) ||
        (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single);
    const bool allowPcb =
        (aTargetKind == lixteen::workbench::DocumentKind::Pcb) ||
        (m_splitMode == lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal) ||
        (m_splitMode == lixteen::wb::WorkbenchSplitMode::SchPcbVertical) ||
        (m_splitMode == lixteen::wb::WorkbenchSplitMode::TripleSchSchPcb);
    leftHost->SetVisibleDocumentScopes(allowSch, allowPcb);
    m_managerFrame->SyncLeftDockCaption();
}

void LIXTEEN_WORKBENCH_HOST::ToggleQuickSplitView()
{
    if (m_splitMode == lixteen::wb::WorkbenchSplitMode::Single)
    {
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal);
    }
    else
    {
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
    }
}

lixteen::wb::LIXTEEN_CANVAS_LINK_BAR* LIXTEEN_WORKBENCH_HOST::GetActiveCanvasLinkBar(
    FRAME_T aFrameType) const
{
    if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aFrameType))
    {
        return tab->GetLinkBar();
    }
    return nullptr;
}

void LIXTEEN_WORKBENCH_HOST::AttachNotebookAndUi(
    wxAuiNotebook* aNotebook,
    LIXTEEN_CONTEXT_TOOLBAR* aToolbar,
    LIXTEEN_MESSAGES_PANE* aMessagesPane,
    LIXTEEN_AGENT_PANE* aAgentPane,
    lixteen::wb::LIXTEEN_GLOBAL_NET_SEARCH_PANE* aGlobalNetPane,
    lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE* aCheckInspectorPane)
{
    m_notebook           = aNotebook;
    m_toolbar            = aToolbar;
    m_messagesPane       = aMessagesPane;
    m_agentPane          = aAgentPane;
    m_globalNetPane      = aGlobalNetPane;
    m_checkInspectorPane = aCheckInspectorPane;

    registerAgentToolsAndStartMcp();
    LoadUiPreferences();
    ConfigureAutoSaveTimer();
    InitializeCloudAccountAndSync();

    // Route ALL KiCad ShowPreferences / ShowScopedPreferences / Shift+G Grid Properties calls
    // directly into our zero-flicker Apple Sequoia Settings Center or Quick Grid Dialog.
    EDA_BASE_FRAME::SetLixteenPreferencesLauncher(
        [this](EDA_BASE_FRAME* aFrame, EDA_BASE_FRAME::LIXTEEN_PREFS_SCOPE aScope,
               const wxString& aStartPage, const wxString& /*aStartParentPage*/) -> bool
        {
            if (!m_managerFrame) return false;
            if (aStartPage == _("Grids") || aStartPage.CmpNoCase(wxS("Grids")) == 0)
            {
                auto* df = dynamic_cast<EDA_DRAW_FRAME*>(aFrame);
                if (!df) df = dynamic_cast<EDA_DRAW_FRAME*>(ActivePlayer());
                if (df)
                {
                    lixteen::wb::ShowLixteenQuickGridDialog(m_managerFrame, df, this);
                    return true;
                }
            }
            lixteen::wb::SettingsCenterScope sc = lixteen::wb::SettingsCenterScope::Common;
            if (aScope == EDA_BASE_FRAME::LIXTEEN_PREFS_SCOPE::SCHEMATIC_ONLY)
                sc = lixteen::wb::SettingsCenterScope::Schematic;
            else if (aScope == EDA_BASE_FRAME::LIXTEEN_PREFS_SCOPE::PCB_ONLY)
                sc = lixteen::wb::SettingsCenterScope::Pcb;
            const std::string pageUtf8 = aStartPage.IsEmpty()
                                             ? std::string()
                                             : std::string(aStartPage.ToUTF8());
            lixteen::wb::ShowLixteenSettingsCenterDialog(m_managerFrame, this, sc, pageUtf8);
            return true;
        });

    if (m_managerFrame)
    {
        wxAuiManager& mgrAui = m_managerFrame->GetAuiManager();
        mgrAui.SetFlags(SanitizeSmoothAuiFlags(mgrAui.GetFlags()));
        if (!m_dockUxController)
        {
            m_dockUxController = std::make_unique<lixteen::wb::LixteenDockUxController>(this, m_managerFrame);
        }
        m_dockUxController->RegisterManagedAui(m_managerFrame, &mgrAui, "");
    }

    m_suppressLayoutSave = true;
    if (m_managerFrame && m_globalNetPane)
    {
        m_managerFrame->SetGlobalNetPaneDockLeft(m_uiPrefs.net_search_dock_left);
    }
    StripNotebookBordersAndSyncTheme(m_notebook, m_uiPrefs.dark_ui);

    if (m_systemConsoleLog.empty())
    {
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info,
            "workbench_ready",
            "ViaLeap 已就绪",
            "系统消息栏记录当前操作日志；ERC、DRC 与规范检查结果集中在左侧检查器中查看，各面板支持自由拖拽与「⇄ 位置」切换停靠。");
    }

    if (!isAutoTestModeActive())
    {
        ApplySavedPaneLayoutsFromPrefs();
    }

    if (m_checkInspectorPane)
    {
        m_checkInspectorPane->RefreshFromBoard();
    }
    if (m_messagesPane)
    {
        m_messagesPane->RefreshFromBoard();
    }

    if (m_toolbar)
    {
        m_toolbar->SetDocumentContext(ActiveDocumentKind());
    }
    if (m_managerFrame)
    {
        m_managerFrame->SyncMenuBarForDocumentKind(static_cast<int>(ActiveDocumentKind()));
    }

    if (m_agentPane)
    {
        m_agentPane->RefreshPaneState();
    }

    if (m_managerFrame)
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->Bind(wxEVT_ICONIZE, [this, aliveWeak](wxIconizeEvent& aEvt)
        {
            const auto alive = aliveWeak.lock();
            if (alive && alive->load() && m_managerFrame && !m_managerFrame->IsBeingDeleted())
            {
                if (aEvt.IsIconized())
                {
#ifdef __WXOSX__
                    for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
                    {
                        if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(ft))
                        {
                            if (KIWAY_PLAYER* pl = tab->GetPlayer())
                            {
                                lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(pl);
                            }
                        }
                    }
#endif
                }
                else
                {
                    m_managerFrame->CallAfter([this, aliveWeak]()
                    {
                        const auto alive2 = aliveWeak.lock();
                        if (!alive2 || !alive2->load() || !m_managerFrame || m_managerFrame->IsBeingDeleted() ||
                            m_managerFrame->IsIconized())
                        {
                            return;
                        }
                        m_managerFrame->GetAuiManager().Update();
                        if (m_workspaceStage)
                        {
                            m_workspaceStage->SyncChildBounds();
                        }
                        SyncActiveTabLayout(true);
                        m_managerFrame->Layout();
                        m_managerFrame->Refresh();
                    });
                }
            }
            aEvt.Skip();
        });
#ifdef __WXOSX__
        auto scheduleMacEmbedSync = [this, aliveWeak](bool aForce)
        {
            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load() || m_appClosing || !m_managerFrame ||
                m_managerFrame->IsBeingDeleted() || m_managerFrame->IsIconized())
            {
                return;
            }
            m_managerFrame->CallAfter([this, aliveWeak, aForce]()
            {
                const auto alive2 = aliveWeak.lock();
                if (!alive2 || !alive2->load() || m_appClosing || !m_managerFrame ||
                    m_managerFrame->IsBeingDeleted() || m_managerFrame->IsIconized())
                {
                    return;
                }
                if (m_workspaceStage)
                {
                    m_workspaceStage->SyncChildBounds();
                }
                SyncActiveTabLayout(aForce);
            });
        };
        m_managerFrame->Bind(wxEVT_SIZE, [scheduleMacEmbedSync](wxSizeEvent& aEvt)
        {
            scheduleMacEmbedSync(false);
            aEvt.Skip();
        });
        m_managerFrame->Bind(wxEVT_MOVE, [scheduleMacEmbedSync](wxMoveEvent& aEvt)
        {
            scheduleMacEmbedSync(false);
            aEvt.Skip();
        });
        m_managerFrame->Bind(wxEVT_MAXIMIZE, [scheduleMacEmbedSync](wxMaximizeEvent& aEvt)
        {
            scheduleMacEmbedSync(true);
            aEvt.Skip();
        });
        if (m_notebook)
        {
            m_notebook->Bind(wxEVT_MOVE, [scheduleMacEmbedSync](wxMoveEvent& aEvt)
            {
                scheduleMacEmbedSync(false);
                aEvt.Skip();
            });
            m_notebook->Bind(wxEVT_SIZE, [scheduleMacEmbedSync](wxSizeEvent& aEvt)
            {
                scheduleMacEmbedSync(false);
                aEvt.Skip();
            });
        }
#endif
        m_managerFrame->Bind(wxEVT_ACTIVATE, [this, aliveWeak](wxActivateEvent& aEvt)
        {
            const auto alive = aliveWeak.lock();
            if (alive && alive->load() && aEvt.GetActive() && m_deferredStartupUpdate &&
                m_managerFrame && !m_managerFrame->IsBeingDeleted() && !m_managerFrame->IsIconized())
            {
                auto pending = std::shared_ptr<lixteen::update::UpdateCheckResult>(
                    m_deferredStartupUpdate.release());
                m_managerFrame->CallAfter([this, aliveWeak, pending]()
                {
                    const auto alive2 = aliveWeak.lock();
                    if (!alive2 || !alive2->load() || !pending || !m_managerFrame ||
                        m_managerFrame->IsBeingDeleted())
                    {
                        return;
                    }
                    if (m_managerFrame->IsIconized() || !m_managerFrame->IsActive())
                    {
                        m_deferredStartupUpdate =
                            std::make_unique<lixteen::update::UpdateCheckResult>(*pending);
                        return;
                    }
                    showUpdateDialogWithCheck(pending.get());
                });
            }
            aEvt.Skip();
        });
    }

    SyncWorkbenchTitle();
    RefreshWelcomePanel();
    ApplyUiPreferences(false);
    if (m_managerFrame)
    {
        // ApplyUiPreferences already themed the agent and applied the full font tree.
        HandleDpiChanged(0, m_managerFrame->FromDIP(96));
    }
    m_suppressLayoutSave  = false;
    m_uiLayoutInitialized = true;
}

bool LIXTEEN_WORKBENCH_HOST::ShouldEmbedFrame(FRAME_T aFrameType) const
{
    return aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR;
}

void LIXTEEN_WORKBENCH_HOST::EmbedPlayer(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType)
{
    LIXTEEN_PERF_SCOPE perf("workbench.embed");
    if (!aPlayer || !m_notebook || !ShouldEmbedFrame(aFrameType))
    {
        return;
    }

    if (LIXTEEN_EDITOR_TAB_PANEL* existing = FindTabByFrameType(aFrameType))
    {
        existing->SetPlayer(aPlayer);
        existing->SyncPlayerBounds();
        LixteenApplyWindowChromeTheme(aPlayer);
        LixteenSyncMswControlSubtree(aPlayer);
        LixteenSyncMswControlSubtree(existing);
        return;
    }

    auto* tab = new LIXTEEN_EDITOR_TAB_PANEL(m_notebook, aFrameType, this);
    tab->SetPlayer(aPlayer);
    aPlayer->SetEmbeddedInWorkbench(true, tab);
    aPlayer->Show(false);
    aPlayer->SetSizeHints(120, 120, -1, -1);

    // Strip top-level menu bar before embedding so the unified workbench menu bar stays active
    if (wxMenuBar* oldMenu = aPlayer->GetMenuBar())
    {
        aPlayer->SetMenuBar(nullptr);
        delete oldMenu;
    }

    const wxSize initSize = m_notebook->GetClientSize();
    const int initW = std::max(400, initSize.x);
    const int initH = std::max(300, initSize.y);

#ifdef __WXMSW__
    if (HWND hwnd = static_cast<HWND>(aPlayer->GetHWND()))
    {
        LONG_PTR style = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
        style &= ~(WS_POPUP | WS_OVERLAPPEDWINDOW | WS_CAPTION | WS_THICKFRAME |
                   WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER);
        style |= (WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
        ::SetWindowLongPtrW(hwnd, GWL_STYLE, style);

        LONG_PTR exStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        exStyle &= ~(WS_EX_APPWINDOW | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME);
        ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);

        ::SetParent(hwnd, static_cast<HWND>(tab->GetHandle()));
        ::ShowWindow(hwnd, SW_HIDE);
        ::SetWindowPos(hwnd, nullptr, 0, 0, initW, initH,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
#elif defined(__WXOSX__)
    (void)initW;
    (void)initH;
    lixteen::wb::LixteenMacPrepareEmbeddedChildFrame(aPlayer);
#else
    aPlayer->Reparent(tab);
    aPlayer->SetSize(0, 0, initW, initH);
#endif

    tab->Show(false);
    perf.Mark("parent");
    m_notebook->AddPage(tab, computeTabLabel(aPlayer, aFrameType), false);
    m_notebook->SetTabCtrlHeight(0);
    StripNotebookBordersAndSyncTheme(m_notebook, m_uiPrefs.dark_ui);
    tab->SyncPlayerBounds();
    // StripNotebookBordersAndSyncTheme + SyncPlayerBounds keep the newly embedded tab ready;
    // never bounce back to Welcome or flash toolbar height while switching projects or viewing an active editor.
    if (!IsProjectSwitchInProgress() &&
        ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
    {
        syncNotebookPageVisibility();
    }

    if (APP_SETTINGS_BASE* cfg = aPlayer->config())
    {
        cfg->m_ColorTheme = wxString::FromUTF8(m_uiPrefs.color_theme);
    }
    applyPlayerInteractionSettings(aPlayer);
    perf.Mark("interactions");
    applyCustomHotkeysToActionList(false, false);
    if (TOOL_MANAGER* tm = aPlayer->GetToolManager(); tm && tm->GetActionManager())
    {
        tm->GetActionManager()->UpdateHotKeys(false);
    }
    perf.Mark("mount");
    syncEmbeddedPlayerChrome(aPlayer);
    perf.Mark("layout");
    // The first theme pass applies AUI and window chrome. The final tab HWND
    // traversal below includes the embedded player and its descendants.
    flushPlayerThemeIfNeeded(aPlayer);
    perf.Mark("theme");
    LixteenApplyUiFontToWindowTree(aPlayer);
    perf.Mark("fonts");

    aPlayer->Bind(wxEVT_AUI_PANE_CLOSE, [this, aPlayer](wxAuiManagerEvent& aEvt)
    {
        aEvt.Skip();
        if (m_uiLayoutInitialized && !m_suppressLayoutSave && !m_inTabSwitch &&
            !m_liveSashResizing && aPlayer && !aPlayer->IsBeingDeleted())
        {
            NotifyAuiLayoutChanged();
        }
    });
    if (m_dockUxController && (aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR))
    {
        const std::string prefix = (aFrameType == FRAME_PCB_EDITOR) ? "pcb:" : "sch:";
        m_dockUxController->RegisterManagedAui(aPlayer, &aPlayer->GetAuiManager(), prefix);
        aPlayer->Bind(wxEVT_DESTROY, [this, aPlayer](wxWindowDestroyEvent& aEvt)
        {
            if (aEvt.GetEventObject() == aPlayer && m_dockUxController)
            {
                m_dockUxController->UnregisterManagedAui(aPlayer);
            }
            aEvt.Skip();
        });
    }
    LixteenSyncMswControlSubtree(tab);

    if (aFrameType == FRAME_SCH)
    {
        wxAuiPaneInfo& hierPane = aPlayer->GetAuiManager().GetPane(wxS("SchematicHierarchy"));
        if (hierPane.IsOk() && (hierPane.IsShown() || hierPane.IsFloating()))
        {
            hierPane.Dock().Left().Show(false);
            aPlayer->GetAuiManager().Update();
        }
    }

    if (!IsProjectSwitchInProgress() &&
        ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
    {
        if (m_toolbar)
        {
            m_toolbar->SetDocumentContext(ActiveDocumentKind());
        }
        if (m_managerFrame)
        {
            m_managerFrame->SyncMenuBarForDocumentKind(static_cast<int>(ActiveDocumentKind()));
        }
    }

    SyncWorkbenchTitle();
    SyncToolbarChromeState();
    syncOuterStatusBarVisibility();
}

void LIXTEEN_WORKBENCH_HOST::ActivatePlayer(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType)
{
    if (!ShouldEmbedFrame(aFrameType))
    {
        if (aPlayer)
        {
            LixteenApplyWindowChromeTheme(aPlayer);
            if (!aPlayer->IsShown())
            {
                aPlayer->Show(true);
            }
            aPlayer->Raise();
            aPlayer->SetFocus();
        }
        SyncWorkbenchTitle();
        SyncToolbarChromeState();
        return;
    }

    if (!m_notebook)
    {
        return;
    }

    LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aFrameType);
    if (!tab && aPlayer)
    {
        EmbedPlayer(aPlayer, aFrameType);
        tab = FindTabByFrameType(aFrameType);
    }

    if (!tab)
    {
        return;
    }

    const int idx = findTabIndex(tab);
    if (m_suppressAutoActivateDepth > 0 && idx != wxNOT_FOUND && m_notebook->GetSelection() != idx)
    {
        if (aPlayer)
        {
            const wxString newLabel = computeTabLabel(aPlayer, aFrameType);
            if (m_notebook->GetPageText(static_cast<size_t>(idx)) != newLabel)
            {
                m_notebook->SetPageText(static_cast<size_t>(idx), newLabel);
            }
            syncPlayerChromeIfNeeded(aPlayer);
#ifdef __WXOSX__
            lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(aPlayer);
#else
            aPlayer->Show(false);
#endif
        }
        tab->Show(false);
        // StripNotebookBordersAndSyncTheme + SyncPlayerBounds keep the newly embedded tab ready;
    // never bounce back to Welcome or flash toolbar height while switching projects or viewing an active editor.
    if (!IsProjectSwitchInProgress() &&
        ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
    {
        syncNotebookPageVisibility();
    }
        SyncWorkbenchTitle();
        return;
    }

    if (idx != wxNOT_FOUND && m_notebook->GetSelection() == idx &&
        tab->IsShown() && aPlayer && aPlayer->IsShown())
    {
        const wxString newLabel = computeTabLabel(aPlayer, aFrameType);
        if (m_notebook->GetPageText(static_cast<size_t>(idx)) != newLabel)
        {
            m_notebook->SetPageText(static_cast<size_t>(idx), newLabel);
        }
        if ((aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR) &&
            !(aFrameType == FRAME_SCH && m_suppressRecordOpenSheetDepth > 0) &&
            m_managerFrame && m_managerFrame->GetProjectTreePane())
        {
            m_managerFrame->GetProjectTreePane()->HighlightActiveFile(aPlayer->GetActiveViewFileName());
        }
        syncPlayerChromeIfNeeded(aPlayer);
        flushPlayerThemeIfNeeded(aPlayer);
        SyncWorkbenchTitle();

        // Even when the target editor tab is already visible (e.g. switching directly from
        // Project A's schematic to Project B's schematic), ensure post-layout initial zoom-fit
        // still guards against a viewport left centered at (0, 0).
        if ((aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR) && m_managerFrame)
        {
            const int  key = static_cast<int>(aFrameType);
            const auto it  = m_pendingCrossProbe.find(key);
            const bool hasPendingMail =
                (it != m_pendingCrossProbe.end() && !it->second.empty());
            if (!hasPendingMail && !m_beaconActive[key])
            {
                std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
                m_managerFrame->CallAfter([this, aliveWeak, aFrameType]()
                {
                    const auto alive = aliveWeak.lock();
                    if (!alive || !alive->load() || !m_managerFrame)
                        return;
                    if (m_beaconActive[static_cast<int>(aFrameType)])
                        return;
                    KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(aFrameType, false);
                    if (!pl || !pl->HasLoadedProjectDocument())
                        return;
                    std::string zCmd(lixteen::contracts::kMailEnsureInitialZoomFit);
                    m_managerFrame->Kiway().ExpressMail(aFrameType, MAIL_LIXTEEN_RUN_CHECK, zCmd,
                                                        m_managerFrame);
                });
            }
        }
        return;
    }

    if (aPlayer && idx != wxNOT_FOUND &&
        m_notebook->GetPageText(static_cast<size_t>(idx)).IsEmpty())
    {
        const wxString newLabel = computeTabLabel(aPlayer, aFrameType);
        if (!newLabel.IsEmpty())
        {
            m_notebook->SetPageText(static_cast<size_t>(idx), newLabel);
        }
    }

    if (aPlayer && aFrameType == FRAME_SCH)
    {
        const wxString fn = aPlayer->GetActiveViewFileName();
        if (!fn.IsEmpty())
        {
            RecordOpenSchematicSheet(std::filesystem::path(fn.wc_str()));
        }
    }
    else if (aPlayer && aFrameType == FRAME_PCB_EDITOR && aPlayer->HasLoadedProjectDocument())
    {
        RecordOpenPcb();
    }

    const auto targetKind = (aFrameType == FRAME_PCB_EDITOR)
                                ? lixteen::workbench::DocumentKind::Pcb
                                : lixteen::workbench::DocumentKind::Schematic;
    activateNotebookPage(idx, aPlayer, aFrameType, targetKind);
}

void LIXTEEN_WORKBENCH_HOST::DetachPlayer(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType)
{
    if (!aPlayer || m_detachingPlayers.contains(aPlayer))
    {
        return;
    }

    if ((aFrameType == FRAME_PCB_EDITOR || aFrameType == FRAME_SCH) &&
        m_splitMode != lixteen::wb::WorkbenchSplitMode::Single)
    {
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
    }

    m_detachingPlayers.insert(aPlayer);
    restoreLeftHostedExtraPanesForParent(aPlayer);
    m_propLibDockHosts.erase(aPlayer);
    m_playerSyncedTheme.erase(aPlayer);
    m_playerChromeCompactSynced.erase(aPlayer);
    m_pendingCrossProbe.erase(static_cast<int>(aFrameType));
    m_beaconActive.erase(static_cast<int>(aFrameType));
    m_beaconTriggered.erase(static_cast<int>(aFrameType));
    if (aFrameType == FRAME_SCH)
    {
        m_schLinkCtx = lixteen::wb::CanvasLinkContext{};
        m_schLinkCtx.editor = "schematic";
        m_schLinkCtx.cross_probing_enabled = m_uiPrefs.cross_probing_enabled;
        m_schLinkCtxPopulated = false;
    }
    else if (aFrameType == FRAME_PCB_EDITOR)
    {
        m_pcbLinkCtx = lixteen::wb::CanvasLinkContext{};
        m_pcbLinkCtx.editor = "pcb";
        m_pcbLinkCtx.cross_probing_enabled = m_uiPrefs.cross_probing_enabled;
        m_pcbLinkCtxPopulated = false;
    }
    aPlayer->SetEmbeddedInWorkbench(false, nullptr);

    LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aFrameType);

#ifdef __WXMSW__
    if (HWND hwnd = static_cast<HWND>(aPlayer->GetHWND()))
    {
        ::ShowWindow(hwnd, SW_HIDE);
        if (tab && tab->GetHandle() && ::GetParent(hwnd) == static_cast<HWND>(tab->GetHandle()))
        {
            LONG_PTR style = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
            style &= ~WS_CHILD;
            style |= WS_POPUP;
            ::SetWindowLongPtrW(hwnd, GWL_STYLE, style);

            LONG_PTR exStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            exStyle &= ~WS_EX_APPWINDOW;
            exStyle |= WS_EX_TOOLWINDOW;
            ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);

            ::SetParent(hwnd, nullptr);
            ::ShowWindow(hwnd, SW_HIDE);
        }
    }
#elif defined(__WXOSX__)
    lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(aPlayer);
#endif

    if (tab)
    {
        tab->SetPlayer(nullptr);
        if (m_notebook)
        {
            const int idx = findTabIndex(tab);
            if (idx != wxNOT_FOUND)
            {
                const bool prevInSwitch = m_inTabSwitch;
                if (IsProjectSwitchInProgress())
                {
                    // Suppress wxAuiNotebook auto-selecting Welcome page 0 during cross-project switch!
                    m_inTabSwitch = true;
                }
                m_notebook->DeletePage(static_cast<size_t>(idx));
                m_inTabSwitch = prevInSwitch;
                if (IsProjectSwitchInProgress() && m_welcomePanel && m_welcomePanel->IsShown())
                {
                    m_welcomePanel->Show(false);
                }
            }
        }
    }

    m_detachingPlayers.erase(aPlayer);

    if (!IsProjectSwitchInProgress() && m_activeWorkspaceIdx >= 0 &&
        static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
    {
        auto& active = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
        if (aFrameType == FRAME_SCH)
        {
            active.open_schematic_files.clear();
            active.last_active_sch_file.clear();
        }
        else if (aFrameType == FRAME_PCB_EDITOR)
        {
            active.pcb_open = false;
        }
        active.last_doc_kind = ActiveDocumentKind();
    }

    if (m_managerFrame && !m_managerFrame->IsClosing() && !m_appClosing &&
        !IsProjectSwitchInProgress())
    {
        if (m_toolbar)
        {
            m_toolbar->SetDocumentContext(ActiveDocumentKind());
        }

        SyncWorkbenchTitle();
        SyncToolbarChromeState();
        syncOuterStatusBarVisibility();
        RefreshEditorBottomStrips(false);
    }
}

void LIXTEEN_WORKBENCH_HOST::UpdatePlayerTitle(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType,
                                               const wxString& aTitle)
{
    if (!m_notebook || !aPlayer)
    {
        return;
    }

    LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aFrameType);
    if (!tab)
    {
        return;
    }

    const int idx = findTabIndex(tab);
    if (idx != wxNOT_FOUND)
    {
        const wxString newLabel = computeTabLabel(aPlayer, aFrameType);
        if (m_notebook->GetPageText(static_cast<size_t>(idx)) != newLabel)
        {
            m_notebook->SetPageText(static_cast<size_t>(idx), newLabel);
        }
    }

    const auto activeKind = ActiveDocumentKind();
    const bool isCurrentActiveEditor =
        (aPlayer == ActivePlayer()) ||
        (aFrameType == FRAME_SCH && activeKind == lixteen::workbench::DocumentKind::Schematic) ||
        (aFrameType == FRAME_PCB_EDITOR && activeKind == lixteen::workbench::DocumentKind::Pcb);
    if (isCurrentActiveEditor &&
        (aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR) &&
        !(aFrameType == FRAME_SCH && (m_suppressRecordOpenSheetDepth > 0 || m_suppressAutoActivateDepth > 0)) &&
        m_managerFrame && m_managerFrame->GetProjectTreePane())
    {
        m_managerFrame->GetProjectTreePane()->HighlightActiveFile(aPlayer->GetActiveViewFileName());
    }
    if (aFrameType == FRAME_SCH && m_suppressAutoActivateDepth == 0 &&
        m_suppressRecordOpenSheetDepth == 0 && m_activeWorkspaceIdx >= 0 &&
        static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
    {
        const wxString fn = aPlayer->GetActiveViewFileName();
        if (!fn.IsEmpty())
        {
            RecordOpenSchematicSheet(std::filesystem::path(fn.wc_str()));
        }
    }
    else if (aFrameType == FRAME_PCB_EDITOR && m_suppressAutoActivateDepth == 0 &&
             aPlayer->HasLoadedProjectDocument())
    {
        RecordOpenPcb();
    }

    if (aFrameType == FRAME_PCB_EDITOR && m_workspaceStage)
    {
        m_workspaceStage->UpdateLivePcbTitle(aPlayer->GetActiveViewFileName());
    }

    if (!m_collectingPlayerTitles)
    {
        SyncWorkbenchTitle();
        refreshLinkBarChrome();
    }
}

void LIXTEEN_WORKBENCH_HOST::syncNotebookPageVisibility()
{
    if (!m_notebook)
    {
        return;
    }

    const int sel = m_notebook->GetSelection();
    for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
    {
        if (static_cast<int>(i) == sel)
        {
            continue;
        }
        wxWindow* page = m_notebook->GetPage(i);
        if (auto* inactiveTab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(page))
        {
            if (KIWAY_PLAYER* inactivePlayer = inactiveTab->GetPlayer())
            {
                if (!inactiveTab->IsSplitBorrowed())
                {
#ifdef __WXOSX__
                    lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(inactivePlayer);
#else
                    if (inactivePlayer->IsShown())
                    {
                        inactivePlayer->Show(false);
                    }
#endif
                }
            }
        }
        if (page && page->IsShown())
        {
            page->Show(false);
        }
    }

    if (sel != wxNOT_FOUND && static_cast<size_t>(sel) < m_notebook->GetPageCount())
    {
        wxWindow*    activePage = m_notebook->GetPage(static_cast<size_t>(sel));
        const wxRect nbRect     = m_notebook->GetClientRect();
        if (activePage)
        {
            if (nbRect.width > 0 && nbRect.height > 0 &&
                (activePage->GetSize().x <= 0 || activePage->GetSize().y <= 0))
            {
                activePage->SetSize(nbRect);
                activePage->Layout();
            }
            if (!activePage->IsShown())
            {
                activePage->Show(true);
            }
        }
    }
}

bool LIXTEEN_WORKBENCH_HOST::captureFullWorkbenchToPng(const std::filesystem::path& aOutPath)
{
    if (!m_managerFrame || !CaptureWindowToPng(m_managerFrame, m_managerFrame, aOutPath))
    {
        return false;
    }

#ifdef __WXMSW__
    wxImage frameImg(PathToWx(aOutPath), wxBITMAP_TYPE_PNG);
    bool    compositedAny = false;
    HWND    topHwnd       = static_cast<HWND>(m_managerFrame->GetHWND());
    RECT    topRc{};
    if (frameImg.IsOk() && topHwnd && ::GetWindowRect(topHwnd, &topRc))
    {
        for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
        {
            KIWAY_PLAYER* player = m_managerFrame->Kiway().Player(ft, false);
            wxWindow*     canvas = (player && player->IsShown()) ? player->GetToolCanvas() : nullptr;
            if (!canvas || !canvas->IsShownOnScreen())
            {
                continue;
            }
            HWND canvasHwnd = static_cast<HWND>(canvas->GetHWND());
            RECT canvasRc{};
            if (!canvasHwnd || !::GetWindowRect(canvasHwnd, &canvasRc))
            {
                continue;
            }
            const int relX = static_cast<int>(canvasRc.left - topRc.left);
            const int relY = static_cast<int>(canvasRc.top - topRc.top);
            const int cw   = static_cast<int>(canvasRc.right - canvasRc.left);
            const int ch   = static_cast<int>(canvasRc.bottom - canvasRc.top);
            if (cw >= 160 && ch >= 120)
            {
                const std::string editor = (ft == FRAME_SCH) ? "schematic" : "pcb";
                const std::filesystem::path tmpCanvasPath =
                    aOutPath.parent_path() / (aOutPath.stem().string() + "_" + editor + "_tmp.png");
                const auto res = executeAgentToolOnMainThread(
                    "canvas_export_preview_png",
                    nlohmann::json({{"editor", editor},
                                    {"output_path", PathToUtf8(tmpCanvasPath)},
                                    {"width_px", cw},
                                    {"height_px", ch}})
                        .dump());
                std::error_code ec;
                if (res.ok)
                {
                    wxImage canvasImg(PathToWx(tmpCanvasPath), wxBITMAP_TYPE_PNG);
                    std::filesystem::remove(tmpCanvasPath, ec);
                    if (canvasImg.IsOk())
                    {
                        if (canvasImg.GetWidth() != cw || canvasImg.GetHeight() != ch)
                        {
                            canvasImg.Rescale(cw, ch, wxIMAGE_QUALITY_BILINEAR);
                        }
                        const int dstX  = std::max(0, relX);
                        const int dstY  = std::max(0, relY);
                        const int copyW = std::min(cw, frameImg.GetWidth() - dstX);
                        const int copyH = std::min(ch, frameImg.GetHeight() - dstY);
                        if (copyW > 0 && copyH > 0)
                        {
                            if (copyW != cw || copyH != ch)
                            {
                                canvasImg = canvasImg.GetSubImage(wxRect(0, 0, copyW, copyH));
                            }
                            frameImg.Paste(canvasImg, dstX, dstY);
                            compositedAny = true;
                        }
                    }
                }
                else
                {
                    std::filesystem::remove(tmpCanvasPath, ec);
                }
            }
        }
        if (compositedAny)
        {
            frameImg.SaveFile(PathToWx(aOutPath), wxBITMAP_TYPE_PNG);
        }
    }
#endif

    return true;
}

void LIXTEEN_WORKBENCH_HOST::activateNotebookPage(int aTargetIdx,
                                                  KIWAY_PLAYER* aPlayer,
                                                  FRAME_T aFrameType,
                                                  lixteen::workbench::DocumentKind aTargetKind)
{
    if (!m_notebook || aTargetIdx == wxNOT_FOUND ||
        static_cast<size_t>(aTargetIdx) >= m_notebook->GetPageCount())
    {
        return;
    }

    struct TabSwitchGuard
    {
        bool& flag;
        bool  prev;
        explicit TabSwitchGuard(bool& f) : flag(f), prev(f) { flag = true; }
        ~TabSwitchGuard() { flag = prev; }
    } tabGuard(m_inTabSwitch);

    wxWindow* targetPage = m_notebook->GetPage(static_cast<size_t>(aTargetIdx));
    if (!targetPage)
    {
        return;
    }

    wxWindow* focusCanvas = nullptr;
    auto      tFocus0     = std::chrono::steady_clock::now();
    {
        WorkbenchRedrawLock                nbLock(m_notebook);
        std::optional<WorkbenchRedrawLock> subLock;
        if (m_toolbar && m_toolbar->SubBar())
        {
            subLock.emplace(m_toolbar->SubBar());
        }

        auto hideOtherPages = [&]()
        {
            for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
            {
                if (static_cast<int>(i) == aTargetIdx)
                {
                    continue;
                }
                wxWindow* page = m_notebook->GetPage(i);
                if (auto* inactiveTab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(page))
                {
                    if (KIWAY_PLAYER* inactivePl = inactiveTab->GetPlayer())
                    {
                        if (!inactiveTab->IsSplitBorrowed())
                        {
#ifdef __WXOSX__
                            lixteen::wb::LixteenMacDetachAndHideEmbeddedChildFrame(inactivePl);
#else
                            if (inactivePl->IsShown())
                            {
                                inactivePl->Show(false);
                            }
#endif
                        }
                    }
                }
                if (page && page->IsShown())
                {
                    page->Show(false);
                }
            }
        };

        const auto t0 = std::chrono::steady_clock::now();

        // Hide other pages BEFORE chrome height changes or ChangeSelection so
        // inactive GAL canvases never paint or process intermediate WM_SIZE events.
        hideOtherPages();

        const auto t1 = std::chrono::steady_clock::now();

        // 2. Coalesce outer statusbar + toolbar sub-bar BEFORE revealing target page
        const bool sbChanged = syncOuterStatusBarVisibility(true, aTargetKind);
        const bool tbHeightChanged =
            m_toolbar ? m_toolbar->SetDocumentContext(aTargetKind, true) : false;
        if (m_managerFrame)
        {
            m_managerFrame->SyncMenuBarForDocumentKind(static_cast<int>(aTargetKind));
            syncLeftDockDocumentScopes(aTargetKind);
        }
        if (m_managerFrame)
        {
            if (tbHeightChanged)
            {
                m_managerFrame->GetAuiManager().Update();
                m_managerFrame->Refresh(true);
                if (wxStatusBar* sb = m_managerFrame->GetStatusBar(); !sb || !sb->IsShown())
                {
                    m_lastAuiClientSize = m_managerFrame->GetClientSize();
                }
            }
            else if (sbChanged)
            {
                wxStatusBar* sb = m_managerFrame->GetStatusBar();
                if (sb && sb->IsShown())
                {
                    const int sbH = sb->GetSize().y > 0 ? sb->GetSize().y
                                                        : m_managerFrame->FromDIP(22);
#ifdef __WXMSW__
                    RECT rc{};
                    if (HWND mgrHwnd = static_cast<HWND>(m_managerFrame->GetHWND());
                        mgrHwnd && ::GetClientRect(mgrHwnd, &rc))
                    {
                        const int w = std::max(0L, rc.right - rc.left);
                        const int y = std::max(0L, rc.bottom - sbH);
                        if (HWND sbHwnd = static_cast<HWND>(sb->GetHWND()))
                        {
                            ::SetWindowPos(sbHwnd, HWND_TOP, 0, y, w, sbH,
                                           SWP_NOACTIVATE | SWP_SHOWWINDOW);
                            ::InvalidateRect(sbHwnd, nullptr, FALSE);
                        }
                    }
#else
                    const wxSize cs = m_managerFrame->GetClientSize();
                    sb->SetSize(0, cs.y, cs.x, sbH);
                    m_managerFrame->SendSizeEvent();
#endif
                }
                else
                {
                    const wxSize curCs = m_managerFrame->GetClientSize();
                    if (curCs != m_lastAuiClientSize)
                    {
                        m_managerFrame->GetAuiManager().Update();
                        m_lastAuiClientSize = curCs;
                    }
                }
            }
        }

        const auto t2 = std::chrono::steady_clock::now();

        // 3. Switch notebook selection silently and show target at its final dimensions
        if (auto* editorTab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(targetPage))
        {
            editorTab->SetReadyToShow(true);
        }
        if (m_notebook->GetSelection() != aTargetIdx)
        {
            m_notebook->ChangeSelection(static_cast<size_t>(aTargetIdx));
        }

        const auto t3 = std::chrono::steady_clock::now();

        const wxRect nbRect = m_notebook->GetClientRect();
        if (auto* editorTab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(targetPage))
        {
            if (nbRect.width > 0 && nbRect.height > 0 && editorTab->GetRect() != nbRect)
            {
                editorTab->SetSize(nbRect);
            }
            if (aPlayer)
            {
                if ((aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR) &&
                    !(aFrameType == FRAME_SCH && m_suppressRecordOpenSheetDepth > 0) &&
                    m_managerFrame && m_managerFrame->GetProjectTreePane())
                {
                    m_managerFrame->GetProjectTreePane()->HighlightActiveFile(
                        aPlayer->GetActiveViewFileName());
                }
#ifdef __WXOSX__
                if (!editorTab->IsShown())
                {
                    editorTab->Show(true);
                }
                editorTab->SyncPlayerBounds(true);
#else
                if (!aPlayer->IsShown())
                {
                    aPlayer->Show(true);
                }
                if (!editorTab->IsShown())
                {
                    editorTab->Show(true);
                }
                editorTab->SyncPlayerBounds(false);
#endif
                syncPlayerChromeIfNeeded(aPlayer);
                flushPlayerThemeIfNeeded(aPlayer);
                focusCanvas = aPlayer->GetToolCanvas();
            }
            else if (!editorTab->IsShown())
            {
                editorTab->Show(true);
            }
        }
        else
        {
            flushWelcomeThemeAndStateIfNeeded();
            if (nbRect.width > 0 && nbRect.height > 0 && targetPage->GetRect() != nbRect)
            {
                targetPage->SetSize(nbRect);
                targetPage->Layout();
            }
            if (!targetPage->IsShown())
            {
                targetPage->Show(true);
            }
        }

        const auto t4 = std::chrono::steady_clock::now();
        if (m_activeWorkspaceIdx >= 0 &&
            static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
        {
            auto& activeEntry        = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
            activeEntry.last_doc_kind = aTargetKind;
            if (aPlayer && aFrameType == FRAME_SCH &&
                m_suppressRecordOpenSheetDepth == 0 && m_suppressAutoActivateDepth == 0 &&
                !aPlayer->GetActiveViewFileName().IsEmpty())
            {
                activeEntry.last_active_sch_file =
                    std::filesystem::path(aPlayer->GetActiveViewFileName().wc_str());
            }
        }
        SyncWorkbenchTitle();
        refreshLinkBarChrome();
        syncFloatingBottomLoadPill(LixteenGetBottomLoadStatusSnapshot(),
                                   m_switchCurtainPanel.get() != nullptr);
        const auto t5 = std::chrono::steady_clock::now();

        if (m_tabSwitchProfile)
        {
            auto ms = [](const auto& a, const auto& b)
            {
                return std::chrono::duration<double, std::milli>(b - a).count();
            };
            m_tabSwitchProfile->hide_ms   += ms(t0, t1);
            m_tabSwitchProfile->chrome_ms += ms(t1, t2);
            m_tabSwitchProfile->nb_sel_ms += ms(t2, t3);
            m_tabSwitchProfile->show_ms   += ms(t3, t4);
            m_tabSwitchProfile->title_ms  += ms(t4, t5);
        }
        tFocus0 = t5;
    }

    const auto tAfterLock = std::chrono::steady_clock::now();
    if (m_tabSwitchProfile)
    {
        m_tabSwitchProfile->lock_release_ms +=
            std::chrono::duration<double, std::milli>(tAfterLock - tFocus0).count();
    }

    // 4. Outside WM_SETREDRAW lock: set canvas focus (only when workbench is foreground/active) and refresh GAL once
    if (focusCanvas)
    {
        if (m_managerFrame && m_managerFrame->IsShown() && !m_managerFrame->IsIconized() &&
            m_managerFrame->IsActive() && wxWindow::FindFocus() != focusCanvas)
        {
            focusCanvas->SetFocus();
        }
        if (EDA_DRAW_PANEL_GAL* galCanvas = dynamic_cast<EDA_DRAW_PANEL_GAL*>(focusCanvas))
        {
            if (galCanvas->GetGAL() && galCanvas->GetGAL()->IsInitialized())
            {
#ifdef __WXMSW__
                if (HWND galHwnd = static_cast<HWND>(galCanvas->GetHWND()))
                {
                    ::InvalidateRect(galHwnd, nullptr, FALSE);
                }
#elif defined(__WXOSX__)
                galCanvas->ResizeGal(true);
                galCanvas->ForceRefresh();
#else
                galCanvas->Refresh();
#endif
            }
            else
            {
                galCanvas->StartDrawing();
            }
        }
    }
    if (m_tabSwitchProfile)
    {
        const auto tEnd = std::chrono::steady_clock::now();
        m_tabSwitchProfile->focus_refresh_ms +=
            std::chrono::duration<double, std::milli>(tEnd - tAfterLock).count();
    }

    if (aPlayer && (aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR))
    {
        if (aFrameType == FRAME_SCH && aPlayer->HasLoadedProjectDocument())
        {
            std::string pCmd = std::string("LIXTEEN_SET_SCH_PAGE_PROTECT:") + (m_uiPrefs.sch_page_protect ? "1" : "0");
            m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, pCmd, m_managerFrame);
        }

        const int key = static_cast<int>(aFrameType);
        const bool hasPendingMail = [&]()
        {
            const auto it = m_pendingCrossProbe.find(key);
            return it != m_pendingCrossProbe.end() && !it->second.empty();
        }();

        if (hasPendingMail)
        {
            flushDeferredCrossProbeMail(aFrameType, aPlayer);
        }
        else if ((aFrameType == FRAME_SCH && !m_schLinkCtxPopulated) ||
                 (aFrameType == FRAME_PCB_EDITOR && !m_pcbLinkCtxPopulated))
        {
            std::string q(lixteen::contracts::kMailQueryLinkContext);
            if (aFrameType == FRAME_SCH)
            {
                m_schLinkCtxPopulated = true;
            }
            else
            {
                m_pcbLinkCtxPopulated = true;
            }
            m_managerFrame->Kiway().ExpressMail(aFrameType, MAIL_LIXTEEN_RUN_CHECK, q,
                                                m_managerFrame);
        }

        // Ensure first-time opened schematic/PCB or newly created project fits full page centered
        // once canvas layout & GAL StartDrawing() complete (skipped when a cross-probe jump is active).
        if (!hasPendingMail && !m_beaconActive[key] && m_managerFrame)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak, aFrameType]()
            {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame)
                    return;
                if (m_beaconActive[static_cast<int>(aFrameType)])
                    return;
                KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(aFrameType, false);
                if (!pl || !pl->HasLoadedProjectDocument())
                    return;
                std::string zCmd(lixteen::contracts::kMailEnsureInitialZoomFit);
                m_managerFrame->Kiway().ExpressMail(aFrameType, MAIL_LIXTEEN_RUN_CHECK, zCmd, m_managerFrame);
            });
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::handleBottomLoadStatusSnapshot(
    const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap)
{
    if (m_loadStatusClearTimer)
    {
        if (aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Ready)
        {
            m_loadStatusClearTimer->StartOnce(3200);
        }
        else
        {
            m_loadStatusClearTimer->Stop();
        }
    }

    if (m_notebook)
    {
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
        {
            if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(i)))
            {
                if (auto* strip = tab->GetBottomStrip())
                {
                    strip->OnLoadStatusSnapshot(aSnap);
                }
            }
        }
    }

    syncFloatingBottomLoadPill(aSnap, m_switchCurtainPanel.get() != nullptr);
}

void LIXTEEN_WORKBENCH_HOST::syncFloatingBottomLoadPill(
    const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& aSnap,
    bool                                aForceOverlay)
{
    const bool activePhase = (aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Loading ||
                              aSnap.phase == LIXTEEN_BOTTOM_LOAD_PHASE::Ready);
    bool anyBottomStripVisible = false;
    if (!aForceOverlay && activePhase && m_notebook)
    {
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
        {
            if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(i)))
            {
                if (auto* strip = tab->GetBottomStrip(); strip && strip->IsShownOnScreen())
                {
                    anyBottomStripVisible = true;
                    break;
                }
            }
        }
    }

    if (!activePhase || anyBottomStripVisible || !m_notebook || !m_notebook->GetParent() ||
        m_appClosing || !m_managerFrame || m_managerFrame->IsBeingDeleted())
    {
        if (wxWindow* pill = m_floatingLoadPill.get(); pill && pill->IsShown())
        {
            pill->Show(false);
        }
        return;
    }

    wxWindow*    slotParent = m_notebook->GetParent();
    const wxRect nbRect     = m_notebook->GetRect();
    if (nbRect.width < 160 || nbRect.height < 60)
    {
        return;
    }

    auto* pill = static_cast<LixteenFloatingBottomLoadPill*>(m_floatingLoadPill.get());
    if (!pill || pill->GetParent() != slotParent)
    {
        if (pill)
        {
            pill->Hide();
            pill->Destroy();
        }
        pill               = new LixteenFloatingBottomLoadPill(slotParent);
        m_floatingLoadPill = pill;
    }

    wxInfoDC infoDc(pill);
    const int  pillW  = lixteen::wb::MeasureSequoiaBottomLoadPillWidth(pill, infoDc, aSnap);
    const int stripH = slotParent->FromDIP(LixteenScaleUiDip(38));
    const int pillH  = slotParent->FromDIP(LixteenScaleUiDip(24));
    const int btnY   = std::max(slotParent->FromDIP(4), (stripH - pillH - slotParent->FromDIP(2)) / 2);
    if (pillW <= 0)
    {
        pill->Show(false);
        return;
    }

    const wxRect pillRect(nbRect.x + slotParent->FromDIP(8),
                          std::max(nbRect.y + slotParent->FromDIP(4),
                                   nbRect.GetBottom() - stripH + btnY),
                          std::min(pillW, std::max(80, nbRect.width - slotParent->FromDIP(16))),
                          pillH);
    pill->SetSnapshotAndBounds(aSnap, pillRect);
}

void LIXTEEN_WORKBENCH_HOST::OnManagerFrameResized()
{
    if (!m_managerFrame || m_inTabSwitch)
    {
        return;
    }
    syncFloatingBottomLoadPill(LixteenGetBottomLoadStatusSnapshot(),
                               m_switchCurtainPanel.get() != nullptr);

    wxStatusBar* sb = m_managerFrame->GetStatusBar();
    if (!sb || !sb->IsShown())
    {
        m_lastAuiClientSize = m_managerFrame->GetClientSize();
        return;
    }

    // Main frame resized while outer statusbar was shown: mark full-editor AUI client size stale.
    m_lastAuiClientSize = wxSize(-1, -1);
#ifdef __WXMSW__
    const int sbH = sb->GetSize().y > 0 ? sb->GetSize().y : m_managerFrame->FromDIP(22);
    RECT      rc{};
    if (HWND mgrHwnd = static_cast<HWND>(m_managerFrame->GetHWND());
        mgrHwnd && ::GetClientRect(mgrHwnd, &rc))
    {
        const int w = std::max(0L, rc.right - rc.left);
        const int y = std::max(0L, rc.bottom - sbH);
        if (HWND sbHwnd = static_cast<HWND>(sb->GetHWND()))
        {
            ::SetWindowPos(sbHwnd, HWND_TOP, 0, y, w, sbH, SWP_NOACTIVATE);
        }
    }
#endif
}

void LIXTEEN_WORKBENCH_HOST::SyncActiveTabLayout(bool aForce)
{
    if (!m_notebook)
    {
        return;
    }
    const wxRect nbRect = m_notebook->GetClientRect();
    const int    sel    = m_notebook->GetSelection();
    if (sel == wxNOT_FOUND || static_cast<size_t>(sel) >= m_notebook->GetPageCount())
    {
        return;
    }
    wxWindow* page = m_notebook->GetPage(static_cast<size_t>(sel));
    if (!page)
    {
        return;
    }
    if (nbRect.width > 0 && nbRect.height > 0 && (aForce || page->GetRect() != nbRect))
    {
        page->SetSize(nbRect);
    }
    if (auto* editorTab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(page))
    {
        editorTab->SyncPlayerBounds(aForce);
    }
    else
    {
        page->Layout();
        page->Refresh();
    }
}

void LIXTEEN_WORKBENCH_HOST::FlushUiBeforeBlockingLoad()
{
    if (!m_managerFrame || m_managerFrame->IsBeingDeleted() || m_appClosing ||
        !m_managerFrame->IsShown() || m_managerFrame->IsIconized())
    {
        return;
    }

    // During a seamless cross-project switch, keep the captured previous-editor curtain on top
    // and NEVER force-repaint the hidden Welcome page underneath!
    if (IsProjectSwitchInProgress())
    {
        if (wxWindow* curtain = m_switchCurtainPanel.get(); curtain && curtain->IsShown())
        {
#ifdef __WXMSW__
            if (HWND ch = static_cast<HWND>(curtain->GetHWND()))
            {
                ::RedrawWindow(ch, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            }
#else
            curtain->Refresh(false);
            curtain->Update();
#endif
        }
        return;
    }

    m_managerFrame->Layout();
    m_managerFrame->Refresh(false);
    m_managerFrame->Update();
#ifdef __WXMSW__
    if (m_notebook)
    {
        if (HWND nbHwnd = static_cast<HWND>(m_notebook->GetHWND()))
        {
            ::RedrawWindow(nbHwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        }
    }
#endif
}

void LIXTEEN_WORKBENCH_HOST::OnNotebookPageChanged()
{
    if (!m_notebook || m_inTabSwitch || IsProjectSwitchInProgress())
    {
        return;
    }

    const int sel = m_notebook->GetSelection();
    if (sel == wxNOT_FOUND || static_cast<size_t>(sel) >= m_notebook->GetPageCount())
    {
        return;
    }

    wxWindow* page = m_notebook->GetPage(static_cast<size_t>(sel));
    if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(page))
    {
        KIWAY_PLAYER* player = tab->GetPlayer();
        const FRAME_T ft     = tab->GetFrameType();
        const auto    kind   = (ft == FRAME_PCB_EDITOR)
                                   ? lixteen::workbench::DocumentKind::Pcb
                                   : lixteen::workbench::DocumentKind::Schematic;
        activateNotebookPage(sel, player, ft, kind);
    }
    else
    {
        activateNotebookPage(sel, nullptr, FRAME_SCH, lixteen::workbench::DocumentKind::Welcome);
    }
}

bool LIXTEEN_WORKBENCH_HOST::HandleNotebookPageCloseRequest(wxWindow* aPage,
                                                            wxAuiNotebookEvent& aEvent)
{
    auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(aPage);
    if (!tab || !m_managerFrame)
    {
        return false;
    }

    aEvent.Veto();
    const FRAME_T frameType = tab->GetFrameType();
    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
    m_managerFrame->CallAfter([this, aliveWeak, frameType]()
    {
        if (const auto alive = aliveWeak.lock(); alive && alive->load())
        {
            RequestCloseTab(frameType);
        }
    });
    return true;
}

void LIXTEEN_WORKBENCH_HOST::RequestCloseTab(FRAME_T aFrameType)
{
    if (!m_managerFrame)
    {
        return;
    }

    m_managerFrame->Kiway().PlayerClose(aFrameType, false);
}

lixteen::workbench::DocumentKind LIXTEEN_WORKBENCH_HOST::ActiveDocumentKind() const
{
    if (!m_notebook)
    {
        return lixteen::workbench::DocumentKind::Welcome;
    }

    const int sel = m_notebook->GetSelection();
    if (sel == wxNOT_FOUND)
    {
        return lixteen::workbench::DocumentKind::Welcome;
    }

    if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(static_cast<size_t>(sel))))
    {
        if (tab->GetFrameType() == FRAME_SCH)
        {
            return lixteen::workbench::DocumentKind::Schematic;
        }
        if (tab->GetFrameType() == FRAME_PCB_EDITOR)
        {
            return lixteen::workbench::DocumentKind::Pcb;
        }
    }

    return lixteen::workbench::DocumentKind::Welcome;
}

KIWAY_PLAYER* LIXTEEN_WORKBENCH_HOST::ActivePlayer() const
{
    if (!m_notebook)
    {
        return nullptr;
    }

    const int sel = m_notebook->GetSelection();
    if (sel == wxNOT_FOUND)
    {
        return nullptr;
    }

    if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(static_cast<size_t>(sel))))
    {
        return tab->GetPlayer();
    }

    return nullptr;
}

LIXTEEN_EDITOR_TAB_PANEL* LIXTEEN_WORKBENCH_HOST::FindTabByFrameType(FRAME_T aFrameType) const
{
    if (!m_notebook)
    {
        return nullptr;
    }

    for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
    {
        if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(i)))
        {
            if (tab->GetFrameType() == aFrameType)
            {
                return tab;
            }
        }
    }

    return nullptr;
}

bool LIXTEEN_WORKBENCH_HOST::SwitchToDocumentKind(lixteen::workbench::DocumentKind aKind)
{
    if (!m_notebook)
    {
        return false;
    }

    if (aKind == lixteen::workbench::DocumentKind::Welcome)
    {
        if (m_partsStudioDlg)
        {
            m_partsStudioDlg->Destroy();
            m_partsStudioDlg = nullptr;
        }
        if (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single)
        {
            SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
        }
        if (m_notebook->GetPageCount() > 0)
        {
            wxWindow* p0 = m_notebook->GetPage(0);
            if (m_notebook->GetSelection() == 0 && p0 && p0->IsShown())
            {
                flushWelcomeThemeAndStateIfNeeded();
                SyncWorkbenchTitle();
                return true;
            }
            activateNotebookPage(0, nullptr, FRAME_SCH, lixteen::workbench::DocumentKind::Welcome);
            return true;
        }
        return false;
    }

    const FRAME_T targetType = (aKind == lixteen::workbench::DocumentKind::Schematic)
                                   ? FRAME_SCH
                                   : FRAME_PCB_EDITOR;
    return SwitchToOrOpenPlayer(targetType);
}

KIWAY_PLAYER* LIXTEEN_WORKBENCH_HOST::LoadedPlayer(FRAME_T aFrameType) const
{
    if (!m_managerFrame)
    {
        return nullptr;
    }
    KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(aFrameType, false);
    if (!pl)
    {
        return nullptr;
    }
    if ((aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR) &&
        !pl->HasLoadedProjectDocument())
    {
        return nullptr;
    }
    return pl;
}

bool LIXTEEN_WORKBENCH_HOST::SwitchToOrOpenPlayer(FRAME_T aFrameType)
{
    if (aFrameType == FRAME_PCB_EDITOR && m_openingWorkspacePcb)
        return false;
    if (aFrameType == FRAME_PCB_EDITOR &&
        m_splitMode != lixteen::wb::WorkbenchSplitMode::Single)
    {
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
    }

    // When re-opening FRAME_SCH for a project that already has previously opened non-root
    // sheets (e.g. returning from PCB to schematic), land directly on the last opened sheet
    // instead of transiently loading and recording page 1.
    if (aFrameType == FRAME_SCH && m_managerFrame &&
        !LoadedPlayer(FRAME_SCH) &&
        m_suppressRecordOpenSheetDepth == 0)
    {
        const auto pendingIt = m_pendingCrossProbe.find(static_cast<int>(FRAME_SCH));
        const bool hasPendingSchCrossProbe =
            (pendingIt != m_pendingCrossProbe.end() && !pendingIt->second.empty());
        if (!hasPendingSchCrossProbe)
        {
            if (const auto* active = ActiveWorkspaceProject();
                active && !active->open_schematic_files.empty())
            {
                std::error_code ec;
                const std::filesystem::path targetSch =
                    (!active->last_active_sch_file.empty() &&
                     std::filesystem::exists(active->last_active_sch_file, ec))
                        ? active->last_active_sch_file
                        : active->open_schematic_files.front();
                if (!targetSch.empty() && std::filesystem::exists(targetSch, ec))
                {
                    return NavigateToSchematicSheet(targetSch);
                }
            }
        }
    }

    return openOrEnsurePlayer(aFrameType, true, /*aPromptIfMissing=*/true);
}

bool LIXTEEN_WORKBENCH_HOST::openOrEnsurePlayer(FRAME_T aFrameType, bool aFocusTab, bool aPromptIfMissing)
{
    if (!m_managerFrame)
    {
        return false;
    }

    if (KIWAY_PLAYER* loaded = LoadedPlayer(aFrameType))
    {
        if (aFocusTab)
        {
            ActivatePlayer(loaded, aFrameType);
            loaded->Raise();
        }
        return true;
    }

    KIWAY_PLAYER* standbyPlayer = m_managerFrame->Kiway().Player(aFrameType, false);
    if (standbyPlayer && aFrameType != FRAME_SCH && aFrameType != FRAME_PCB_EDITOR)
    {
        if (aFocusTab)
        {
            standbyPlayer->Raise();
        }
        return true;
    }

    if (!m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先新建或打开一个工程，然后再打开原理图或 PCB 编辑器。"),
                     wxString::FromUTF8("ViaLeap"),
                     wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    // Fast path 1: Instant < 50 ms in-memory hot-cache restore if this project's document was parked!
    const std::filesystem::path activeProjPath =
        ActiveWorkspaceProject()
            ? ActiveWorkspaceProject()->project_file
            : PathFromUtf8(SafeUtf8(m_managerFrame->GetProjectFileName()));
    if (!activeProjPath.empty() && (aFrameType == FRAME_SCH || aFrameType == FRAME_PCB_EDITOR))
    {
        std::filesystem::path desiredView;
        if (aFrameType == FRAME_SCH)
        {
            if (const auto* active = ActiveWorkspaceProject();
                active && !active->last_active_sch_file.empty())
            {
                desiredView = active->last_active_sch_file;
            }
            else
            {
                const wxString rootSch = m_managerFrame->SchFileName();
                if (!rootSch.IsEmpty())
                {
                    desiredView = PathFromUtf8(SafeUtf8(rootSch));
                }
            }
        }
        else if (aFrameType == FRAME_PCB_EDITOR)
        {
            const wxString rootPcb = m_managerFrame->PcbFileName();
            if (!rootPcb.IsEmpty())
            {
                desiredView = PathFromUtf8(SafeUtf8(rootPcb));
            }
        }
        if (TryRestoreHotProjectDocument(aFrameType, activeProjPath, desiredView, aFocusTab))
        {
            return true;
        }
    }

    TOOL_MANAGER* mgrToolMgr = m_managerFrame->GetToolManager();
    if (!mgrToolMgr)
    {
        return false;
    }

    if (aFrameType != FRAME_SCH && aFrameType != FRAME_PCB_EDITOR)
    {
        return false;
    }

    const bool isSch = (aFrameType == FRAME_SCH);
    const wxString defaultFile = isSch ? m_managerFrame->SchFileName() : m_managerFrame->PcbFileName();
    const wxString legacyFile  = isSch ? m_managerFrame->SchLegacyFileName() : m_managerFrame->PcbLegacyFileName();

    wxString targetFile;
    if (!defaultFile.IsEmpty() && wxFileExists(defaultFile))
    {
        targetFile = defaultFile;
    }
    else if (!legacyFile.IsEmpty() && wxFileExists(legacyFile))
    {
        targetFile = legacyFile;
    }
    else
    {
        // Fallback: rescan the active project directory in case the schematic/PCB file has a
        // different stem than the .kicad_pro filename (e.g. after import or rename).
        if (m_activeWorkspaceIdx >= 0 &&
            static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
        {
            auto& activeEntry = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
            scanWorkspaceProjectFiles(activeEntry);
            std::error_code ec;
            if (isSch)
            {
                if (!activeEntry.last_active_sch_file.empty() &&
                    std::filesystem::exists(activeEntry.last_active_sch_file, ec))
                {
                    targetFile = PathToWx(activeEntry.last_active_sch_file);
                }
                else
                {
                    for (const auto& cand : activeEntry.schematic_files)
                    {
                        if (!cand.empty() && std::filesystem::exists(cand, ec))
                        {
                            targetFile = PathToWx(cand);
                            break;
                        }
                    }
                }
            }
            else
            {
                for (const auto& cand : activeEntry.pcb_files)
                {
                    if (!cand.empty() && std::filesystem::exists(cand, ec))
                    {
                        targetFile = PathToWx(cand);
                        break;
                    }
                }
            }
        }
    }

    if (targetFile.IsEmpty())
    {
        const bool canPrompt =
            aFocusTab && aPromptIfMissing && !m_appClosing &&
            !IsProjectSwitchInProgress() && m_seamlessCurtainDepth == 0;
        if (!canPrompt)
        {
            return false;
        }

        std::filesystem::path stubPath;
        if (!defaultFile.IsEmpty())
        {
            stubPath = PathFromUtf8(SafeUtf8(defaultFile));
        }
        else if (!activeProjPath.empty())
        {
            stubPath = activeProjPath.parent_path() /
                       PathFromUtf8(PathToUtf8(activeProjPath.stem()) +
                                    (isSch ? ".kicad_sch" : ".kicad_pcb"));
        }

        const std::string expectedFileName =
            !stubPath.empty() ? PathToUtf8(stubPath.filename())
                              : (isSch ? "<工程名>.kicad_sch" : "<工程名>.kicad_pcb");

        lixteen::wb::SequoiaActionDialogSpec spec;
        spec.icon              = lixteen::wb::SequoiaDialogIcon::Info;
        spec.primary_variant   = lixteen::wb::MacButtonVariant::PrimaryAccent;
        spec.secondary_variant = lixteen::wb::MacButtonVariant::TintedAccent;
        spec.cancel_label      = "取消";
        spec.default_to_cancel = false;

        if (isSch)
        {
            spec.title = "当前工程尚未包含原理图文件";
            spec.message =
                "当前工程目录中未找到原理图文件（" + expectedFileName + "）。\n\n"
                "您可以新建一份空白原理图开始绘制，或将外部原理图（OrCAD .dsn / Altium / 立创 / PADS 等）补充导入到当前工程。";
            spec.primary_label   = "新建空白原理图";
            spec.secondary_label = "导入外部原理图...";
        }
        else
        {
            spec.title = "当前工程尚未包含 PCB 文件";
            spec.message =
                "当前工程目录中未找到 PCB 文件（" + expectedFileName + "）。\n\n"
                "您可以新建一份空白 PCB 开始布局布线，或将外部 PCB（Allegro / Altium / PADS / 立创等）补充导入到当前工程。";
            spec.primary_label   = "新建空白 PCB";
            spec.secondary_label = "导入外部 PCB...";
        }

        const auto importCounts = m_messagesBoard.Counts(lixteen::workbench::DiagnosticSource::Import);
        if (importCounts.errors > 0 || importCounts.warnings > 0)
        {
            spec.message += "\n\n提示：当前工程存在 " +
                            std::to_string(importCounts.errors + importCounts.warnings) +
                            " 条导入诊断记录。若此前导入外部" +
                            std::string(isSch ? "原理图" : " PCB ") +
                            "失败，可在底部「检查」面板查看具体原因。";
        }

        const auto choice = lixteen::wb::ShowSequoiaActionDialog(m_managerFrame, spec);
        if (choice.action == lixteen::wb::SequoiaDialogAction::Secondary)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak]()
            {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame || m_appClosing)
                {
                    return;
                }
                PromptMergeIntoActiveProject();
            });
            return false;
        }
        if (choice.action != lixteen::wb::SequoiaDialogAction::Primary)
        {
            return false;
        }

        if (stubPath.empty())
        {
            lixteen::wb::ShowSequoiaNotice(
                m_managerFrame,
                isSch ? "无法新建空白原理图" : "无法新建空白 PCB",
                "未能确定当前工程目录路径，请重新打开工程后再试。",
                lixteen::wb::SequoiaDialogIcon::Warning);
            return false;
        }

        std::string stubContent;
        if (isSch)
        {
            const std::string uuidStr = KIID().AsString().ToStdString();
            stubContent =
                "(kicad_sch\n"
                "\t(version 20260306)\n"
                "\t(generator \"eeschema\")\n"
                "\t(generator_version \"10.0\")\n"
                "\t(uuid \"" + uuidStr + "\")\n"
                "\t(paper \"A4\")\n"
                "\t(lib_symbols)\n"
                "\t(sheet_instances\n"
                "\t\t(path \"/\"\n"
                "\t\t\t(page \"1\")\n"
                "\t\t)\n"
                "\t)\n"
                "\t(embedded_fonts no)\n"
                ")\n";
        }
        else
        {
            stubContent =
                "(kicad_pcb\n"
                "\t(version 20260206)\n"
                "\t(generator \"pcbnew\")\n"
                "\t(generator_version \"10.0\")\n"
                ")\n";
        }

        std::error_code ec;
        if (!stubPath.parent_path().empty())
        {
            std::filesystem::create_directories(stubPath.parent_path(), ec);
        }
        bool wroteOk = false;
        if (!ec)
        {
            std::ofstream ofs(stubPath, std::ios::binary | std::ios::trunc);
            if (ofs.is_open())
            {
                ofs.write(stubContent.data(), static_cast<std::streamsize>(stubContent.size()));
                ofs.flush();
                wroteOk = ofs.good() && std::filesystem::exists(stubPath, ec);
            }
        }
        if (!wroteOk)
        {
            lixteen::wb::ShowSequoiaNotice(
                m_managerFrame,
                isSch ? "新建空白原理图失败" : "新建空白 PCB 失败",
                "无法写入文件：\n" + PathToUtf8(stubPath) + "\n\n请检查工程目录写入权限。",
                lixteen::wb::SequoiaDialogIcon::Warning);
            return false;
        }

        if (m_activeWorkspaceIdx >= 0 &&
            static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
        {
            scanWorkspaceProjectFiles(m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)]);
        }
        m_managerFrame->ReCreateTreePrj();
        RefreshWelcomePanel();
        targetFile = PathToWx(stubPath);
    }

    struct SuppressActivateGuard
    {
        int& depth;
        bool active;
        explicit SuppressActivateGuard(int& d, bool en) : depth(d), active(en)
        {
            if (active)
            {
                ++depth;
            }
        }
        ~SuppressActivateGuard()
        {
            if (active && depth > 0)
            {
                --depth;
            }
        }
    };
    const SuppressActivateGuard suppressGuard(m_suppressAutoActivateDepth, !aFocusTab);

    // If cold-opening FRAME_SCH solely to flush deferred cross-probe mail (which will jump
    // straight to the target symbol/net's sheet), suppress recording the transient root page 1.
    const bool hasDeferredSchJump = [&]()
    {
        if (aFrameType != FRAME_SCH || !aFocusTab)
            return false;
        const auto it = m_pendingCrossProbe.find(static_cast<int>(FRAME_SCH));
        return it != m_pendingCrossProbe.end() && !it->second.empty();
    }();

    std::optional<PcbStartupStatus> startupStatus;
    if (aFrameType == FRAME_PCB_EDITOR && aFocusTab)
        startupStatus.emplace(wxFileName(targetFile).GetFullName());
    else
        FlushUiBeforeBlockingLoad();

    const bool isDefaultProjectFile =
        (!defaultFile.IsEmpty() && targetFile == defaultFile) ||
        (!legacyFile.IsEmpty() && targetFile == legacyFile);

    KIWAY_PLAYER* created = nullptr;
    {
        const ScopedSuppressRecordOpenSheet suppressDeferredRoot(
            m_suppressRecordOpenSheetDepth, hasDeferredSchJump);

        if (standbyPlayer || !isDefaultProjectFile)
        {
            KIWAY_PLAYER* targetPl = standbyPlayer;
            if (!targetPl)
            {
                try
                {
                    targetPl = m_managerFrame->Kiway().Player(aFrameType, true);
                }
                catch (const IO_ERROR& err)
                {
                    wxLogError(wxString::FromUTF8("编辑器加载失败：\n") + err.What());
                    return false;
                }
            }
            if (!targetPl)
            {
                return false;
            }
            std::vector<wxString> files{targetFile};
            if (!targetPl->OpenProjectFiles(files))
            {
                return false;
            }
        }
        else if (isSch)
        {
            mgrToolMgr->RunAction(KICAD_MANAGER_ACTIONS::editSchematic);
        }
        else
        {
            mgrToolMgr->RunAction(KICAD_MANAGER_ACTIONS::editPCB);
        }

        created = LoadedPlayer(aFrameType);
        if (created && aFrameType == FRAME_SCH)
        {
            std::string pCmd = std::string("LIXTEEN_SET_SCH_PAGE_PROTECT:") + (m_uiPrefs.sch_page_protect ? "1" : "0");
            m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, pCmd, m_managerFrame);
        }
        if (created)
        {
            EnforceHotDocMemoryPolicy();
            if (aFocusTab)
            {
                ActivatePlayer(created, aFrameType);
                created->Raise();
                if (isSch && !isDefaultProjectFile && !hasDeferredSchJump)
                {
                    RecordOpenSchematicSheet(PathFromUtf8(SafeUtf8(targetFile)));
                }
                if (const auto it = m_pendingCrossProbe.find(static_cast<int>(aFrameType));
                    it != m_pendingCrossProbe.end() && !it->second.empty())
                {
                    // Keep a copy for a post-layout replay on cold open so GAL StartDrawing/Resize never drops zoom/beacon
                    std::vector<PendingCrossProbeMail> coldReplay = it->second;
                    flushDeferredCrossProbeMail(aFrameType, created);
                    if (!coldReplay.empty() && m_managerFrame)
                    {
                        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
                        m_managerFrame->CallAfter([this, aliveWeak, aFrameType, coldReplay = std::move(coldReplay)]() mutable
                        {
                            const auto alive = aliveWeak.lock();
                            if (!alive || !alive->load() || !m_managerFrame)
                                return;
                            KIWAY_PLAYER* pl = LoadedPlayer(aFrameType);
                            if (!pl)
                                return;
                            struct BypassGuard
                            {
                                bool& flag;
                                explicit BypassGuard(bool& f) : flag(f) { flag = true; }
                                ~BypassGuard() { flag = false; }
                            } guard(m_bypassCrossProbeIntercept);
                            for (auto& pkt : coldReplay)
                            {
                                m_managerFrame->Kiway().ExpressMail(aFrameType, pkt.command, pkt.payload, m_managerFrame);
                            }
                        });
                    }
                }
            }
            else if (standbyPlayer)
            {
                // Keep hidden background-loaded editor tab title in sync without stealing focus
                ActivatePlayer(created, aFrameType);
            }
        }
    }

    if (created && hasDeferredSchJump && m_suppressRecordOpenSheetDepth == 0)
    {
        recordActiveSchematicSheetIfOpen();
    }

    return created != nullptr;
}

bool LIXTEEN_WORKBENCH_HOST::RunActiveEditorAction(const std::string& aActionName)
{
    if (!m_managerFrame || aActionName.empty())
    {
        return false;
    }

    if (aActionName.rfind("kicad.", 0) == 0)
    {
        if (TOOL_MANAGER* tm = m_managerFrame->GetToolManager())
        {
            return DispatchToolbarActionWithoutCursorPrime(tm, aActionName);
        }
        return false;
    }

    KIWAY_PLAYER* player = ActivePlayer();
    if (!player && (aActionName == "common.Control.updatePcbFromSchematic" ||
                    aActionName == "common.Control.updateSchematicFromPCB"))
    {
        const FRAME_T target = (aActionName == "common.Control.updateSchematicFromPCB")
                                   ? FRAME_PCB_EDITOR
                                   : FRAME_SCH;
        if (openOrEnsurePlayer(target, true))
        {
            player = ActivePlayer();
        }
    }

    if (!player && aActionName.rfind("common.SuiteControl.", 0) == 0)
    {
        return RunSuiteManagerAction(aActionName);
    }

    if (!player || !player->GetToolManager())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开或切换到“原理图”/“PCB”工程视图再执行此操作。"),
                     wxString::FromUTF8("ViaLeap"),
                     wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    lixteen::workbench::RecordDiagnosticBreadcrumb("editor_action", aActionName);
    const bool ran = DispatchToolbarActionWithoutCursorPrime(player->GetToolManager(), aActionName);
    SyncAllPlayerTitles();

    if (wxWindow* canvas = player->GetToolCanvas())
    {
        canvas->SetFocus();
    }

    return ran;
}

bool LIXTEEN_WORKBENCH_HOST::RunSuiteManagerAction(const std::string& aActionName)
{
    if (!m_managerFrame || aActionName.empty())
    {
        return false;
    }
    if (TOOL_MANAGER* tm = m_managerFrame->GetToolManager())
    {
        return DispatchToolbarActionWithoutCursorPrime(tm, aActionName);
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::RunEditorAction(FRAME_T aTargetFrame,
                                             const std::string& aActionName,
                                             bool aFocusEditor)
{
    if (!m_managerFrame || aActionName.empty())
    {
        return false;
    }

    if (aActionName.rfind("kicad.", 0) == 0)
    {
        return RunSuiteManagerAction(aActionName);
    }

    if (aTargetFrame == FRAME_SCH || aTargetFrame == FRAME_PCB_EDITOR)
    {
        if (!openOrEnsurePlayer(aTargetFrame, aFocusEditor))
        {
            LixteenShowMessageBox(wxString::FromUTF8("请先打开或新建一个包含原理图 / PCB 的工程后再执行此操作。"),
                         wxString::FromUTF8("ViaLeap"),
                         wxOK | wxICON_INFORMATION, m_managerFrame);
            return false;
        }
    }

    KIWAY_PLAYER* target = m_managerFrame->Kiway().Player(aTargetFrame, false);
    if (!target || !target->GetToolManager())
    {
        return RunActiveEditorAction(aActionName);
    }

    lixteen::workbench::RecordDiagnosticBreadcrumb("editor_action", aActionName);
    const bool ran = DispatchToolbarActionWithoutCursorPrime(target->GetToolManager(), aActionName);
    SyncAllPlayerTitles();

    // Never steal focus back to the 2D PCB canvas right after opening/raising the 3D Viewer window!
    if (aFocusEditor && aActionName != "common.Control.show3DViewer")
    {
        if (wxWindow* canvas = target->GetToolCanvas())
        {
            canvas->SetFocus();
        }
    }

    return ran;
}

bool LIXTEEN_WORKBENCH_HOST::OpenSchematicSetupDialog(const std::string& aPageKey)
{
    if (!m_managerFrame || !SwitchToOrOpenPlayer(FRAME_SCH))
    {
        return false;
    }

    if (aPageKey.empty())
    {
        return RunEditorAction(FRAME_SCH, "eeschema.EditorControl.schematicSetup", true);
    }

    std::string payload = "LIXTEEN_OPEN_SCH_SETUP:" + aPageKey;
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    SyncAllPlayerTitles();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::OpenBoardSetupDialog(const std::string& aPageKey)
{
    if (!m_managerFrame || !SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
    {
        return false;
    }

    if (aPageKey.empty())
    {
        return RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.boardSetup", true);
    }

    std::string payload = "LIXTEEN_OPEN_BOARD_SETUP:" + aPageKey;
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    SyncAllPlayerTitles();
    return true;
}

void LIXTEEN_WORKBENCH_HOST::OpenSchematicPreferencesDialog(const std::string& aPage)
{
    if (!m_managerFrame)
    {
        return;
    }
    lixteen::wb::ShowLixteenSettingsCenterDialog(
        m_managerFrame, this, lixteen::wb::SettingsCenterScope::Schematic, aPage);
    if (m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        std::string syncPayload = "LIXTEEN_SYNC_PREFS";
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, syncPayload, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::OpenPcbPreferencesDialog(const std::string& aPage)
{
    if (!m_managerFrame)
    {
        return;
    }
    lixteen::wb::ShowLixteenSettingsCenterDialog(
        m_managerFrame, this, lixteen::wb::SettingsCenterScope::Pcb, aPage);
    if (KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        if (APP_SETTINGS_BASE* cfg = pcbPl->config())
        {
            if (m_uiPrefs.pcb_click_auto_highlight_net != cfg->m_CrossProbing.auto_highlight)
            {
                SetPcbClickAutoHighlightNet(cfg->m_CrossProbing.auto_highlight);
            }
        }
        std::string syncPayload = "LIXTEEN_SYNC_PREFS";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, syncPayload, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::OpenWorkbenchCommonPreferencesDialog(const std::string& aPage)
{
    if (!m_managerFrame)
    {
        return;
    }
    lixteen::wb::ShowLixteenSettingsCenterDialog(
        m_managerFrame, this, lixteen::wb::SettingsCenterScope::Common, aPage);
}

wxString LIXTEEN_WORKBENCH_HOST::computeTabLabel(KIWAY_PLAYER* aPlayer, FRAME_T aFrameType) const
{
    const auto kind = (aFrameType == FRAME_SCH)
                          ? lixteen::workbench::DocumentKind::Schematic
                          : (aFrameType == FRAME_PCB_EDITOR
                                 ? lixteen::workbench::DocumentKind::Pcb
                                 : lixteen::workbench::DocumentKind::Welcome);

    std::string filename;
    bool modified = false;

    if (aPlayer)
    {
        const wxFileName fn(aPlayer->GetActiveViewFileName());
        if (fn.IsOk() && !fn.GetFullName().IsEmpty())
        {
            filename = SafeUtf8(fn.GetFullName());
        }
        else if (m_managerFrame && m_managerFrame->IsProjectActive())
        {
            const wxFileName fallbackFn(
                aFrameType == FRAME_SCH ? m_managerFrame->SchFileName()
                                        : m_managerFrame->PcbFileName());
            filename = SafeUtf8(fallbackFn.GetFullName());
        }

        modified = aPlayer->IsContentModified() || aPlayer->GetTitle().StartsWith(wxS("*"));
    }

    return wxString::FromUTF8(lixteen::workbench::FormatDocumentTabTitle(kind, filename, modified));
}

int LIXTEEN_WORKBENCH_HOST::findTabIndex(wxWindow* aPage) const
{
    if (!m_notebook || !aPage)
    {
        return wxNOT_FOUND;
    }

    for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
    {
        if (m_notebook->GetPage(i) == aPage)
        {
            return static_cast<int>(i);
        }
    }

    return wxNOT_FOUND;
}

void LIXTEEN_WORKBENCH_HOST::SyncWorkbenchTitle()
{
    if (!m_managerFrame)
    {
        return;
    }

    std::string projectName = ActiveProjectDisplayName();
    if (projectName.empty() && m_managerFrame->IsProjectActive())
    {
        const wxFileName projFn(m_managerFrame->GetProjectFileName());
        if (projFn.IsOk() && !projFn.GetName().IsEmpty())
        {
            projectName = SafeUtf8(projFn.GetName());
        }
    }
    if (!projectName.empty() && m_workspaceProjects.size() >= 2 && m_activeWorkspaceIdx >= 0)
    {
        projectName = "[项目 " + std::to_string(m_activeWorkspaceIdx + 1) + "/" +
                      std::to_string(m_workspaceProjects.size()) + "] " + projectName;
    }

    std::string activeDocLabel;
    if (m_notebook && m_notebook->GetSelection() != wxNOT_FOUND)
    {
        const int sel = m_notebook->GetSelection();
        if (dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(static_cast<size_t>(sel))))
        {
            activeDocLabel = SafeUtf8(m_notebook->GetPageText(static_cast<size_t>(sel)));
        }
    }

    const std::string formattedTitle =
        lixteen::workbench::FormatWorkbenchTitle(projectName, activeDocLabel);
    if (formattedTitle != m_lastWorkbenchTitle)
    {
        m_lastWorkbenchTitle = formattedTitle;
        m_managerFrame->SetTitle(wxString::FromUTF8(formattedTitle));
    }
    SyncToolbarChromeState();
    if (!m_inTabSwitch)
    {
        m_welcomeStateDirty = true;
        if (ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
        {
            flushWelcomeThemeAndStateIfNeeded();
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::SyncToolbarChromeState()
{
    if (m_checkInspectorPane)
    {
        using Ctx = lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE::EditorCheckContext;
        const auto kind = ActiveDocumentKind();
        const Ctx  ctx  = (kind == lixteen::workbench::DocumentKind::Schematic)
                              ? Ctx::SchematicErc
                              : (kind == lixteen::workbench::DocumentKind::Pcb ? Ctx::PcbDrc
                                                                               : Ctx::All);
        if (m_checkInspectorPane->CurrentCheckContext() != ctx)
        {
            m_checkInspectorPane->SetEditorCheckContext(ctx);
            if (m_messagesPane)
            {
                m_messagesPane->RefreshFromBoard();
            }
        }
        if (m_managerFrame && m_managerFrame->GetLeftDockHost())
        {
            const auto sc = m_checkInspectorPane->ScopedCounts();
            m_managerFrame->GetLeftDockHost()->SetCheckBadge(sc.errors, sc.warnings + sc.unconnected);
            m_managerFrame->SyncLeftDockCaption();
        }
    }
    if (m_toolbar)
    {
        m_toolbar->SyncChromeState();
    }
    RefreshEditorBottomStrips(ActiveDocumentKind() == lixteen::workbench::DocumentKind::Pcb);
}

void LIXTEEN_WORKBENCH_HOST::SyncAllPlayerTitles()
{
    if (!m_managerFrame || m_collectingPlayerTitles || m_appClosing)
        return;

    // Both players feed the same toolbar, tree and layer strip. Synchronize
    // shared views once after all tab labels and dirty flags have been read.
    {
        struct Guard
        {
            bool& flag;
            explicit Guard(bool& value) : flag(value) { flag = true; }
            ~Guard() { flag = false; }
        } guard(m_collectingPlayerTitles);
        for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
            if (KIWAY_PLAYER* player = LoadedPlayer(ft))
                UpdatePlayerTitle(player, ft, player->GetTitle());
    }
    SyncWorkbenchTitle();
    refreshLinkBarChrome();
}

bool LIXTEEN_WORKBENCH_HOST::IsAgentPaneShown() const
{
    return IsWorkbenchPaneShown("LixteenAgentPane");
}

void LIXTEEN_WORKBENCH_HOST::SetAgentPaneShown(bool aShow)
{
    if (aShow && m_agentPane)
    {
        lixteen::wb::SyncWindowSubtreeExplorerTheme(m_agentPane, IsDarkWorkbenchTheme());
        m_agentPane->RefreshPaneState();
    }
    SetWorkbenchPaneShown("LixteenAgentPane", aShow);
}

bool LIXTEEN_WORKBENCH_HOST::IsLocalHistoryPaneShown() const
{
    return IsWorkbenchPaneShown("LocalHistory");
}

void LIXTEEN_WORKBENCH_HOST::SetLocalHistoryPaneShown(bool aShow)
{
    SetWorkbenchPaneShown("LocalHistory", aShow);
}

bool LIXTEEN_WORKBENCH_HOST::IsProjectTreeShown() const
{
    return m_managerFrame && m_managerFrame->ProjectTreePaneShown();
}

void LIXTEEN_WORKBENCH_HOST::ToggleProjectTreePane()
{
    if (m_managerFrame)
    {
        m_managerFrame->ToggleProjectTreePane();
    }
}

bool LIXTEEN_WORKBENCH_HOST::IsMessagesPaneShown() const
{
    return IsWorkbenchPaneShown("LixteenMessagesPane");
}

void LIXTEEN_WORKBENCH_HOST::SetMessagesPaneShown(bool aShow)
{
    if (aShow && m_messagesPane)
    {
        lixteen::wb::SyncWindowSubtreeExplorerTheme(m_messagesPane, IsDarkWorkbenchTheme());
        m_messagesPane->ApplyTheme(IsDarkWorkbenchTheme());
        m_messagesPane->RefreshFromBoard();
    }
    SetWorkbenchPaneShown("LixteenMessagesPane", aShow);
}

void LIXTEEN_WORKBENCH_HOST::ToggleMessagesPane()
{
    SetMessagesPaneShown(!IsMessagesPaneShown());
}

bool LIXTEEN_WORKBENCH_HOST::IsActivePropertiesPaneShown() const
{
    KIWAY_PLAYER* pl = ActivePlayer();
    if (!pl)
    {
        return false;
    }
    const std::string key =
        (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:Properties" : "sch:Properties";
    return IsWorkbenchPaneShown(key);
}

void LIXTEEN_WORKBENCH_HOST::ToggleActivePropertiesPane()
{
    KIWAY_PLAYER* pl = ActivePlayer();
    if (!pl && m_managerFrame && m_managerFrame->IsProjectActive())
    {
        if (SwitchToOrOpenPlayer(FRAME_SCH))
        {
            pl = ActivePlayer();
        }
    }
    if (!pl)
    {
        return;
    }

    const std::string propKey =
        (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:Properties" : "sch:Properties";
    if (auto* host = EnsurePropLibDockHost(pl))
    {
        const bool shownNow = IsWorkbenchPaneShown(propKey);
        if (!shownNow)
        {
            host->SetActiveTab(lixteen::wb::PropLibDockTab::Properties, false);
            if (m_leftHostedExtras.count(propKey) == 0)
            {
                wxAuiPaneInfo& propPane = pl->GetAuiManager().GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
                if (propPane.IsOk())
                {
                    propPane.Caption(wxString::FromUTF8("属性 · 元件库"));
                }
            }
            m_playerCustomLayoutChecked.insert(pl);
            SetWorkbenchPaneShown(propKey, true);
        }
        else if (host->ActiveTab() != lixteen::wb::PropLibDockTab::Properties)
        {
            host->SetActiveTab(lixteen::wb::PropLibDockTab::Properties, false);
            if (m_leftHostedExtras.count(propKey) == 0)
            {
                wxAuiPaneInfo& propPane = pl->GetAuiManager().GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
                if (propPane.IsOk())
                {
                    propPane.Caption(wxString::FromUTF8("属性 · 元件库"));
                    pl->GetAuiManager().Update();
                }
            }
            m_playerCustomLayoutChecked.insert(pl);
        }
        else
        {
            SetWorkbenchPaneShown(propKey, false);
        }
        syncEmbeddedPlayerChrome(pl);
        SyncToolbarChromeState();
        return;
    }

    RunActiveEditorAction("common.Control.showProperties");
    syncEmbeddedPlayerChrome(pl);
    SyncToolbarChromeState();
}

bool LIXTEEN_WORKBENCH_HOST::IsActiveLayersPaneShown() const
{
    if (!m_managerFrame)
    {
        return false;
    }
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl || ActivePlayer() != pcbPl)
    {
        return false;
    }
    if (m_leftHostedExtras.count("pcb:LayersManager") > 0)
    {
        return m_managerFrame->ProjectTreePaneShown() &&
               m_managerFrame->GetLeftDockHost() &&
               m_managerFrame->GetLeftDockHost()->ActiveExtraTabKey() == "pcb:LayersManager";
    }
    const wxAuiPaneInfo& p = pcbPl->GetAuiManager().GetPane(wxS("LayersManager"));
    return p.IsOk() && p.IsShown();
}

void LIXTEEN_WORKBENCH_HOST::ToggleActiveLayersPane()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return;
    }
    if (!SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
    {
        return;
    }

    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl)
    {
        return;
    }

    const bool inLeftHost = (m_leftHostedExtras.count("pcb:LayersManager") > 0);
    const bool shownNow   = IsActiveLayersPaneShown();

    if (shownNow)
    {
        if (inLeftHost)
        {
            restoreLeftHostedExtraPane("pcb:LayersManager");
        }
        wxAuiPaneInfo& lm = pcbPl->GetAuiManager().GetPane(wxS("LayersManager"));
        if (lm.IsOk() && lm.IsShown())
        {
            lm.Show(false);
            pcbPl->GetAuiManager().Update();
        }
        CaptureCurrentPaneLayoutsToPrefs();
        SaveUiPreferences();
    }
    else
    {
        // Respect explicit user dock preference if previously moved to Right or Floating;
        // otherwise open PCB Layers & Appearance panel on the LEFT side by default
        // (while keeping the bottom PCB layer bar visible independently!).
        const auto prefIt = m_lastNonFloatDock.find("pcb:LayersManager");
        const bool preferRight = (prefIt != m_lastNonFloatDock.end() &&
                                  prefIt->second == LixteenPaneDockTarget::Right);
        if (inLeftHost || !preferRight)
        {
            MovePaneToLeftSingleTab("pcb:LayersManager");
        }
        else
        {
            wxAuiPaneInfo& lm = pcbPl->GetAuiManager().GetPane(wxS("LayersManager"));
            if (lm.IsOk())
            {
                lm.Show(true);
                pcbPl->GetAuiManager().Update();
            }
            CaptureCurrentPaneLayoutsToPrefs();
            SaveUiPreferences();
        }
    }

    if (!m_selectionFilterUserShown)
    {
        wxAuiPaneInfo& sfPane = pcbPl->GetAuiManager().GetPane(wxS("SelectionFilter"));
        if (sfPane.IsOk() && sfPane.IsShown())
        {
            sfPane.Show(false);
            pcbPl->GetAuiManager().Update();
        }
    }
    syncEmbeddedPlayerChrome(pcbPl);
    SyncToolbarChromeState();
}

void LIXTEEN_WORKBENCH_HOST::SetPcbLayersAtBottom(bool aAtBottom)
{
    if (m_uiPrefs.pcb_layers_at_bottom != aAtBottom)
    {
        m_uiPrefs.pcb_layers_at_bottom = aAtBottom;
        SaveUiPreferences();
    }

    if (LIXTEEN_EDITOR_TAB_PANEL* pcbTab = FindTabByFrameType(FRAME_PCB_EDITOR))
    {
        pcbTab->SyncPlayerBounds(true);
        if (aAtBottom && pcbTab->GetBottomStrip())
        {
            pcbTab->GetBottomStrip()->RefreshContent(true);
        }
    }

    SyncToolbarChromeState();
}

void LIXTEEN_WORKBENCH_HOST::TogglePcbLayersAtBottom()
{
    SetPcbLayersAtBottom(!m_uiPrefs.pcb_layers_at_bottom);
}

void LIXTEEN_WORKBENCH_HOST::RefreshEditorBottomStrips(bool aRefreshPcbLayers)
{
    if (LIXTEEN_EDITOR_TAB_PANEL* schTab = FindTabByFrameType(FRAME_SCH))
    {
        if (auto* strip = schTab->GetBottomStrip(); strip && strip->IsShownOnScreen())
            strip->RefreshContent(false);
    }
    if (aRefreshPcbLayers)
    {
        if (LIXTEEN_EDITOR_TAB_PANEL* pcbTab = FindTabByFrameType(FRAME_PCB_EDITOR))
        {
            if (auto* strip = pcbTab->GetBottomStrip(); strip && strip->IsShownOnScreen())
                strip->RefreshContent(false);
        }
    }
}

bool LIXTEEN_WORKBENCH_HOST::QueryPcbLayerStripJson(nlohmann::json& aOutState) const
{
    aOutState = nlohmann::json::object();
    if (!m_managerFrame)
        return false;
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl || !pcbPl->HasLoadedProjectDocument())
        return false;
    std::string payload = "LIXTEEN_GET_LAYER_STRIP";
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json parsed = nlohmann::json::parse(payload, nullptr, false);
    if (!parsed.is_object() || !parsed.value("ok", false))
        return false;
    aOutState = parsed;
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SetPcbActiveLayerById(int aLayerId, nlohmann::json* aOutState)
{
    if (!m_managerFrame)
        return false;
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl || !pcbPl->HasLoadedProjectDocument())
        return false;
    std::string payload = "LIXTEEN_SET_ACTIVE_LAYER:" + std::to_string(aLayerId);
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json parsed = nlohmann::json::parse(payload, nullptr, false);
    const bool ok = parsed.is_object() && parsed.value("ok", false);
    if (ok && aOutState)
        *aOutState = parsed;
    return ok && parsed.value("active_layer_id", -1) == aLayerId;
}

bool LIXTEEN_WORKBENCH_HOST::TogglePcbLayerVisibleById(int aLayerId, nlohmann::json* aOutState)
{
    if (!m_managerFrame)
        return false;
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl || !pcbPl->HasLoadedProjectDocument())
        return false;
    std::string payload = "LIXTEEN_TOGGLE_LAYER_VISIBLE:" + std::to_string(aLayerId);
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json parsed = nlohmann::json::parse(payload, nullptr, false);
    const bool ok = parsed.is_object() && parsed.value("ok", false);
    if (ok && aOutState)
        *aOutState = parsed;
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::ApplyPcbLayerStripPreset(const std::string& aPreset, nlohmann::json* aOutState)
{
    if (!m_managerFrame)
        return false;
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl || !pcbPl->HasLoadedProjectDocument())
        return false;
    std::string payload = "LIXTEEN_LAYER_PRESET:" + aPreset;
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json parsed = nlohmann::json::parse(payload, nullptr, false);
    const bool ok = parsed.is_object() && parsed.value("ok", false);
    if (ok && aOutState)
        *aOutState = parsed;
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::IsActiveSelectionFilterShown() const
{
    KIWAY_PLAYER* pl = ActivePlayer();
    if (!pl)
    {
        return false;
    }
    const std::string sfKey =
        (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:SelectionFilter" : "sch:SelectionFilter";
    return IsWorkbenchPaneShown(sfKey);
}

void LIXTEEN_WORKBENCH_HOST::ToggleActiveSelectionFilter()
{
    KIWAY_PLAYER* pl = ActivePlayer();
    if (!pl && m_managerFrame && m_managerFrame->IsProjectActive())
    {
        if (SwitchToOrOpenPlayer(FRAME_SCH))
        {
            pl = ActivePlayer();
        }
    }
    if (!pl)
    {
        return;
    }

    const std::string sfKey =
        (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:SelectionFilter" : "sch:SelectionFilter";
    const bool nextShow        = !IsWorkbenchPaneShown(sfKey);
    m_selectionFilterUserShown = nextShow;
    SetWorkbenchPaneShown(sfKey, nextShow);
    if (nextShow)
    {
        flushPlayerThemeIfNeeded(pl);
    }
    if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(pl->GetFrameType()))
    {
        if (tab->GetToolDock())
        {
            tab->GetToolDock()->SyncState();
        }
    }
    SyncToolbarChromeState();
}
