#include "kicad_wb/lixteen_dynamic_command_bridge.h"

#include "kicad_wb/lixteen_workbench_host.h"
#include "lixteen/workbench/hotkey_keymap.h"

#include <kicad_id.h>
#include <wx/event.h>
#include <wx/menu.h>
#include <wx/string.h>

namespace lixteen::wb
{
namespace
{

int ActiveDocKindIndex(LIXTEEN_WORKBENCH_HOST* aHost)
{
    if (!aHost)
    {
        return 0;
    }
    const auto kind = aHost->ActiveDocumentKind();
    if (kind == lixteen::workbench::DocumentKind::Schematic)
    {
        return 1;
    }
    if (kind == lixteen::workbench::DocumentKind::Pcb)
    {
        return 2;
    }
    return 0;
}

}  // namespace

std::string ResolveDynamicCommandShortcut(const lixteen::contracts::CommandSpec& aSpec,
                                          LIXTEEN_WORKBENCH_HOST*                aHost)
{
    if (aHost && !aSpec.hotkey_id.empty())
    {
        std::string sc = aHost->GetEffectiveShortcut(aSpec.hotkey_id);
        if (!sc.empty())
        {
            return sc;
        }
    }
    if (aHost && !aSpec.allegro_shortcut.empty() &&
        aHost->GetUiPreferences().hotkey_profile == "allegro")
    {
        return aSpec.allegro_shortcut;
    }
    return aSpec.default_shortcut;
}

void BindDefaultDynamicCommandSlots()
{
    lixteen::contracts::GlobalCommandRegistry().BindDynamicSlotRange(
        ID_LIXTEEN_DYNAMIC_FIRST, ID_LIXTEEN_DYNAMIC_LAST);
}

size_t AppendDynamicCommandsToWxMenu(wxMenu*                              aMenu,
                                     std::string_view                     aMenuGroup,
                                     int                                  aDocKindIndex,
                                     LIXTEEN_WORKBENCH_HOST*              aHost,
                                     lixteen::contracts::CommandRegistry& aRegistry)
{
    if (!aMenu)
    {
        return 0;
    }

    const auto entries = aRegistry.ListForMenu(aMenuGroup, aDocKindIndex);
    if (entries.empty())
    {
        return 0;
    }

    size_t added = 0;
    for (const auto& entry : entries)
    {
        if (entry.dynamic_slot < 0)
        {
            continue;
        }

        if ((added == 0 && aMenu->GetMenuItemCount() > 0) || entry.spec.separator_before)
        {
            aMenu->AppendSeparator();
        }

        std::string       labelUtf8 = entry.spec.label;
        const std::string shortcut  = ResolveDynamicCommandShortcut(entry.spec, aHost);
        if (!shortcut.empty())
        {
            if (lixteen::workbench::IsSafeMenuAcceleratorShortcut(shortcut))
            {
                labelUtf8 += "\t" + shortcut;
            }
            else
            {
                labelUtf8 += " (" + shortcut + ")";
            }
        }

        const wxString wxLabel = wxString::FromUTF8(labelUtf8);
        const wxString wxTip   = wxString::FromUTF8(entry.spec.tooltip);

        switch (entry.spec.kind)
        {
        case lixteen::contracts::CommandKind::Check:
            aMenu->AppendCheckItem(entry.dynamic_slot, wxLabel, wxTip);
            break;
        case lixteen::contracts::CommandKind::Radio:
            aMenu->AppendRadioItem(entry.dynamic_slot, wxLabel, wxTip);
            break;
        case lixteen::contracts::CommandKind::Action:
        default:
            aMenu->Append(entry.dynamic_slot, wxLabel, wxTip);
            break;
        }
        ++added;
    }
    return added;
}

bool DispatchDynamicCommandById(std::string_view                     aCommandId,
                                LIXTEEN_WORKBENCH_HOST*              aHost,
                                lixteen::contracts::CommandRegistry& aRegistry,
                                lixteen::contracts::EventBus&        aEventBus)
{
    const auto info = aRegistry.FindById(aCommandId);
    if (!info.has_value())
    {
        return false;
    }

    lixteen::contracts::CommandExecutionContext ctx;
    ctx.active_doc_kind = ActiveDocKindIndex(aHost);
    ctx.host_opaque     = aHost;

    if (const auto ui = aRegistry.QueryUiById(info->spec.id, ctx); ui.has_value() && !ui->enabled)
    {
        return false;
    }

    const bool ok = aRegistry.ExecuteById(info->spec.id, ctx);

    lixteen::contracts::CommandExecutedEvent evt;
    evt.command_id = info->spec.id;
    evt.succeeded  = ok;
    (void)aEventBus.Publish(evt);
    return ok;
}

bool DispatchDynamicCommandByHotkeyId(std::string_view                     aHotkeyId,
                                      LIXTEEN_WORKBENCH_HOST*              aHost,
                                      lixteen::contracts::CommandRegistry& aRegistry,
                                      lixteen::contracts::EventBus&        aEventBus)
{
    if (aHotkeyId.empty())
    {
        return false;
    }

    const int  docIdx  = ActiveDocKindIndex(aHost);
    const auto entries = aRegistry.ListForDocument(docIdx);
    for (const auto& entry : entries)
    {
        if (entry.spec.hotkey_id == aHotkeyId)
        {
            return DispatchDynamicCommandById(entry.spec.id, aHost, aRegistry, aEventBus);
        }
    }
    return false;
}

bool DispatchDynamicShortcut(std::string_view                     aPressedShortcut,
                             bool                                 aInTextInput,
                             bool                                 aIncludeEditorScopes,
                             LIXTEEN_WORKBENCH_HOST*              aHost,
                             lixteen::contracts::CommandRegistry& aRegistry,
                             lixteen::contracts::EventBus&        aEventBus)
{
    if (aPressedShortcut.empty())
    {
        return false;
    }

    const int        docIdx  = ActiveDocKindIndex(aHost);
    const auto       entries = aRegistry.ListForDocument(docIdx);
    const bool       safeAcc = lixteen::workbench::IsSafeMenuAcceleratorShortcut(std::string(aPressedShortcut));
    const auto&      builtinHotkeys = lixteen::workbench::BuiltinWorkbenchHotkeys();
    auto             isBuiltinHotkey = [&](std::string_view aHkId) -> bool
    {
        if (aHkId.empty())
        {
            return false;
        }
        for (const auto& def : builtinHotkeys)
        {
            if (def.id == aHkId)
            {
                return true;
            }
        }
        return false;
    };

    // Pass 1: Prefer editor-specific commands (doc_mask != kDocAll) when editor scopes are active.
    // Pass 2: Global commands (doc_mask == kDocAll).
    for (int pass = 0; pass < 2; ++pass)
    {
        if (pass == 0 && !aIncludeEditorScopes)
        {
            continue;
        }
        for (const auto& entry : entries)
        {
            if (isBuiltinHotkey(entry.spec.hotkey_id))
            {
                continue;  // Already evaluated with exact scope rules in BuiltinWorkbenchHotkeys pass.
            }
            const bool isGlobal = (entry.spec.doc_mask == lixteen::contracts::kDocAll);
            if ((pass == 0 && isGlobal) || (pass == 1 && !isGlobal))
            {
                continue;
            }
            if (aInTextInput && !(entry.spec.allow_in_text_input && safeAcc))
            {
                continue;
            }
            const std::string resolved = ResolveDynamicCommandShortcut(entry.spec, aHost);
            if (!resolved.empty() && resolved == aPressedShortcut)
            {
                if (DispatchDynamicCommandById(entry.spec.id, aHost, aRegistry, aEventBus))
                {
                    return true;
                }
            }
        }
    }
    return false;
}

bool DispatchDynamicWxMenuCommand(int                                  aWxCommandId,
                                  LIXTEEN_WORKBENCH_HOST*              aHost,
                                  lixteen::contracts::CommandRegistry& aRegistry,
                                  lixteen::contracts::EventBus&        aEventBus)
{
    const auto info = aRegistry.FindBySlot(aWxCommandId);
    if (!info.has_value())
    {
        return false;
    }

    lixteen::contracts::CommandExecutionContext ctx;
    ctx.active_doc_kind = ActiveDocKindIndex(aHost);
    ctx.host_opaque     = aHost;

    const bool ok = aRegistry.ExecuteBySlot(aWxCommandId, ctx);

    lixteen::contracts::CommandExecutedEvent evt;
    evt.command_id = info->spec.id;
    evt.succeeded  = ok;
    (void)aEventBus.Publish(evt);
    return ok;
}

void UpdateDynamicWxMenuUi(wxUpdateUIEvent&                     aEvent,
                           LIXTEEN_WORKBENCH_HOST*              aHost,
                           lixteen::contracts::CommandRegistry& aRegistry)
{
    const int  slot = aEvent.GetId();
    const auto info = aRegistry.FindBySlot(slot);
    if (!info.has_value())
    {
        aEvent.Enable(false);
        return;
    }

    lixteen::contracts::CommandExecutionContext ctx;
    ctx.active_doc_kind = ActiveDocKindIndex(aHost);
    ctx.host_opaque     = aHost;

    const auto state = aRegistry.QueryUiBySlot(slot, ctx);
    if (!state.has_value())
    {
        aEvent.Enable(false);
        return;
    }

    aEvent.Enable(state->enabled);
    if (info->spec.kind == lixteen::contracts::CommandKind::Check ||
        info->spec.kind == lixteen::contracts::CommandKind::Radio)
    {
        aEvent.Check(state->checked);
    }
}

}  // namespace lixteen::wb

// Host delegation methods live here rather than bloating lixteen_workbench_host.cpp.
lixteen::contracts::CommandRegistry& LIXTEEN_WORKBENCH_HOST::CommandRegistry()
{
    return lixteen::contracts::GlobalCommandRegistry();
}

size_t LIXTEEN_WORKBENCH_HOST::AppendDynamicCommandsToMenu(wxMenu*          aMenu,
                                                           std::string_view aMenuGroup,
                                                           int              aDocKindIndex)
{
    return lixteen::wb::AppendDynamicCommandsToWxMenu(
        aMenu, aMenuGroup, aDocKindIndex, this, lixteen::contracts::GlobalCommandRegistry());
}

bool LIXTEEN_WORKBENCH_HOST::DispatchDynamicCommand(int aWxCommandId)
{
    return lixteen::wb::DispatchDynamicWxMenuCommand(
        aWxCommandId, this, lixteen::contracts::GlobalCommandRegistry(), m_eventBus);
}

void LIXTEEN_WORKBENCH_HOST::UpdateDynamicCommandUi(wxUpdateUIEvent& aEvent)
{
    lixteen::wb::UpdateDynamicWxMenuUi(aEvent, this, lixteen::contracts::GlobalCommandRegistry());
}
