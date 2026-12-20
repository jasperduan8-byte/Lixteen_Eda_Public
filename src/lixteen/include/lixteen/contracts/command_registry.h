#pragma once

// Pure C++20 data-driven Command Registry contract for Lixteen EDA.
// Zero wxWidgets dependency: compiles in both Standalone Core and Full KiCad builds.
// Modules register string-keyed commands into their own translation units without
// colliding on central enum/switch/menubar files.

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lixteen::contracts
{

enum class CommandKind
{
    Action = 0,
    Check  = 1,
    Radio  = 2,
};

enum CommandDocMask : uint32_t
{
    kDocWelcome   = 1u << 0,
    kDocSchematic = 1u << 1,
    kDocPcb       = 1u << 2,
    kDocAll       = kDocWelcome | kDocSchematic | kDocPcb,
};

inline constexpr uint32_t DocMaskFromKindIndex(int aDocKindIndex) noexcept
{
    if (aDocKindIndex == 1)
    {
        return kDocSchematic;
    }
    if (aDocKindIndex == 2)
    {
        return kDocPcb;
    }
    return kDocWelcome;
}

// Parameter object passed to command execution and UI state callbacks.
// Only append new fields with safe defaults to preserve cross-task source compatibility.
struct CommandExecutionContext
{
    int   active_doc_kind = 0;  // 0=Welcome, 1=Schematic, 2=PCB
    void* host_opaque     = nullptr;
};

struct CommandUiState
{
    bool enabled = true;
    bool checked = false;
};

// Parameter object describing a registered workbench command.
// Only append fields with safe defaults.
struct CommandSpec
{
    std::string id;                   // Canonical unique ID, e.g. "cross_probe.shuttle"
    std::string menu_group;           // "File" | "Edit" | "View" | "Design" | "Settings" | "Tools" | "Help" | ""
    std::string label;                // UTF-8 menu / palette label
    std::string tooltip;              // UTF-8 status bar / tooltip text
    std::string hotkey_id;            // Optional BuiltinWorkbenchHotkeys ID for live shortcut display
    std::string default_shortcut;     // Optional fallback display shortcut (e.g. "F4")
    std::string allegro_shortcut;     // Optional Allegro-profile display shortcut
    int         order               = 100;
    uint32_t    doc_mask            = kDocAll;
    CommandKind kind                = CommandKind::Action;
    bool        separator_before    = false;
    std::string keywords;             // Optional Command Palette search keywords (UTF-8)
    bool        allow_in_text_input = false;  // Allow safe global shortcut dispatch while typing

    std::function<bool(const CommandExecutionContext&)>           execute;
    std::function<CommandUiState(const CommandExecutionContext&)> query_ui;
};

struct RegisteredCommandInfo
{
    CommandSpec spec;
    int         dynamic_slot = -1;  // Assigned slot in [slot_first, slot_last], or -1 if unbound
};

class CommandRegistry;

// Move-only RAII guard that automatically unregisters a command when its owning module unloads.
class ScopedCommandRegistration
{
public:
    ScopedCommandRegistration() = default;
    ScopedCommandRegistration(std::weak_ptr<void> aAliveToken,
                              CommandRegistry*    aRegistry,
                              std::string         aCommandId);
    ~ScopedCommandRegistration();

    ScopedCommandRegistration(const ScopedCommandRegistration&) = delete;
    ScopedCommandRegistration& operator=(const ScopedCommandRegistration&) = delete;

    ScopedCommandRegistration(ScopedCommandRegistration&& aOther) noexcept;
    ScopedCommandRegistration& operator=(ScopedCommandRegistration&& aOther) noexcept;

    void               Reset();
    bool               IsActive() const noexcept { return !m_id.empty() && m_registry != nullptr; }
    const std::string& Id() const noexcept { return m_id; }

private:
    std::weak_ptr<void> m_alive;
    CommandRegistry*    m_registry = nullptr;
    std::string         m_id;
};

class CommandRegistry
{
public:
    CommandRegistry();
    ~CommandRegistry() = default;

    CommandRegistry(const CommandRegistry&) = delete;
    CommandRegistry& operator=(const CommandRegistry&) = delete;

    // Configures the integer slot pool (e.g. ID_LIXTEEN_DYNAMIC_FIRST..ID_LIXTEEN_DYNAMIC_LAST).
    // Assigns slots to any already-registered commands lacking one.
    void BindDynamicSlotRange(int aFirstSlot, int aLastSlot);

    // Registers or updates a command by spec.id. Returns false only if spec.id is empty or slot pool is exhausted.
    bool Register(CommandSpec aSpec);

    // Registers a command and returns an RAII guard that unregisters it on destruction.
    ScopedCommandRegistration RegisterScoped(CommandSpec aSpec);

    // Removes a registered command by string ID. Returns true if it existed.
    bool Unregister(std::string_view aCommandId);

    void Clear();

    std::optional<RegisteredCommandInfo> FindById(std::string_view aCommandId) const;
    std::optional<RegisteredCommandInfo> FindBySlot(int aDynamicSlot) const;
    std::optional<RegisteredCommandInfo> FindByHotkeyId(std::string_view aHotkeyId) const;

    // Deterministically lists commands for a menu group & document context, ordered by (order, id).
    std::vector<RegisteredCommandInfo> ListForMenu(std::string_view aMenuGroup,
                                                   int              aDocKindIndex = -1) const;

    // Deterministically lists commands visible for a document context (or all when aDocKindIndex < 0).
    std::vector<RegisteredCommandInfo> ListForDocument(int aDocKindIndex) const;

    std::vector<RegisteredCommandInfo> ListAll() const;

    bool ExecuteById(std::string_view aCommandId, const CommandExecutionContext& aCtx = {}) const;
    bool ExecuteBySlot(int aDynamicSlot, const CommandExecutionContext& aCtx = {}) const;
    bool ExecuteByHotkeyId(std::string_view aHotkeyId, const CommandExecutionContext& aCtx = {}) const;

    std::optional<CommandUiState> QueryUiById(std::string_view               aCommandId,
                                              const CommandExecutionContext& aCtx = {}) const;
    std::optional<CommandUiState> QueryUiBySlot(int                            aDynamicSlot,
                                                const CommandExecutionContext& aCtx = {}) const;

    size_t Size() const;
    int    SlotFirst() const;
    int    SlotLast() const;

private:
    int assignSlotLocked(const std::string& aCommandId);

    mutable std::mutex                               m_mutex;
    std::shared_ptr<int>                             m_aliveToken;
    int                                              m_slotFirst = -1;
    int                                              m_slotLast  = -1;
    int                                              m_nextSlot  = -1;
    std::unordered_map<std::string, int>             m_stableSlots;
    std::unordered_map<std::string, RegisteredCommandInfo> m_byId;
    std::unordered_map<int, std::string>             m_slotToId;
};

CommandRegistry& GlobalCommandRegistry();

}  // namespace lixteen::contracts
