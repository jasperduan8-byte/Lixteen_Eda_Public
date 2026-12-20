#pragma once

// Pure C++20 typed EventBus contract with RAII ScopedSubscription for Lixteen EDA.
// Zero wxWidgets dependency: decouples Schematic, PCB, 3D Viewer, Library, Theme, and AI panels
// so parallel sub-tasks subscribe to domain events without modifying publisher code.

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lixteen::contracts
{

// -----------------------------------------------------------------------------
// Core domain events (append-only fields with safe defaults for cross-task safety)
// -----------------------------------------------------------------------------

enum class EventSourceDomain
{
    Unknown   = 0,
    Schematic = 1,
    Pcb2D     = 2,
    Viewer3D  = 3,
    Library   = 4,
    Workbench = 5,
    AiAgent   = 6,
};

struct CrossProbeSelectionEvent
{
    EventSourceDomain        source            = EventSourceDomain::Unknown;
    std::vector<std::string> refs;
    std::string              pin_or_pad;
    std::string              net_name;
    std::vector<int>         net_codes;
    bool                     force_switch_tab  = false;
    bool                     auto_flip_3d      = true;
    bool                     allow_camera_flip = true;
    bool                     clear_selection   = false;
};

struct ActiveLayerChangedEvent
{
    int         layer_id         = -1;
    std::string layer_name;
    bool        from_cross_probe = false;
};

struct LibraryMutatedEvent
{
    std::string              reason;  // e.g. "lcsc_import", "stdlib_edit", "project_ingest"
    std::vector<std::string> affected_part_ids;
    std::vector<std::string> affected_lib_names;
};

struct ThemeChangedEvent
{
    int   theme_mode   = 0;  // 0=Light, 1=Dark, 2=EyeCare
    float font_size_pt = 9.5f;
};

struct CommandExecutedEvent
{
    std::string command_id;
    bool        succeeded = false;
};

struct CloudAccountChangedEvent
{
    bool        signed_in = false;
    std::string user_id;
    std::string email;
    std::string display_name;
    std::string origin;
};

struct CloudSyncCompletedEvent
{
    bool        ok         = false;
    bool        was_push   = false;
    bool        conflict   = false;
    int64_t     revision   = 0;
    std::string synced_at_iso;
    std::string message;
};

// -----------------------------------------------------------------------------
// Re-entrancy-safe, thread-safe, RAII-managed typed EventBus
// -----------------------------------------------------------------------------

class ScopedSubscription
{
public:
    ScopedSubscription() = default;
    explicit ScopedSubscription(std::function<void()> aUnsubscribe) :
            m_unsubscribe(std::move(aUnsubscribe))
    {
    }
    ~ScopedSubscription() { Reset(); }

    ScopedSubscription(const ScopedSubscription&) = delete;
    ScopedSubscription& operator=(const ScopedSubscription&) = delete;

    ScopedSubscription(ScopedSubscription&& aOther) noexcept :
            m_unsubscribe(std::move(aOther.m_unsubscribe))
    {
        aOther.m_unsubscribe = nullptr;
    }

    ScopedSubscription& operator=(ScopedSubscription&& aOther) noexcept
    {
        if (this != &aOther)
        {
            Reset();
            m_unsubscribe        = std::move(aOther.m_unsubscribe);
            aOther.m_unsubscribe = nullptr;
        }
        return *this;
    }

    void Reset()
    {
        if (m_unsubscribe)
        {
            auto fn       = std::move(m_unsubscribe);
            m_unsubscribe = nullptr;
            fn();
        }
    }

    bool IsActive() const noexcept { return static_cast<bool>(m_unsubscribe); }

private:
    std::function<void()> m_unsubscribe;
};

class EventBus
{
public:
    EventBus() : m_state(std::make_shared<State>()) {}
    ~EventBus() = default;

    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    template <typename EventT>
    [[nodiscard]] ScopedSubscription Subscribe(std::function<void(const EventT&)> aHandler)
    {
        if (!aHandler)
        {
            return {};
        }

        const std::type_index key(typeid(EventT));
        uint64_t              token = 0;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            token = ++m_state->nextToken;
            auto& bucket = m_state->channels[key];
            bucket.push_back(Entry{
                token,
                [fn = std::move(aHandler)](const void* aPayload)
                {
                    fn(*static_cast<const EventT*>(aPayload));
                },
            });
        }

        std::weak_ptr<State> weakState = m_state;
        return ScopedSubscription(
            [weakState, key, token]()
            {
                if (auto st = weakState.lock())
                {
                    std::lock_guard<std::mutex> lock(st->mutex);
                    auto                        it = st->channels.find(key);
                    if (it == st->channels.end())
                    {
                        return;
                    }
                    auto& vec = it->second;
                    for (size_t i = 0; i < vec.size(); ++i)
                    {
                        if (vec[i].token == token)
                        {
                            vec.erase(vec.begin() + static_cast<ptrdiff_t>(i));
                            break;
                        }
                    }
                }
            });
    }

    template <typename EventT>
    size_t Publish(const EventT& aEvent) const
    {
        std::vector<std::function<void(const void*)>> snapshot;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            const auto                  it = m_state->channels.find(std::type_index(typeid(EventT)));
            if (it == m_state->channels.end() || it->second.empty())
            {
                return 0;
            }
            snapshot.reserve(it->second.size());
            for (const auto& entry : it->second)
            {
                snapshot.push_back(entry.invoke);
            }
        }

        size_t delivered = 0;
        for (const auto& fn : snapshot)
        {
            try
            {
                fn(&aEvent);
                ++delivered;
            }
            catch (...)
            {
                // Isolate individual subscriber faults so sibling modules still receive the event.
            }
        }
        return delivered;
    }

    template <typename EventT>
    size_t SubscriberCount() const
    {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        const auto                  it = m_state->channels.find(std::type_index(typeid(EventT)));
        return (it == m_state->channels.end()) ? 0u : it->second.size();
    }

    void Clear()
    {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        m_state->channels.clear();
    }

private:
    struct Entry
    {
        uint64_t                            token = 0;
        std::function<void(const void*)>    invoke;
    };

    struct State
    {
        mutable std::mutex                                      mutex;
        uint64_t                                                nextToken = 0;
        std::unordered_map<std::type_index, std::vector<Entry>> channels;
    };

    std::shared_ptr<State> m_state;
};

}  // namespace lixteen::contracts
