#include <lixteen/contracts/command_registry.h>

#include <algorithm>
#include <utility>

namespace lixteen::contracts
{

ScopedCommandRegistration::ScopedCommandRegistration(std::weak_ptr<void> aAliveToken,
                                                     CommandRegistry*    aRegistry,
                                                     std::string         aCommandId) :
        m_alive(std::move(aAliveToken)),
        m_registry(aRegistry),
        m_id(std::move(aCommandId))
{
}

ScopedCommandRegistration::~ScopedCommandRegistration()
{
    Reset();
}

ScopedCommandRegistration::ScopedCommandRegistration(ScopedCommandRegistration&& aOther) noexcept :
        m_alive(std::move(aOther.m_alive)),
        m_registry(aOther.m_registry),
        m_id(std::move(aOther.m_id))
{
    aOther.m_registry = nullptr;
    aOther.m_id.clear();
}

ScopedCommandRegistration& ScopedCommandRegistration::operator=(ScopedCommandRegistration&& aOther) noexcept
{
    if (this != &aOther)
    {
        Reset();
        m_alive           = std::move(aOther.m_alive);
        m_registry        = aOther.m_registry;
        m_id              = std::move(aOther.m_id);
        aOther.m_registry = nullptr;
        aOther.m_id.clear();
    }
    return *this;
}

void ScopedCommandRegistration::Reset()
{
    if (m_registry && !m_id.empty())
    {
        if (auto alive = m_alive.lock())
        {
            (void)m_registry->Unregister(m_id);
        }
    }
    m_alive.reset();
    m_registry = nullptr;
    m_id.clear();
}

CommandRegistry::CommandRegistry() : m_aliveToken(std::make_shared<int>(1)) {}

void CommandRegistry::BindDynamicSlotRange(int aFirstSlot, int aLastSlot)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (aFirstSlot < 0 || aLastSlot < aFirstSlot)
    {
        return;
    }
    if (m_slotFirst == aFirstSlot && m_slotLast == aLastSlot)
    {
        return;
    }

    m_slotFirst = aFirstSlot;
    m_slotLast  = aLastSlot;
    m_nextSlot  = aFirstSlot;
    m_stableSlots.clear();
    m_slotToId.clear();

    // Deterministically assign slots to already-registered commands in lexicographic ID order.
    std::vector<std::string> ids;
    ids.reserve(m_byId.size());
    for (const auto& [id, _] : m_byId)
    {
        ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());

    for (const std::string& id : ids)
    {
        auto it = m_byId.find(id);
        if (it == m_byId.end())
        {
            continue;
        }
        const int slot = assignSlotLocked(id);
        it->second.dynamic_slot = slot;
        if (slot >= 0)
        {
            m_slotToId[slot] = id;
        }
    }
}

int CommandRegistry::assignSlotLocked(const std::string& aCommandId)
{
    if (m_slotFirst < 0 || m_slotLast < m_slotFirst)
    {
        return -1;
    }
    if (const auto sit = m_stableSlots.find(aCommandId); sit != m_stableSlots.end())
    {
        return sit->second;
    }
    if (m_nextSlot > m_slotLast)
    {
        return -1;
    }
    const int assigned        = m_nextSlot++;
    m_stableSlots[aCommandId] = assigned;
    return assigned;
}

bool CommandRegistry::Register(CommandSpec aSpec)
{
    if (aSpec.id.empty())
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_mutex);

    int slot = -1;
    if (const auto existing = m_byId.find(aSpec.id); existing != m_byId.end())
    {
        slot = existing->second.dynamic_slot;
        if (slot < 0 && m_slotFirst >= 0)
        {
            slot = assignSlotLocked(aSpec.id);
        }
    }
    else if (m_slotFirst >= 0)
    {
        slot = assignSlotLocked(aSpec.id);
        if (slot < 0)
        {
            return false;  // Dynamic slot pool exhausted.
        }
    }

    const std::string idCopy = aSpec.id;
    m_byId[idCopy]           = RegisteredCommandInfo{std::move(aSpec), slot};
    if (slot >= 0)
    {
        m_slotToId[slot] = idCopy;
    }
    return true;
}

ScopedCommandRegistration CommandRegistry::RegisterScoped(CommandSpec aSpec)
{
    const std::string idCopy = aSpec.id;
    if (!Register(std::move(aSpec)))
    {
        return {};
    }
    return ScopedCommandRegistration(m_aliveToken, this, idCopy);
}

bool CommandRegistry::Unregister(std::string_view aCommandId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto                  it = m_byId.find(std::string(aCommandId));
    if (it == m_byId.end())
    {
        return false;
    }
    if (it->second.dynamic_slot >= 0)
    {
        m_slotToId.erase(it->second.dynamic_slot);
    }
    m_byId.erase(it);
    return true;
}

void CommandRegistry::Clear()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_byId.clear();
    m_slotToId.clear();
    m_stableSlots.clear();
    if (m_slotFirst >= 0)
    {
        m_nextSlot = m_slotFirst;
    }
}

std::optional<RegisteredCommandInfo> CommandRegistry::FindById(std::string_view aCommandId) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto                  it = m_byId.find(std::string(aCommandId));
    if (it == m_byId.end())
    {
        return std::nullopt;
    }
    return it->second;
}

std::optional<RegisteredCommandInfo> CommandRegistry::FindBySlot(int aDynamicSlot) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto                  sit = m_slotToId.find(aDynamicSlot);
    if (sit == m_slotToId.end())
    {
        return std::nullopt;
    }
    const auto it = m_byId.find(sit->second);
    if (it == m_byId.end())
    {
        return std::nullopt;
    }
    return it->second;
}

std::optional<RegisteredCommandInfo> CommandRegistry::FindByHotkeyId(std::string_view aHotkeyId) const
{
    if (aHotkeyId.empty())
    {
        return std::nullopt;
    }
    std::lock_guard<std::mutex>          lock(m_mutex);
    std::optional<RegisteredCommandInfo> best;
    for (const auto& [_, info] : m_byId)
    {
        if (info.spec.hotkey_id != aHotkeyId)
        {
            continue;
        }
        if (!best.has_value() || info.spec.order < best->spec.order ||
            (info.spec.order == best->spec.order && info.spec.id < best->spec.id))
        {
            best = info;
        }
    }
    return best;
}

std::vector<RegisteredCommandInfo> CommandRegistry::ListForMenu(std::string_view aMenuGroup,
                                                                int              aDocKindIndex) const
{
    std::vector<RegisteredCommandInfo> result;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const uint32_t              reqMask = (aDocKindIndex < 0) ? 0u : DocMaskFromKindIndex(aDocKindIndex);
        for (const auto& [_, info] : m_byId)
        {
            if (info.spec.menu_group != aMenuGroup)
            {
                continue;
            }
            if (reqMask != 0u && (info.spec.doc_mask & reqMask) == 0u)
            {
                continue;
            }
            result.push_back(info);
        }
    }
    std::sort(result.begin(), result.end(),
              [](const RegisteredCommandInfo& a, const RegisteredCommandInfo& b)
              {
                  if (a.spec.order != b.spec.order)
                  {
                      return a.spec.order < b.spec.order;
                  }
                  return a.spec.id < b.spec.id;
              });
    return result;
}

std::vector<RegisteredCommandInfo> CommandRegistry::ListForDocument(int aDocKindIndex) const
{
    std::vector<RegisteredCommandInfo> result;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const uint32_t              reqMask = (aDocKindIndex < 0) ? 0u : DocMaskFromKindIndex(aDocKindIndex);
        result.reserve(m_byId.size());
        for (const auto& [_, info] : m_byId)
        {
            if (reqMask != 0u && (info.spec.doc_mask & reqMask) == 0u)
            {
                continue;
            }
            result.push_back(info);
        }
    }
    std::sort(result.begin(), result.end(),
              [](const RegisteredCommandInfo& a, const RegisteredCommandInfo& b)
              {
                  if (a.spec.menu_group != b.spec.menu_group)
                  {
                      return a.spec.menu_group < b.spec.menu_group;
                  }
                  if (a.spec.order != b.spec.order)
                  {
                      return a.spec.order < b.spec.order;
                  }
                  return a.spec.id < b.spec.id;
              });
    return result;
}

std::vector<RegisteredCommandInfo> CommandRegistry::ListAll() const
{
    std::vector<RegisteredCommandInfo> result;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        result.reserve(m_byId.size());
        for (const auto& [_, info] : m_byId)
        {
            result.push_back(info);
        }
    }
    std::sort(result.begin(), result.end(),
              [](const RegisteredCommandInfo& a, const RegisteredCommandInfo& b)
              {
                  if (a.spec.menu_group != b.spec.menu_group)
                  {
                      return a.spec.menu_group < b.spec.menu_group;
                  }
                  if (a.spec.order != b.spec.order)
                  {
                      return a.spec.order < b.spec.order;
                  }
                  return a.spec.id < b.spec.id;
              });
    return result;
}

bool CommandRegistry::ExecuteById(std::string_view aCommandId, const CommandExecutionContext& aCtx) const
{
    std::function<bool(const CommandExecutionContext&)> fn;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto                  it = m_byId.find(std::string(aCommandId));
        if (it == m_byId.end() || !it->second.spec.execute)
        {
            return false;
        }
        fn = it->second.spec.execute;
    }
    try
    {
        return fn(aCtx);
    }
    catch (...)
    {
        return false;
    }
}

bool CommandRegistry::ExecuteBySlot(int aDynamicSlot, const CommandExecutionContext& aCtx) const
{
    std::function<bool(const CommandExecutionContext&)> fn;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto                  sit = m_slotToId.find(aDynamicSlot);
        if (sit == m_slotToId.end())
        {
            return false;
        }
        const auto it = m_byId.find(sit->second);
        if (it == m_byId.end() || !it->second.spec.execute)
        {
            return false;
        }
        fn = it->second.spec.execute;
    }
    try
    {
        return fn(aCtx);
    }
    catch (...)
    {
        return false;
    }
}

bool CommandRegistry::ExecuteByHotkeyId(std::string_view aHotkeyId, const CommandExecutionContext& aCtx) const
{
    if (aHotkeyId.empty())
    {
        return false;
    }
    std::function<bool(const CommandExecutionContext&)> fn;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const uint32_t              reqMask = DocMaskFromKindIndex(aCtx.active_doc_kind);
        const RegisteredCommandInfo* best   = nullptr;
        for (const auto& [_, info] : m_byId)
        {
            if (info.spec.hotkey_id != aHotkeyId || !info.spec.execute)
            {
                continue;
            }
            if ((info.spec.doc_mask & reqMask) == 0u)
            {
                continue;
            }
            if (!best || info.spec.order < best->spec.order ||
                (info.spec.order == best->spec.order && info.spec.id < best->spec.id))
            {
                best = &info;
            }
        }
        if (!best)
        {
            return false;
        }
        fn = best->spec.execute;
    }
    try
    {
        return fn(aCtx);
    }
    catch (...)
    {
        return false;
    }
}

std::optional<CommandUiState> CommandRegistry::QueryUiById(std::string_view               aCommandId,
                                                           const CommandExecutionContext& aCtx) const
{
    std::function<CommandUiState(const CommandExecutionContext&)> fn;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto                  it = m_byId.find(std::string(aCommandId));
        if (it == m_byId.end())
        {
            return std::nullopt;
        }
        if (!it->second.spec.query_ui)
        {
            return CommandUiState{true, false};
        }
        fn = it->second.spec.query_ui;
    }
    try
    {
        return fn(aCtx);
    }
    catch (...)
    {
        return CommandUiState{true, false};
    }
}

std::optional<CommandUiState> CommandRegistry::QueryUiBySlot(int                            aDynamicSlot,
                                                             const CommandExecutionContext& aCtx) const
{
    std::function<CommandUiState(const CommandExecutionContext&)> fn;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto                  sit = m_slotToId.find(aDynamicSlot);
        if (sit == m_slotToId.end())
        {
            return std::nullopt;
        }
        const auto it = m_byId.find(sit->second);
        if (it == m_byId.end())
        {
            return std::nullopt;
        }
        if (!it->second.spec.query_ui)
        {
            return CommandUiState{true, false};
        }
        fn = it->second.spec.query_ui;
    }
    try
    {
        return fn(aCtx);
    }
    catch (...)
    {
        return CommandUiState{true, false};
    }
}

size_t CommandRegistry::Size() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_byId.size();
}

int CommandRegistry::SlotFirst() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_slotFirst;
}

int CommandRegistry::SlotLast() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_slotLast;
}

CommandRegistry& GlobalCommandRegistry()
{
    static CommandRegistry s_global;
    return s_global;
}

}  // namespace lixteen::contracts
