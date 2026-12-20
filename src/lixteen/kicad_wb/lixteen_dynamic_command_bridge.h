#pragma once

// Thin wxWidgets adapter bridging pure C++20 contracts::CommandRegistry and contracts::EventBus
// to KiCad's KICAD_MANAGER_FRAME dynamic menu slot pool (ID_LIXTEEN_DYNAMIC_FIRST..LAST).

#include <lixteen/contracts/command_registry.h>
#include <lixteen/contracts/event_bus.h>

#include <string_view>

class LIXTEEN_WORKBENCH_HOST;
class wxMenu;
class wxUpdateUIEvent;

namespace lixteen::wb
{

// Binds the process-wide CommandRegistry to KiCad's ID_LIXTEEN_DYNAMIC_FIRST..LAST slot pool.
void BindDefaultDynamicCommandSlots();

// Appends all commands registered under aMenuGroup (matching aDocKindIndex: 0=Welcome, 1=Sch, 2=PCB)
// to aMenu with live effective shortcut formatting. Returns number of items appended.
size_t AppendDynamicCommandsToWxMenu(wxMenu*                              aMenu,
                                     std::string_view                     aMenuGroup,
                                     int                                  aDocKindIndex,
                                     LIXTEEN_WORKBENCH_HOST*              aHost,
                                     lixteen::contracts::CommandRegistry& aRegistry);

// Resolves the live effective display/dispatch shortcut for a CommandSpec (user override -> profile -> default).
std::string ResolveDynamicCommandShortcut(const lixteen::contracts::CommandSpec& aSpec,
                                          LIXTEEN_WORKBENCH_HOST*                aHost);

// Dispatches a registered command by canonical string ID and publishes CommandExecutedEvent.
bool DispatchDynamicCommandById(std::string_view                     aCommandId,
                                LIXTEEN_WORKBENCH_HOST*              aHost,
                                lixteen::contracts::CommandRegistry& aRegistry,
                                lixteen::contracts::EventBus&        aEventBus);

// Dispatches a registered command matching aHotkeyId (checking doc_mask & query_ui) and publishes CommandExecutedEvent.
bool DispatchDynamicCommandByHotkeyId(std::string_view                     aHotkeyId,
                                      LIXTEEN_WORKBENCH_HOST*              aHost,
                                      lixteen::contracts::CommandRegistry& aRegistry,
                                      lixteen::contracts::EventBus&        aEventBus);

// Dispatches a pressed canonical shortcut (e.g. "Ctrl+Shift+M") against CommandRegistry entries.
bool DispatchDynamicShortcut(std::string_view                     aPressedShortcut,
                             bool                                 aInTextInput,
                             bool                                 aIncludeEditorScopes,
                             LIXTEEN_WORKBENCH_HOST*              aHost,
                             lixteen::contracts::CommandRegistry& aRegistry,
                             lixteen::contracts::EventBus&        aEventBus);

// Dispatches a dynamic wxWidgets menu command ID through CommandRegistry and publishes
// CommandExecutedEvent on aEventBus.
bool DispatchDynamicWxMenuCommand(int                                  aWxCommandId,
                                  LIXTEEN_WORKBENCH_HOST*              aHost,
                                  lixteen::contracts::CommandRegistry& aRegistry,
                                  lixteen::contracts::EventBus&        aEventBus);

// Synchronizes wxUpdateUIEvent (Enable / Check) for a dynamic menu slot from CommandRegistry.
void UpdateDynamicWxMenuUi(wxUpdateUIEvent&                     aEvent,
                           LIXTEEN_WORKBENCH_HOST*              aHost,
                           lixteen::contracts::CommandRegistry& aRegistry);

}  // namespace lixteen::wb
