#pragma once

#include <stdint.h>

namespace dt_eng_mod {

enum class BankWorkerPoll {
    Idle,
    Signaled,
    Started,
    StartFailed,
};

struct BankWorker {
    static constexpr uint64_t kRetryDelayMs = 500u;

    void* event = nullptr;
    void* thread = nullptr;
    uint64_t retry_at_ms = 0u;

    template <typename CreateEventFn, typename CreateThreadFn, typename CloseFn, typename SignalFn>
    BankWorkerPoll poll(uint64_t now_ms, bool has_work, CreateEventFn create_event, CreateThreadFn create_thread,
                        CloseFn close_handle, SignalFn signal_event) {
        if (!has_work) return BankWorkerPoll::Idle;
        if (thread) {
            signal_event(event);
            return BankWorkerPoll::Signaled;
        }
        if (now_ms < retry_at_ms) return BankWorkerPoll::Idle;

        event = create_event();
        if (event) {
            thread = create_thread();
            // The new worker checks the queue before waiting on its event.
            if (thread) return BankWorkerPoll::Started;
            close_handle(event);
            event = nullptr;
        }
        retry_at_ms = now_ms + kRetryDelayMs;
        return BankWorkerPoll::StartFailed;
    }
};

} // namespace dt_eng_mod
