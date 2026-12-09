#pragma once
/* Dirt Town DLSS — Lock-Free Async NGX Preload & Init State Machine (dlss-async-init.h)
 *
 * Pure freestanding C++20 header shared between dlss.dll and host ASan+UBSan tests.
 * Coordinates a single background Win32 worker thread across two non-blocking phases:
 *   Phase 1 (post_init / on-enable): preflight + warm + LoadLibraryExW(_nvngx.dll, nvngx_dlss.dll)
 *   Phase 2 (first ID3D12Device*):   NVSDK_NGX_D3D12_Init_ProjectID + caps + AllocateParameters
 * Main render thread falls back cleanly to stock native passthrough while Pending, then adopts
 * the staged session on Ready and runs CreateFeature on the D3D12 command list.
 */

#include <stddef.h>
#include <stdint.h>

namespace dt_dlss {

enum NgxAsyncPhase : uint32_t {
    kNgxPhaseIdle = 0u,          // Never started (e.g. upscaler disabled at boot) or after reset
    kNgxPhasePreloading = 1u,    // Worker thread loading _nvngx.dll + warming/loading nvngx_dlss.dll
    kNgxPhasePreloadReady = 2u,  // DLLs preloaded; worker waiting for ID3D12Device* handoff or cancel
    kNgxPhaseIniting = 3u,       // Worker thread running NVSDK_NGX_D3D12_Init_ProjectID + caps
    kNgxPhaseReady = 4u,         // Staged NGX session ready for main-thread adoption
    kNgxPhaseFailed = 5u,        // Preload or Init permanently failed for current device
};

enum NgxOpenStatus : uint32_t {
    kNgxOpenFailed = 0u,
    kNgxOpenPending = 1u,
    kNgxOpenReady = 2u,
};

inline bool env_token_is_truthy(const char* value, size_t len) {
    if (!value || len == 0u)
        return false;
    auto eq_ci = [&](const char* tok) -> bool {
        size_t i = 0u;
        while (i < len && tok[i]) {
            char c = value[i];
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + ('a' - 'A'));
            if (c != tok[i])
                return false;
            ++i;
        }
        return i == len && tok[i] == '\0';
    };
    return eq_ci("1") || eq_ci("true") || eq_ci("on") || eq_ci("yes");
}

/* Quick-peek Dirt Town's root-level settings.machine.toml before dirttown.exe main().
 * Returns true ONLY if `dt_upscaler_enabled = false` (or `0`) is explicitly present at root
 * before the first [section] header; defaults to false (enabled) when missing or true. */
inline bool toml_disables_upscaler(const char* text, size_t len) {
    if (!text || len == 0u)
        return false;
    constexpr char kKey[] = "dt_upscaler_enabled";
    constexpr size_t kKeyLen = sizeof(kKey) - 1u;
    size_t pos = 0u;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n' && text[pos] != '\r')
            ++pos;
        size_t end = pos;
        while (pos < len && (text[pos] == '\n' || text[pos] == '\r'))
            ++pos;

        // Strip trailing # comment
        size_t hash = start;
        while (hash < end && text[hash] != '#')
            ++hash;
        end = hash;

        // Trim outer whitespace
        while (start < end && (text[start] == ' ' || text[start] == '\t'))
            ++start;
        while (end > start && (text[end - 1u] == ' ' || text[end - 1u] == '\t'))
            --end;
        if (start >= end)
            continue;

        // dt_upscaler_enabled is always written in the root table before any [section].
        if (text[start] == '[')
            break;

        size_t eq = start;
        while (eq < end && text[eq] != '=')
            ++eq;
        if (eq >= end)
            continue;

        size_t k_end = eq;
        while (k_end > start && (text[k_end - 1u] == ' ' || text[k_end - 1u] == '\t'))
            --k_end;
        if (k_end - start != kKeyLen)
            continue;
        bool match = true;
        for (size_t i = 0u; i < kKeyLen; ++i) {
            if (text[start + i] != kKey[i]) {
                match = false;
                break;
            }
        }
        if (!match)
            continue;

        size_t v_beg = eq + 1u;
        while (v_beg < end && (text[v_beg] == ' ' || text[v_beg] == '\t'))
            ++v_beg;
        const size_t v_len = end - v_beg;
        auto eq_val = [&](const char* tok) -> bool {
            size_t i = 0u;
            while (i < v_len && tok[i]) {
                char c = text[v_beg + i];
                if (c >= 'A' && c <= 'Z')
                    c = static_cast<char>(c + ('a' - 'A'));
                if (c != tok[i])
                    return false;
                ++i;
            }
            return i == v_len && tok[i] == '\0';
        };
        if (eq_val("false") || eq_val("0"))
            return true;
        if (eq_val("true") || eq_val("1"))
            return false;
    }
    return false;
}

struct NgxAsyncInitMachine {
    uint32_t phase;
    uint32_t cancel;
    uint32_t device_submitted;
    uint32_t device_ready;
    uint32_t device_claimed;
    uint32_t session_adopted;
    void* handoff_sdl_device;
    void* handoff_d3d12_device;

    /* Reset all fields cleanly. MUST only be called when no worker thread is running. */
    void reset() {
        phase = kNgxPhaseIdle;
        cancel = 0u;
        device_submitted = 0u;
        device_ready = 0u;
        device_claimed = 0u;
        session_adopted = 0u;
        handoff_sdl_device = nullptr;
        handoff_d3d12_device = nullptr;
    }

    NgxAsyncPhase current_phase() const {
        return static_cast<NgxAsyncPhase>(__atomic_load_n(&phase, __ATOMIC_ACQUIRE));
    }

    bool is_cancelled() const {
        return __atomic_load_n(&cancel, __ATOMIC_ACQUIRE) != 0u;
    }

    /* Main thread: transition Idle -> Preloading. Caller MUST spawn worker on true (or call abort_begin_preload). */
    bool try_begin_preload() {
        uint32_t expected = kNgxPhaseIdle;
        if (!__atomic_compare_exchange_n(&phase, &expected, kNgxPhasePreloading, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            return false;
        }
        // Safe: no worker is running yet, and the CAS won exclusive start ownership.
        __atomic_store_n(&cancel, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&device_submitted, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&device_ready, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&device_claimed, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&session_adopted, 0u, __ATOMIC_RELAXED);
        handoff_sdl_device = nullptr;
        handoff_d3d12_device = nullptr;
        return true;
    }

    /* Main thread: roll back Preloading -> Idle if CreateThread failed before worker started. */
    void abort_begin_preload() {
        __atomic_store_n(&phase, kNgxPhaseIdle, __ATOMIC_RELEASE);
    }

    /* Main thread: hand off an AddRef'd ID3D12Device* to the active worker thread (exactly once).
     * On true, ownership of d3d12_dev transfers to this machine (released by worker or shutdown).
     * On false, caller retains ownership and MUST release d3d12_dev itself. */
    bool try_submit_device(void* sdl_dev, void* d3d12_dev) {
        if (!sdl_dev || !d3d12_dev)
            return false;
        const NgxAsyncPhase p = current_phase();
        if (p != kNgxPhasePreloading && p != kNgxPhasePreloadReady)
            return false;
        if (__atomic_exchange_n(&device_submitted, 1u, __ATOMIC_ACQ_REL) != 0u)
            return false;
        handoff_sdl_device = sdl_dev;
        handoff_d3d12_device = d3d12_dev;
        __atomic_store_n(&device_ready, 1u, __ATOMIC_RELEASE);
        return true;
    }

    /* Worker thread: publish Phase 1 completion (Preloading -> PreloadReady). */
    void worker_mark_preload_ready() {
        uint32_t expected = kNgxPhasePreloading;
        __atomic_compare_exchange_n(&phase, &expected, kNgxPhasePreloadReady, false,
                                      __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }

    /* Claim ownership of a submitted (sdl_dev, d3d12_dev) pair exactly once.
     * Callable by worker (normal Phase 2 entry or failure/cancel cleanup) and by main thread
     * AFTER joining worker during shutdown, guaranteeing exact 1:1 COM Release with zero leaks. */
    bool claim_submitted_device(void*& out_sdl_dev, void*& out_d3d12_dev) {
        if (__atomic_load_n(&device_ready, __ATOMIC_ACQUIRE) == 0u)
            return false;
        if (__atomic_exchange_n(&device_claimed, 1u, __ATOMIC_ACQ_REL) != 0u)
            return false;
        out_sdl_dev = handoff_sdl_device;
        out_d3d12_dev = handoff_d3d12_device;
        handoff_sdl_device = nullptr;
        handoff_d3d12_device = nullptr;
        return out_d3d12_dev != nullptr;
    }

    /* Worker thread: transition into Phase 2 (D3D12 NGX Init_ProjectID). */
    bool worker_begin_init() {
        if (is_cancelled())
            return false;
        __atomic_store_n(&phase, kNgxPhaseIniting, __ATOMIC_RELEASE);
        return true;
    }

    /* Worker thread: publish completed staged session for main-thread adoption. */
    void worker_publish_ready() {
        __atomic_store_n(&phase, kNgxPhaseReady, __ATOMIC_RELEASE);
    }

    /* Worker thread: publish permanent failure for current device. */
    void worker_publish_failed() {
        __atomic_store_n(&phase, kNgxPhaseFailed, __ATOMIC_RELEASE);
    }

    /* Worker thread: exit due to cancellation back to Idle. */
    void worker_publish_cancelled() {
        __atomic_store_n(&phase, kNgxPhaseIdle, __ATOMIC_RELEASE);
    }

    /* Main thread: non-blocking poll of NGX readiness. */
    NgxOpenStatus poll_open_status() const {
        switch (current_phase()) {
        case kNgxPhaseReady:
            return kNgxOpenReady;
        case kNgxPhaseFailed:
            return kNgxOpenFailed;
        case kNgxPhaseIdle:
        case kNgxPhasePreloading:
        case kNgxPhasePreloadReady:
        case kNgxPhaseIniting:
        default:
            return kNgxOpenPending;
        }
    }

    /* Main thread: claim ownership of the staged session once Ready. */
    bool try_adopt_ready_session() {
        if (current_phase() != kNgxPhaseReady)
            return false;
        return __atomic_exchange_n(&session_adopted, 1u, __ATOMIC_ACQ_REL) == 0u;
    }

    bool is_session_adopted() const {
        return __atomic_load_n(&session_adopted, __ATOMIC_ACQUIRE) != 0u;
    }

    /* Main thread: request clean background worker stop (caller follows with SetEvent + join). */
    void request_cancel() {
        __atomic_store_n(&cancel, 1u, __ATOMIC_RELEASE);
    }
};

} // namespace dt_dlss
