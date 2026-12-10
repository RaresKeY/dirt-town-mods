/* Dirt Town Native Mod Loader — Minimal Starter Plugin (hello_plugin.dll)
 *
 * Freestanding Win64 C++20 DLL (zero CRT, kernel32.dll-only imports, dt_mod_init-only export).
 * Demonstrates:
 *   - Validating DtHostApi::api_version and DT_HOST_HAS_FIELD() forward-compatible checks
 *   - Logging detected build_id and exe_sha256 cleanly across known and unknown builds
 *   - Registering a post_init callback to optionally bind "dt.asset_overlay" v1 regardless
 *     of plugin load order
 */

#include "dt_asset_overlay_api.h"
#include "dt_mod_api.h"

#include <stddef.h>
#include <stdint.h>

extern "C" {
int _fltused = 0;

using dt_u64_unaligned __attribute__((aligned(1), __may_alias__)) = uint64_t;

void* memcpy(void* dst, const void* src, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    for (; i + 8u <= n; i += 8u)
        *reinterpret_cast<dt_u64_unaligned*>(d + i) = *reinterpret_cast<const dt_u64_unaligned*>(s + i);
    for (; i < n; ++i)
        d[i] = s[i];
    return dst;
}

void* memset(void* dst, int ch, size_t n) {
    auto* d = static_cast<uint8_t*>(dst);
    const uint8_t b = static_cast<uint8_t>(ch);
    const uint64_t word = static_cast<uint64_t>(b) * 0x0101010101010101ull;
    size_t i = 0;
    for (; i + 8u <= n; i += 8u)
        *reinterpret_cast<dt_u64_unaligned*>(d + i) = word;
    for (; i < n; ++i)
        d[i] = b;
    return dst;
}

__declspec(dllimport) int32_t __stdcall DisableThreadLibraryCalls(void*);

int32_t __stdcall DllMain(void* mod, uint32_t reason, void*) {
    if (reason == 1u)
        DisableThreadLibraryCalls(mod);
    return 1;
}
} // extern "C"

namespace {

constexpr char kTag[] = "hello-plugin";

using HostLogFn = void (*)(uint32_t level, const char* tag, const char* message);
using HostQueryServiceFn = const void* (*)(const char* name, uint32_t min_version, uint32_t* out_version);

HostLogFn g_log = nullptr;
HostQueryServiceFn g_query_service = nullptr;

void buf_append(char* dst, size_t cap, size_t& pos, const char* src) {
    if (!dst || !cap || !src)
        return;
    for (size_t i = 0; src[i] && pos + 1u < cap; ++i)
        dst[pos++] = src[i];
    dst[pos] = '\0';
}

void buf_append_n(char* dst, size_t cap, size_t& pos, const char* src, size_t max_chars) {
    if (!dst || !cap || !src)
        return;
    for (size_t i = 0; i < max_chars && src[i] && pos + 1u < cap; ++i)
        dst[pos++] = src[i];
    dst[pos] = '\0';
}

void buf_append_u32(char* dst, size_t cap, size_t& pos, uint32_t value) {
    char digits[12]{};
    size_t count = 0;
    if (value == 0u) {
        digits[count++] = '0';
    } else {
        while (value != 0u && count < sizeof(digits)) {
            digits[count++] = static_cast<char>('0' + (value % 10u));
            value /= 10u;
        }
    }
    while (count > 0u && pos + 1u < cap)
        dst[pos++] = digits[--count];
    if (cap)
        dst[pos] = '\0';
}

void on_post_init(void*) {
    if (!g_log || !g_query_service)
        return;

    uint32_t service_ver = 0u;
    const auto* overlay = static_cast<const DtAssetOverlayApi*>(
        g_query_service(DT_ASSET_OVERLAY_SERVICE_NAME, DT_ASSET_OVERLAY_API_VERSION, &service_ver)
    );
    if (!overlay) {
        g_log(DT_LOG_INFO, kTag, "post_init: optional service dt.asset_overlay v1 is not loaded");
        return;
    }

    char msg[256]{};
    size_t pos = 0;
    buf_append(msg, sizeof(msg), pos, "post_init: dt.asset_overlay v");
    buf_append_u32(msg, sizeof(msg), pos, service_ver);
    buf_append(msg, sizeof(msg), pos, " is loaded");

    if (DT_ASSET_OVERLAY_HAS_FIELD(overlay, get_stats) && overlay->get_stats) {
        DtAssetOverlayStats stats{};
        overlay->get_stats(&stats);
        buf_append(msg, sizeof(msg), pos, " (files=");
        buf_append_u32(msg, sizeof(msg), pos, stats.file_overrides);
        buf_append(msg, sizeof(msg), pos, ", patches=");
        buf_append_u32(msg, sizeof(msg), pos, stats.toml_patches);
        buf_append(msg, sizeof(msg), pos, ", roots=");
        buf_append_u32(msg, sizeof(msg), pos, stats.disk_roots);
        buf_append(msg, sizeof(msg), pos, ")");
    }
    g_log(DT_LOG_INFO, kTag, msg);
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, log) || !api->log)
        return DT_MOD_ERR_INVALID_ARG;

    g_log = api->log;

    // Log detected build metadata (works on both known builds and unknown future builds).
    char msg[256]{};
    size_t pos = 0;
    buf_append(msg, sizeof(msg), pos, "Initialized on build=");
    buf_append(msg, sizeof(msg), pos, (api->build_id && api->build_id[0]) ? api->build_id : "unknown");
    buf_append(msg, sizeof(msg), pos, ", sha256=");
    if (api->exe_sha256 && api->exe_sha256[0])
        buf_append_n(msg, sizeof(msg), pos, api->exe_sha256, 12u);
    else
        buf_append(msg, sizeof(msg), pos, "none");
    api->log(DT_LOG_INFO, kTag, msg);

    // Optional ABI v1 tail checks: bind inter-mod services in post_init so load order never matters.
    if (DT_HOST_HAS_FIELD(api, query_service) && api->query_service
        && DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
        g_query_service = api->query_service;
        const uint32_t rc = api->register_post_init(&on_post_init, nullptr);
        if (rc != DT_MOD_OK) {
            api->log(DT_LOG_WARN, kTag, "Failed to register post_init callback; continuing without service probe");
        }
    } else {
        api->log(DT_LOG_INFO, kTag, "Host predates query_service/register_post_init; skipping optional service probe");
    }

    return DT_MOD_OK;
}
