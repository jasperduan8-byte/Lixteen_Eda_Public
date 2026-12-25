// Lixteen EDA Workbench Host — Builtin Workbench Commands (CommandRegistry) & Custom Hotkeys domain.
#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_help_center_dialog.h"
#include <lixteen/contracts/cross_probe_contract.h>
#include <font/font.h>

using namespace lixteen::wb::host_detail;

void LIXTEEN_WORKBENCH_HOST::registerBuiltinWorkbenchCommands()
{
    // Initialize decoupled PCB silkscreen default font from persisted user preference on startup
    {
        std::error_code ec;
        const std::filesystem::path silkPrefsPath =
            std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_pcb_silk_font.json";
        std::string configuredSilk = "KiCad Font";
        if (std::filesystem::exists(silkPrefsPath, ec))
        {
            const std::string raw = ReadWholeTextFile(silkPrefsPath);
            const nlohmann::json j = nlohmann::json::parse(raw, nullptr, false);
            if (j.is_object() && j.contains("pcb_silk_font") && j["pcb_silk_font"].is_string())
            {
                configuredSilk = lixteen::workbench::SanitizePcbSilkscreenDefaultFont(
                    j["pcb_silk_font"].get<std::string>());
            }
        }
        KIFONT::FONT::SetPreferredPcbSilkFontName(wxString::FromUTF8(configuredSilk));
    }

    m_builtinCommandRegs.clear();
    auto& reg = CommandRegistry();

    auto addCmd = [&](std::string                                                    aCmdId,
                      std::string                                                    aHotkeyId,
                      uint32_t                                                       aDocMask,
                      std::function<bool(const lixteen::contracts::CommandExecutionContext&)> aExec)
    {
        lixteen::contracts::CommandSpec spec;
        spec.id        = std::move(aCmdId);
        spec.hotkey_id = std::move(aHotkeyId);
        spec.doc_mask  = aDocMask;
        spec.execute   = std::move(aExec);
        m_builtinCommandRegs.push_back(reg.RegisterScoped(std::move(spec)));
    };

    auto raiseMainFrame = [this]()
    {
        if (!m_managerFrame)
        {
            return;
        }
        if (m_managerFrame->IsIconized())
        {
            m_managerFrame->Iconize(false);
        }
        m_managerFrame->Raise();
#ifdef __WXMSW__
        if (HWND mainHwnd = reinterpret_cast<HWND>(m_managerFrame->GetHWND()))
        {
            ::SetForegroundWindow(mainHwnd);
        }
#endif
    };

    using lixteen::contracts::CommandExecutionContext;
    using lixteen::contracts::kDocAll;
    using lixteen::contracts::kDocPcb;
    using lixteen::contracts::kDocSchematic;

    addCmd("builtin.command_palette", "lixteen.command_palette", kDocAll,
           [this](const CommandExecutionContext&) {
               ShowQuickFindDialog(lixteen::wb::QuickFindCategory::All);
               return true;
           });
    addCmd("builtin.quick_find", "lixteen.quick_find", kDocAll,
           [this](const CommandExecutionContext&) {
               ShowQuickFindDialog(lixteen::wb::QuickFindCategory::All);
               return true;
           });
    addCmd("builtin.quick_find_next", "lixteen.quick_find_next", kDocAll,
           [this](const CommandExecutionContext&) {
               if (!StepQuickFindHit(+1))
               {
                   ShowQuickFindDialog(lixteen::wb::QuickFindCategory::All);
               }
               return true;
           });
    addCmd("builtin.quick_find_prev", "lixteen.quick_find_prev", kDocAll,
           [this](const CommandExecutionContext&) {
               if (!StepQuickFindHit(-1))
               {
                   ShowQuickFindDialog(lixteen::wb::QuickFindCategory::All);
               }
               return true;
           });
    addCmd("builtin.cross_probe_shuttle", "lixteen.cross_probe_shuttle", kDocAll,
           [this](const CommandExecutionContext&) { return ShuttleCrossProbeToCounterpart(); });
    addCmd("builtin.switch_sch", "lixteen.switch_sch", kDocAll,
           [this, raiseMainFrame](const CommandExecutionContext&) {
               if (!m_managerFrame || !m_managerFrame->IsProjectActive())
               {
                   return false;
               }
               if (m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
               {
                   std::string suspCmd(lixteen::contracts::kMailSuspend3DIfOverlapping);
                   m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, suspCmd, m_managerFrame);
               }
               const bool ok = SwitchToOrOpenPlayer(FRAME_SCH);
               if (ok)
               {
                   raiseMainFrame();
               }
               return ok;
           });
    addCmd("builtin.switch_pcb", "lixteen.switch_pcb", kDocAll,
           [this, raiseMainFrame](const CommandExecutionContext&) {
               if (!m_managerFrame || !m_managerFrame->IsProjectActive())
               {
                   return false;
               }
               if (m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
               {
                   std::string suspCmd(lixteen::contracts::kMailSuspend3DIfOverlapping);
                   m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, suspCmd, m_managerFrame);
               }
               if (SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
               {
                   raiseMainFrame();
                   return true;
               }
               return false;
           });
    addCmd("builtin.open_3d_viewer", "lixteen.open_3d_viewer", kDocAll,
           [this](const CommandExecutionContext&) {
               if (!m_managerFrame || !m_managerFrame->IsProjectActive())
               {
                   return false;
               }
               return RunEditorAction(FRAME_PCB_EDITOR, "common.Control.show3DViewer", false);
           });
    addCmd("builtin.sync_sch_to_pcb", "lixteen.sync_sch_to_pcb", kDocAll,
           [this](const CommandExecutionContext&) { return OpenInteractiveEcoSyncDialog(true); });
    addCmd("builtin.sync_sch_to_pcb_dialog", "lixteen.sync_sch_to_pcb_dialog", kDocAll,
           [this](const CommandExecutionContext&) { return OpenInteractiveEcoSyncDialog(true); });
    addCmd("builtin.sch.distribute_h", "lixteen.sch.distribute_h", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_SCH, "eeschema.Align.distributeHorizontally", true);
           });
    addCmd("builtin.sch.distribute_v", "lixteen.sch.distribute_v", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_SCH, "eeschema.Align.distributeVertically", true);
           });
    addCmd("builtin.sch.auto_pin_stubs", "lixteen.sch.auto_pin_stubs", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenAutoPinStubs", true);
           });
    addCmd("builtin.sch.custom_pin_stubs", "lixteen.sch.custom_pin_stubs", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenCustomPinStubs", true);
           });
    addCmd("builtin.sch.quick_swap_part", "lixteen.sch.quick_swap_part", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenQuickSwapPart", true);
           });
    addCmd("builtin.pcb.fanout_footprint", "lixteen.pcb.fanout_footprint", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenFanoutFootprint", true);
           });
    addCmd("builtin.pcb.zone_refill_region", "lixteen.pcb.zone_refill_region", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.lixteenZoneRefillRegion", true);
           });
    addCmd("builtin.pcb.zone_clear_region", "lixteen.pcb.zone_clear_region", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.lixteenZoneClearRegion", true);
           });
    addCmd("builtin.pcb.dxf_outline_origin", "lixteen.pcb.dxf_outline_origin", kDocAll,
           [this](const CommandExecutionContext&) {
               return RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin", true);
           });
    addCmd("builtin.pcb.modular_reuse", "lixteen.pcb.modular_reuse", kDocAll,
           [this](const CommandExecutionContext&) {
               OpenModularLayoutDialog(0);
               return true;
           });
    addCmd("builtin.pcb.modular_library", "lixteen.pcb.modular_library", kDocAll,
           [this](const CommandExecutionContext&) {
               OpenModularLayoutDialog(1);
               return true;
           });
    addCmd("builtin.pcb.modular_auto_cluster", "lixteen.pcb.modular_auto_cluster", kDocAll,
           [this](const CommandExecutionContext&) {
               ModularAutoClusterPcbBoard();
               return true;
           });
    addCmd("builtin.run_erc_drc", "lixteen.run_erc_drc", kDocAll,
           [this](const CommandExecutionContext&) {
               const auto kind = ActiveDocumentKind();
               if (kind == lixteen::workbench::DocumentKind::Schematic)
                   OpenInteractiveErcDialog();
               else if (kind == lixteen::workbench::DocumentKind::Pcb)
                   OpenInteractiveDrcDialog();
               else
                   OpenInteractiveDrcDialog();
               return true;
           });
    addCmd("builtin.toggle_check_inspector_pane", "lixteen.toggle_check_inspector_pane", kDocAll,
           [this](const CommandExecutionContext&) {
               ToggleCheckInspectorPane();
               return true;
           });
    addCmd("builtin.ai_design_review", "lixteen.ai_design_review", kDocAll,
           [this](const CommandExecutionContext&) {
               TriggerAiDesignReview();
               return true;
           });
    addCmd("builtin.toggle_ai_pane", "lixteen.toggle_ai_pane", kDocAll,
           [this](const CommandExecutionContext&) {
               ToggleAgentPane();
               return true;
           });
    addCmd("builtin.toggle_global_net_pane", "lixteen.toggle_global_net_pane", kDocAll,
           [this](const CommandExecutionContext&) {
               ToggleGlobalNetPane();
               return true;
           });
    addCmd("builtin.export_fab_package", "lixteen.export_fab_package", kDocAll,
           [this](const CommandExecutionContext&) {
               PromptManufacturingExportDialog();
               return true;
           });
    addCmd("builtin.cycle_next_project", "lixteen.cycle_next_project", kDocAll,
           [this](const CommandExecutionContext&) { return CycleWorkspaceProject(+1); });
    addCmd("builtin.save_active_doc", "lixteen.save_active_doc", kDocAll,
           [this](const CommandExecutionContext&) {
               if (KIWAY_PLAYER* pl = ActivePlayer();
                   pl && pl->HasLoadedProjectDocument() && pl->GetToolManager())
               {
                   const bool saved = pl->GetToolManager()->RunAction("common.Control.save");
                   SyncAllPlayerTitles();
                   return saved;
               }
               return false;
           });
    addCmd("builtin.save_all_docs", "lixteen.save_all_docs", kDocAll,
           [this](const CommandExecutionContext&) {
               SaveAllOpenDocuments();
               return true;
           });
    addCmd("builtin.open_hotkeys_dialog", "lixteen.open_hotkeys_dialog", kDocAll,
           [this](const CommandExecutionContext&) {
               ShowShortcutsDialog();
               return true;
           });
    addCmd("builtin.open_help_center", "lixteen.open_help_center", kDocAll,
           [this](const CommandExecutionContext&) {
               ShowHelpCenterDialog("quickstart");
               return true;
           });
    {
        lixteen::contracts::CommandSpec cloudSpec;
        cloudSpec.id         = "workbench.cloud_account";
        cloudSpec.menu_group = "Settings";
        cloudSpec.label      = "ViaLeap 账号与云同步...";
        cloudSpec.tooltip    = "登录与 Lixteen Browser 共用的云账号，同步工作台设置、全域快捷键与自定义提示词";
        cloudSpec.order      = 5;
        cloudSpec.doc_mask   = kDocAll;
        cloudSpec.execute    = [this](const CommandExecutionContext&) {
            OpenCloudAccountDialog();
            return true;
        };
        m_builtinCommandRegs.push_back(reg.RegisterScoped(std::move(cloudSpec)));
    }
    addCmd("builtin.open_parts_db", "lixteen.open_parts_db", kDocAll,
           [this](const CommandExecutionContext&) {
               const std::string targetTab = lixteen::workbench::ResolveContextualPartsDbTab(
                   ActiveDocumentKind() == lixteen::workbench::DocumentKind::Pcb);
               OpenPartsDatabaseDialog(targetTab);
               return true;
           });
    addCmd("builtin.open_param_manager", "lixteen.open_param_manager", kDocAll,
           [this](const CommandExecutionContext&) {
               OpenPartsDatabaseDialog("params");
               return true;
           });
    addCmd("builtin.toggle_theme", "lixteen.toggle_theme", kDocAll,
           [this](const CommandExecutionContext&) {
               CycleWorkbenchThemeMode();
               return true;
           });
    addCmd("builtin.toggle_split_view", "lixteen.toggle_split_view", kDocAll,
           [this](const CommandExecutionContext&) {
               ToggleQuickSplitView();
               return true;
           });
    addCmd("builtin.open_engineering_calculator", "lixteen.open_engineering_calculator", kDocAll,
           [this](const CommandExecutionContext&) {
               OpenEngineeringCalculatorDialog("rc_delay");
               return true;
           });
    addCmd("builtin.open_active_setup", "lixteen.open_active_setup", kDocAll,
           [this](const CommandExecutionContext&) {
               const auto kind = ActiveDocumentKind();
               if (kind == lixteen::workbench::DocumentKind::Schematic)
               {
                   return OpenSchematicSetupDialog();
               }
               if (kind == lixteen::workbench::DocumentKind::Pcb)
               {
                   return OpenBoardSetupDialog();
               }
               OpenWorkbenchCommonPreferencesDialog();
               return true;
           });
    addCmd("builtin.sch.ad_rotate", "lixteen.sch.ad_rotate", kDocSchematic,
           [this](const CommandExecutionContext&) {
               if (KIWAY_PLAYER* pl = ActivePlayer();
                   pl && pl->GetFrameType() == FRAME_SCH && pl->GetToolManager())
               {
                   pl->GetToolManager()->RunAction("eeschema.InteractiveEdit.rotateCCW");
                   return true;
               }
               return false;
           });
    addCmd("builtin.pcb.ad_rotate", "lixteen.pcb.ad_rotate", kDocPcb,
           [this](const CommandExecutionContext&) {
               if (KIWAY_PLAYER* pl = ActivePlayer();
                   pl && pl->GetFrameType() == FRAME_PCB_EDITOR && pl->GetToolManager())
               {
                   pl->GetToolManager()->RunAction("pcbnew.InteractiveEdit.rotateCw");
                   return true;
               }
               return false;
           });
    addCmd("builtin.sch.ad_draw_wire", "lixteen.sch.ad_draw_wire", kDocSchematic,
           [this](const CommandExecutionContext&) {
               if (KIWAY_PLAYER* pl = ActivePlayer();
                   pl && pl->GetFrameType() == FRAME_SCH && pl->GetToolManager())
               {
                   DispatchToolbarActionWithoutCursorPrime(
                       pl->GetToolManager(), "eeschema.InteractiveDrawingLineWireBus.drawWires");
                   return true;
               }
               return false;
           });
    addCmd("builtin.pcb.ad_route_track", "lixteen.pcb.ad_route_track", kDocPcb,
           [this](const CommandExecutionContext&) {
               if (KIWAY_PLAYER* pl = ActivePlayer();
                   pl && pl->GetFrameType() == FRAME_PCB_EDITOR && pl->GetToolManager())
               {
                   DispatchToolbarActionWithoutCursorPrime(
                       pl->GetToolManager(), "pcbnew.InteractiveRouter.SingleTrack");
                   return true;
               }
               return false;
           });
}

bool LIXTEEN_WORKBENCH_HOST::dispatchWorkbenchHotkeyById(const std::string& aHotkeyId)
{
    if (!m_managerFrame || aHotkeyId.empty())
    {
        return false;
    }
    return lixteen::wb::DispatchDynamicCommandByHotkeyId(
        aHotkeyId, this, CommandRegistry(), m_eventBus);
}

bool LIXTEEN_WORKBENCH_HOST::handleWorkbenchGlobalShortcuts(wxKeyEvent& aEvent,
                                                            bool aIncludeEditorScopes)
{
    if (!m_managerFrame)
    {
        return false;
    }

    wxWindow* focus = wxWindow::FindFocus();
    if (m_managerFrame->Kiway().GetBlockingDialog() != nullptr)
    {
        return false;
    }

    const bool inTextInput =
        KIUI::IsInputControlFocused(focus) ||
        (m_messagesPane && IsDescendantOf(focus, m_messagesPane)) ||
        (m_agentPane && IsDescendantOf(focus, m_agentPane)) ||
        (m_globalNetPane && IsDescendantOf(focus, m_globalNetPane)) ||
        (m_checkInspectorPane && IsDescendantOf(focus, m_checkInspectorPane));

    if (aEvent.GetModifiers() == wxMOD_CONTROL &&
        (aEvent.GetKeyCode() == ',' || aEvent.GetUnicodeKey() == ','
#ifdef __WXMSW__
         || aEvent.GetRawKeyCode() == 0xBC // VK_OEM_COMMA
#endif
        ))
    {
        OpenWorkbenchCommonPreferencesDialog();
        return true;
    }

    const std::string pressed = KeyEventToCanonicalShortcut(aEvent);
    if (pressed.empty())
    {
        return false;
    }

    using lixteen::workbench::BuiltinWorkbenchHotkeys;
    using lixteen::workbench::HotkeyScope;
    using lixteen::workbench::IsSafeMenuAcceleratorShortcut;

    if (aIncludeEditorScopes)
    {
        HotkeyScope activeScope = HotkeyScope::Global;
        const auto  docKind     = ActiveDocumentKind();
        if (docKind == lixteen::workbench::DocumentKind::Schematic)
        {
            activeScope = HotkeyScope::Schematic;
        }
        else if (docKind == lixteen::workbench::DocumentKind::Pcb)
        {
            activeScope = HotkeyScope::Pcb;
        }

        if (activeScope != HotkeyScope::Global)
        {
            for (const auto& def : BuiltinWorkbenchHotkeys())
            {
                if (def.scope != activeScope)
                {
                    continue;
                }
                if (inTextInput && !(def.allow_in_text_input && IsSafeMenuAcceleratorShortcut(pressed)))
                {
                    continue;
                }
                if (GetEffectiveShortcut(def.id) == pressed && dispatchWorkbenchHotkeyById(def.id))
                {
                    return true;
                }
            }
        }
    }

    for (const auto& def : BuiltinWorkbenchHotkeys())
    {
        if (def.scope != HotkeyScope::Global)
        {
            continue;
        }
        if (inTextInput && !(def.allow_in_text_input && IsSafeMenuAcceleratorShortcut(pressed)))
        {
            continue;
        }
        if (GetEffectiveShortcut(def.id) == pressed && dispatchWorkbenchHotkeyById(def.id))
        {
            return true;
        }
    }

    if (lixteen::wb::DispatchDynamicShortcut(
            pressed, inTextInput, aIncludeEditorScopes, this, CommandRegistry(), m_eventBus))
    {
        return true;
    }

    if (pressed == "Ctrl+F4")
    {
        const auto kind = ActiveDocumentKind();
        if (kind == lixteen::workbench::DocumentKind::Schematic ||
            kind == lixteen::workbench::DocumentKind::Pcb)
        {
            return CloseActiveDocument();
        }
    }

    if (pressed == "Ctrl+Shift+P")
    {
        ShowQuickFindDialog(lixteen::wb::QuickFindCategory::All);
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::HandleWorkbenchKeyEvent(wxKeyEvent& aEvent)
{
    if (!m_managerFrame)
    {
        return false;
    }

    wxWindow* focus = wxWindow::FindFocus();
    if (m_managerFrame->Kiway().GetBlockingDialog() != nullptr)
    {
        return false;
    }

    const bool isHook = (aEvent.GetEventType() == wxEVT_CHAR_HOOK);
    const bool inTextInput =
        KIUI::IsInputControlFocused(focus) ||
        (m_messagesPane && IsDescendantOf(focus, m_messagesPane)) ||
        (m_agentPane && IsDescendantOf(focus, m_agentPane)) ||
        (m_globalNetPane && IsDescendantOf(focus, m_globalNetPane)) ||
        (m_checkInspectorPane && IsDescendantOf(focus, m_checkInspectorPane));

    if (isHook && handleWorkbenchGlobalShortcuts(aEvent, true))
    {
        return true;
    }

    if (inTextInput)
    {
        return false;
    }

    if (KIWAY_PLAYER* player = ActivePlayer())
    {
        if (TOOL_DISPATCHER* dispatcher = player->GetToolDispatcher())
        {
            dispatcher->DispatchWxEvent(aEvent);
            if (!aEvent.GetSkipped())
            {
                return true;
            }
        }
    }

    return false;
}

std::string LIXTEEN_WORKBENCH_HOST::KeyEventToCanonicalShortcut(const wxKeyEvent& aEvent)
{
    int key = aEvent.GetKeyCode();
    if (key == WXK_NONE || key == WXK_CONTROL || key == WXK_SHIFT ||
        key == WXK_ALT || key == WXK_RAW_CONTROL)
    {
        return {};
    }

    const bool ctrl  = aEvent.ControlDown();
    const bool alt   = aEvent.AltDown();
    const bool shift = aEvent.ShiftDown();
    const bool isTab = aEvent.IsKeyInCategory(WXK_CATEGORY_TAB);

    if (!isTab && ctrl && key != WXK_BACK && key != WXK_RETURN &&
        key >= WXK_CONTROL_A && key <= WXK_CONTROL_Z)
    {
        key += 'A' - 1;
    }

    std::string base;
    if (key >= WXK_F1 && key <= WXK_F24)
    {
        base = "F" + std::to_string(key - WXK_F1 + 1);
    }
    else if (key >= WXK_NUMPAD0 && key <= WXK_NUMPAD9)
    {
        base = "Num Pad " + std::to_string(key - WXK_NUMPAD0);
    }
    else if (key >= WXK_NUMPAD_F1 && key <= WXK_NUMPAD_F4)
    {
        base = "Num Pad F" + std::to_string(key - WXK_NUMPAD_F1 + 1);
    }
    else
    {
        switch (key)
        {
        case WXK_SPACE:
            base = "Space";
            break;
        case WXK_ESCAPE:
            base = "Esc";
            break;
        case WXK_DELETE:
            base = "Del";
            break;
        case WXK_BACK:
            base = "Back";
            break;
        case WXK_TAB:
            base = "Tab";
            break;
        case WXK_RETURN:
            base = "Return";
            break;
        case WXK_NUMPAD_ENTER:
            base = "Num Pad Enter";
            break;
        case WXK_INSERT:
            base = "Ins";
            break;
        case WXK_HOME:
            base = "Home";
            break;
        case WXK_END:
            base = "End";
            break;
        case WXK_PAGEUP:
            base = "PgUp";
            break;
        case WXK_PAGEDOWN:
            base = "PgDn";
            break;
        case WXK_UP:
            base = "Up";
            break;
        case WXK_DOWN:
            base = "Down";
            break;
        case WXK_LEFT:
            base = "Left";
            break;
        case WXK_RIGHT:
            base = "Right";
            break;
        case WXK_NUMPAD_ADD:
            base = "Num Pad +";
            break;
        case WXK_NUMPAD_SUBTRACT:
            base = "Num Pad -";
            break;
        case WXK_NUMPAD_MULTIPLY:
            base = "Num Pad *";
            break;
        case WXK_NUMPAD_DIVIDE:
            base = "Num Pad /";
            break;
        case WXK_NUMPAD_SEPARATOR:
            base = "Num Pad .";
            break;
        default:
            if (key >= 'a' && key <= 'z')
            {
                key = key - 'a' + 'A';
            }
            if (key > ' ' && key < 0x7F)
            {
                base = std::string(1, static_cast<char>(key));
            }
            break;
        }
    }

    if (base.empty())
    {
        return {};
    }

    std::string raw;
    if (ctrl)
        raw += "Ctrl+";
    if (alt)
        raw += "Alt+";
    if (shift)
        raw += "Shift+";
    raw += base;
    return lixteen::workbench::NormalizeShortcutString(raw);
}

void LIXTEEN_WORKBENCH_HOST::ShowShortcutsDialog(const std::string& aInitialCategory)
{
    if (!m_managerFrame)
    {
        return;
    }

    lixteen::wb::LIXTEEN_HOTKEYS_DIALOG dlg(m_managerFrame, this, aInitialCategory);
    dlg.ShowModal();
}

void LIXTEEN_WORKBENCH_HOST::loadCustomHotkeysFile()
{
    m_customHotkeys = lixteen::workbench::HotkeyCustomConfig{};
    const std::filesystem::path hkPath =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_hotkeys.json";
    const std::string raw = ReadWholeTextFile(hkPath);
    if (raw.empty())
    {
        return;
    }
    lixteen::workbench::HotkeyCustomConfig parsed;
    if (lixteen::workbench::ParseHotkeyCustomConfigJson(raw, parsed))
    {
        m_customHotkeys = std::move(parsed);
    }
}

bool LIXTEEN_WORKBENCH_HOST::saveCustomHotkeysFile() const
{
    const std::filesystem::path hkPath =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_hotkeys.json";
    const std::string payload = lixteen::workbench::SerializeHotkeyCustomConfigJson(m_customHotkeys);
    WriteWholeTextFile(hkPath, payload);
    std::error_code ec;
    return std::filesystem::exists(hkPath, ec);
}

std::string LIXTEEN_WORKBENCH_HOST::GetEffectiveShortcut(std::string_view aWorkbenchHotkeyId) const
{
    return lixteen::workbench::ResolveWorkbenchHotkey(
        aWorkbenchHotkeyId, m_uiPrefs.hotkey_profile, m_customHotkeys);
}

void LIXTEEN_WORKBENCH_HOST::CollectAllEditableKicadActions(std::vector<TOOL_ACTION*>& aOutActions,
                                                            bool aLoadKifaces) const
{
    aOutActions.clear();
    if (!m_managerFrame)
    {
        return;
    }
    std::unordered_set<std::string> seen;
    auto appendAction = [&](TOOL_ACTION* aAct)
    {
        if (aAct && !aAct->GetName().empty() && seen.insert(aAct->GetName()).second)
        {
            aOutActions.push_back(aAct);
        }
    };

    if (TOOL_MANAGER* tm = m_managerFrame->GetToolManager())
    {
        if (ACTION_MANAGER* am = tm->GetActionManager())
        {
            for (const auto& [name, action] : am->GetActions())
            {
                (void)name;
                appendAction(action);
            }
        }
    }

    for (KIWAY::FACE_T ft : {KIWAY::FACE_SCH, KIWAY::FACE_PCB})
    {
        try
        {
            if (KIFACE* kf = m_managerFrame->Kiway().KiFACE(ft, aLoadKifaces))
            {
                std::vector<TOOL_ACTION*> faceActions;
                kf->GetActions(faceActions);
                for (TOOL_ACTION* act : faceActions)
                {
                    appendAction(act);
                }
            }
        }
        catch (...)
        {
        }
    }
}

std::string LIXTEEN_WORKBENCH_HOST::GetEffectiveKicadActionShortcut(const std::string& aActionName,
                                                                    const std::string& aFallback) const
{
    const auto it = m_customHotkeys.kicad_action_overrides.find(aActionName);
    if (it != m_customHotkeys.kicad_action_overrides.end())
    {
        return lixteen::workbench::NormalizeShortcutString(it->second);
    }

    // O(1) cached action-shortcut table invalidated automatically whenever loaded KIFACEs or
    // active action hotkeys change (eliminates 7..17x repeated full TOOL_ACTION harvests per click!).
    struct ActionKeyCache
    {
        int                                      kifaceMask = -1;
        std::size_t                              overrideN  = static_cast<std::size_t>(-1);
        std::unordered_map<std::string, int>     keyByAction;
        std::chrono::steady_clock::time_point    builtAt{};
    };
    thread_local ActionKeyCache tl_cache;

    int curMask = 1;
    if (m_managerFrame)
    {
        if (m_managerFrame->Kiway().KiFACE(KIWAY::FACE_SCH, false)) curMask |= 2;
        if (m_managerFrame->Kiway().KiFACE(KIWAY::FACE_PCB, false)) curMask |= 4;
    }
    const auto now = std::chrono::steady_clock::now();
    if (tl_cache.kifaceMask != curMask ||
        tl_cache.overrideN != m_customHotkeys.kicad_action_overrides.size() ||
        (now - tl_cache.builtAt) > std::chrono::seconds(2))
    {
        tl_cache.keyByAction.clear();
        std::vector<TOOL_ACTION*> actions;
        CollectAllEditableKicadActions(actions, false);
        tl_cache.keyByAction.reserve(actions.size() + 16);
        for (TOOL_ACTION* act : actions)
        {
            if (act && !act->GetName().empty())
            {
                tl_cache.keyByAction[act->GetName()] = act->GetHotKey();
            }
        }
        tl_cache.kifaceMask = curMask;
        tl_cache.overrideN  = m_customHotkeys.kicad_action_overrides.size();
        tl_cache.builtAt    = now;
    }

    if (auto kit = tl_cache.keyByAction.find(aActionName); kit != tl_cache.keyByAction.end())
    {
        const int kc = kit->second;
        return (kc > 0) ? lixteen::workbench::NormalizeShortcutString(SafeUtf8(KeyNameFromKeyCode(kc)))
                        : std::string();
    }
    return lixteen::workbench::NormalizeShortcutString(aFallback);
}

void LIXTEEN_WORKBENCH_HOST::applyCustomHotkeysToActionList(bool aLoadKifaces,
                                                            bool aPersistUserHotkeys)
{
    std::vector<TOOL_ACTION*> actions;
    CollectAllEditableKicadActions(actions, aLoadKifaces);

    const auto& profilePreset =
        lixteen::workbench::GetProfileKicadActionPreset(m_uiPrefs.hotkey_profile);
    const bool hasAnyOverrides = !m_customHotkeys.kicad_action_overrides.empty() || !profilePreset.empty();

    // Collect primary keycodes claimed per domain so reassigned actions (e.g. gridNext moved
    // off 'N' so 'N' belongs exclusively to Net Label) don't keep a conflicting alt hotkey.
    auto actionDomain = [](const std::string& aName) -> int
    {
        if (aName.rfind("eeschema.", 0) == 0) return 1;
        if (aName.rfind("pcbnew.", 0) == 0)   return 2;
        return 0; // common
    };
    std::set<int> claimedCommonKeys, claimedSchKeys, claimedPcbKeys;
    auto recordClaim = [&](const std::string& aName, int aKc)
    {
        if (aKc <= 0) return;
        const int dom = actionDomain(aName);
        if (dom == 1)      claimedSchKeys.insert(aKc);
        else if (dom == 2) claimedPcbKeys.insert(aKc);
        else               claimedCommonKeys.insert(aKc);
    };
    for (const auto& [actName, keyStr] : profilePreset)
    {
        const auto norm = lixteen::workbench::ResolveEffectiveKicadActionHotkey(
                actName, m_uiPrefs.hotkey_profile, m_customHotkeys);
        if (!norm.empty())
            recordClaim(actName, KeyCodeFromKeyName(wxString::FromUTF8(norm)));
    }
    for (const auto& [actName, keyStr] : m_customHotkeys.kicad_action_overrides)
    {
        const std::string norm = lixteen::workbench::NormalizeShortcutString(keyStr);
        if (!norm.empty())
            recordClaim(actName, KeyCodeFromKeyName(wxString::FromUTF8(norm)));
    }
    // Reserve active workbench global shortcuts (e.g. F4 cross-probe shuttle, Alt+1/2/3 view
    // switching, Ctrl+Shift+L parts/footprints DB, Ctrl+Alt+S/M/A) so default KiCad actions
    // do not collide with or swallow them on embedded canvases.
    for (const auto& wbDef : lixteen::workbench::BuiltinWorkbenchHotkeys())
    {
        if (wbDef.scope != lixteen::workbench::HotkeyScope::Global ||
            wbDef.id == "lixteen.save_active_doc")
        {
            continue;
        }
        const std::string wbKey = GetEffectiveShortcut(wbDef.id);
        if (!wbKey.empty())
        {
            const int kc = KeyCodeFromKeyName(wxString::FromUTF8(wbKey));
            if (kc > 0)
            {
                claimedCommonKeys.insert(kc);
            }
        }
    }
    auto isConflictingAlt = [&](const std::string& aActName, int aPrimaryKc, int aAltKc) -> bool
    {
        if (aAltKc <= 0 || aAltKc == aPrimaryKc) return true;
        const int dom = actionDomain(aActName);
        if (dom == 0)
            return claimedCommonKeys.count(aAltKc) || claimedSchKeys.count(aAltKc) || claimedPcbKeys.count(aAltKc);
        if (dom == 1)
            return claimedSchKeys.count(aAltKc) || claimedCommonKeys.count(aAltKc);
        return claimedPcbKeys.count(aAltKc) || claimedCommonKeys.count(aAltKc);
    };

    for (TOOL_ACTION* action : actions)
    {
        if (!action)
        {
            continue;
        }
        const std::string actName = action->GetName();
        const auto it = m_customHotkeys.kicad_action_overrides.find(actName);
        if (it != m_customHotkeys.kicad_action_overrides.end())
        {
            const std::string norm = lixteen::workbench::NormalizeShortcutString(it->second);
            const int         kc   = norm.empty() ? 0 : KeyCodeFromKeyName(wxString::FromUTF8(norm));
            if (norm.empty() || kc > 0)
            {
                const int altKc = isConflictingAlt(actName, kc, action->GetHotKeyAlt()) ? 0 : action->GetHotKeyAlt();
                action->SetHotKey(kc, altKc);
            }
        }
        else if (const auto pit = profilePreset.find(actName); pit != profilePreset.end())
        {
            const auto norm = lixteen::workbench::ResolveEffectiveKicadActionHotkey(
                    actName, m_uiPrefs.hotkey_profile, m_customHotkeys);
            if (norm.empty())
            {
                action->SetHotKey(0, 0);
                continue;
            }
            const int         kc   = norm.empty() ? 0 : KeyCodeFromKeyName(wxString::FromUTF8(norm));
            if (kc > 0)
            {
                const int defKc = action->GetDefaultHotKey();
                const int altKc = isConflictingAlt(actName, kc, defKc) ? 0 : defKc;
                action->SetHotKey(kc, altKc);
            }
        }
        else
        {
            const int defKc  = aPersistUserHotkeys ? action->GetDefaultHotKey() : action->GetHotKey();
            const int defAlt = aPersistUserHotkeys ? action->GetDefaultHotKeyAlt() : action->GetHotKeyAlt();
            const int pkc    = isConflictingAlt(actName, 0, defKc) ? 0 : defKc;
            const int akc    = isConflictingAlt(actName, pkc, defAlt) ? 0 : defAlt;
            if (aPersistUserHotkeys || pkc != defKc || akc != defAlt)
            {
                action->SetHotKey(pkc, akc);
            }
        }
    }

    if (aPersistUserHotkeys)
    {
        if (!hasAnyOverrides)
        {
            std::error_code ec;
            const std::filesystem::path userHk =
                std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "user.hotkeys";
            std::filesystem::remove(userHk, ec);
        }
        else if (!actions.empty())
        {
            WriteHotKeyConfig(actions);
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::SyncCustomHotkeysEverywhere(bool aRebuildMenubar)
{
    saveCustomHotkeysFile();
    applyCustomHotkeysToActionList(false, true);

    if (m_managerFrame)
    {
        m_managerFrame->Kiway().CommonSettingsChanged(HOTKEYS_CHANGED);
        if (aRebuildMenubar)
        {
            m_managerFrame->ReCreateMenuBar();
        }
    }

    if (m_toolbar)
    {
        m_toolbar->InvalidateDynamicTooltips();
    }
    SyncToolbarChromeState();
    refreshLinkBarChrome();
    if (m_notebook)
    {
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i)
        {
            if (auto* tab = dynamic_cast<LIXTEEN_EDITOR_TAB_PANEL*>(m_notebook->GetPage(i)))
            {
                if (tab->GetToolDock())
                {
                    tab->GetToolDock()->SyncState();
                }
            }
        }
    }
    lixteen::wb::RefreshOpenHelpCenterShortcuts();
    ScheduleDebouncedCloudPush("hotkeys");
}

bool LIXTEEN_WORKBENCH_HOST::SetWorkbenchCustomHotkey(const std::string& aId,
                                                      const std::string& aCanonicalKey,
                                                      bool aSyncNow)
{
    if (!lixteen::workbench::FindWorkbenchHotkeyDef(aId))
    {
        return false;
    }
    const std::string norm = aCanonicalKey.empty()
                                 ? std::string()
                                 : lixteen::workbench::NormalizeShortcutString(aCanonicalKey);
    if (!norm.empty() && lixteen::workbench::IsReservedSystemShortcut(norm))
    {
        return false;
    }

    const std::string defKey =
        lixteen::workbench::GetDefaultWorkbenchHotkey(aId, m_uiPrefs.hotkey_profile);
    if (norm == defKey)
    {
        m_customHotkeys.workbench_overrides.erase(aId);
    }
    else
    {
        m_customHotkeys.workbench_overrides[aId] = norm;
    }

    if (aSyncNow)
    {
        SyncCustomHotkeysEverywhere(true);
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SetKicadActionCustomHotkey(const std::string& aActionName,
                                                        const std::string& aCanonicalKey,
                                                        bool aSyncNow)
{
    if (aActionName.empty())
    {
        return false;
    }
    const std::string norm = aCanonicalKey.empty()
                                 ? std::string()
                                 : lixteen::workbench::NormalizeShortcutString(aCanonicalKey);
    if (!norm.empty() && lixteen::workbench::IsReservedSystemShortcut(norm))
    {
        return false;
    }
    const int kc = norm.empty() ? 0 : KeyCodeFromKeyName(wxString::FromUTF8(norm));
    if (!norm.empty() && kc <= 0)
    {
        return false;
    }

    std::vector<TOOL_ACTION*> actions;
    CollectAllEditableKicadActions(actions, false);
    TOOL_ACTION* targetAct = nullptr;
    for (TOOL_ACTION* act : actions)
    {
        if (act && act->GetName() == aActionName)
        {
            targetAct = act;
            break;
        }
    }

    std::string rawUpDef;
    if (targetAct && targetAct->GetDefaultHotKey() > 0)
    {
        rawUpDef = lixteen::workbench::NormalizeShortcutString(
            SafeUtf8(KeyNameFromKeyCode(targetAct->GetDefaultHotKey())));
    }
    const std::string defKey = lixteen::workbench::ResolveProfileDefaultKicadActionHotkey(
        aActionName, m_uiPrefs.hotkey_profile, rawUpDef);

    if (norm == defKey)
    {
        m_customHotkeys.kicad_action_overrides.erase(aActionName);
        if (targetAct)
        {
            const int defKc = defKey.empty() ? 0 : KeyCodeFromKeyName(wxString::FromUTF8(defKey));
            targetAct->SetHotKey(defKc, 0);
        }
    }
    else
    {
        m_customHotkeys.kicad_action_overrides[aActionName] = norm;
        if (targetAct)
        {
            targetAct->SetHotKey(kc, targetAct->GetHotKeyAlt());
        }
    }

    if (aSyncNow)
    {
        SyncCustomHotkeysEverywhere(true);
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ExportCustomHotkeysToFile(const std::filesystem::path& aPath) const
{
    if (aPath.empty())
    {
        return false;
    }
    const std::string payload = lixteen::workbench::SerializeHotkeyCustomConfigJson(m_customHotkeys);
    WriteWholeTextFile(aPath, payload);
    std::error_code ec;
    return std::filesystem::exists(aPath, ec);
}

bool LIXTEEN_WORKBENCH_HOST::ImportCustomHotkeysFromFile(const std::filesystem::path& aPath)
{
    const std::string raw = ReadWholeTextFile(aPath);
    if (raw.empty())
    {
        return false;
    }
    lixteen::workbench::HotkeyCustomConfig parsed;
    if (!lixteen::workbench::ParseHotkeyCustomConfigJson(raw, parsed))
    {
        return false;
    }
    // Reset actions first so removed overrides return cleanly to defaults
    ResetAllCustomHotkeys(false);
    m_customHotkeys = std::move(parsed);
    SyncCustomHotkeysEverywhere(true);
    return true;
}

void LIXTEEN_WORKBENCH_HOST::ResetAllCustomHotkeys(bool aSyncNow)
{
    m_customHotkeys.workbench_overrides.clear();
    m_customHotkeys.kicad_action_overrides.clear();

    std::vector<TOOL_ACTION*> actions;
    CollectAllEditableKicadActions(actions, false);
    for (TOOL_ACTION* act : actions)
    {
        if (act)
        {
            act->SetHotKey(act->GetDefaultHotKey(), act->GetDefaultHotKeyAlt());
        }
    }

    applyCustomHotkeysToActionList(false, aSyncNow);

    if (aSyncNow)
    {
        SyncCustomHotkeysEverywhere(true);
    }
}
