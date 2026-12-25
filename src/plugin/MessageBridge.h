// Shared by the just plug-ins: edit justAudio/shared/src/plugin/MessageBridge.h, then run python3 shared/sync.py.
#pragma once

#include "../io/SupportPaths.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>

namespace juststem
{
/** Brings an object's work to the message thread. The object may be deleted on any thread, as hosts do with plug-ins:
    it calls stop() first, and nothing it handed over runs after that. */
class MessageBridge final
{
public:
    class Gate;

    MessageBridge() = default;
    ~MessageBridge() { stop(); }

    /** A copyable handle for callbacks invoked elsewhere (e.g. a background job's completion handler):
        gate.run(fn) executes fn under the bridge's lock only if stop() has not been called. */
    Gate gate() const;

    /** Runs `work` on the message thread, a little later. False if there is no message thread to run it.
        Allocates, so the audio thread sets a flag for the tick below instead. */
    bool post (std::function<void()> work) const
    {
        owner->pendingPosts.fetch_add (1, std::memory_order_acq_rel);
        const bool posted = juce::MessageManager::callAsync (
            [o = owner, fn = std::move (work)]
            {
                const juce::ScopeGuard done{ [&o] { o->pendingPosts.fetch_sub (1, std::memory_order_acq_rel); } };
                o->run (fn);
            });
        if (!posted) owner->pendingPosts.fetch_sub (1, std::memory_order_acq_rel);
        return posted;
    }

    /** Runs `tick` on the message thread every 15 ms, for what the audio thread asked for with a flag. */
    void startTicking (std::function<void()> tick)
    {
        ticker = std::make_unique<Ticker> (owner, std::move (tick));
        ticker->startTimer (15);
    }

    /** Waits for work that is running; nothing runs afterwards. `whileLocked` runs under the bridge's lock right as
        it closes (e.g. to abandon a job and detach UI-owned state atomically). */
    void stop (const std::function<void()>& whileLocked = {})
    {
        std::unique_ptr<Ticker> oldTicker;
        {
            const juce::ScopedLock sl (owner->lock);
            owner->alive = false;
            if (whileLocked) whileLocked();
            oldTicker = std::move (ticker);
        }
        // Any still-queued callAsync lambda lives in this binary; keep the binary mapped until the host drains it.
        if (owner->pendingPosts.load (std::memory_order_acquire) > 0) pinPluginBinary();
        if (oldTicker != nullptr)
        {
            oldTicker->stopTimer();
            deleteOnMessageThread (std::move (oldTicker));
        }
    }

    /** Destroys a message-thread-only object (Timer, AlertWindow, etc.) safely from any thread. */
    template <typename T>
    static void deleteOnMessageThread (std::unique_ptr<T> ptr)
    {
        if (ptr == nullptr) return;
        if (juce::MessageManager::existsAndIsCurrentThread())
        {
            ptr.reset();
            return;
        }
        pinPluginBinary();
        auto* raw = ptr.release();
        if (!juce::MessageManager::callAsync ([raw] { delete raw; })) delete raw;
    }

private:
    struct Owner
    {
        bool run (const std::function<void()>& work)
        {
            const juce::ScopedLock sl (lock); // re-entrant: the work may delete the object it belongs to
            if (!alive) return false;
            work();
            return true;
        }
        juce::CriticalSection lock;
        bool alive = true;
        std::atomic<int> pendingPosts{ 0 };
    };

    struct Ticker final : juce::Timer
    {
        Ticker (std::shared_ptr<Owner> o, std::function<void()> t) : owner (std::move (o)), tick (std::move (t)) {}
        void timerCallback() override
        {
            // Keep Owner and the callback alive on the stack in case `tick` destroys MessageBridge on this thread.
            const auto keepOwner = owner;
            const auto localTick = tick;
            keepOwner->run (localTick);
        }
        const std::shared_ptr<Owner> owner;
        const std::function<void()> tick;
    };

    const std::shared_ptr<Owner> owner = std::make_shared<Owner>();
    std::unique_ptr<Ticker> ticker;

    JUCE_DECLARE_NON_COPYABLE (MessageBridge)
};

class MessageBridge::Gate final
{
public:
    explicit Gate (std::shared_ptr<Owner> o) : owner (std::move (o)) {}
    bool run (const std::function<void()>& work) const { return owner->run (work); }

private:
    std::shared_ptr<Owner> owner;
};

inline MessageBridge::Gate MessageBridge::gate() const { return Gate (owner); }
} // namespace juststem
