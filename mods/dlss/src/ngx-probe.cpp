// One-shot NGX capability probe and D3D12 session initialization.
#include "d3d12-device.h"
#include "dlss-async-init.h"
#include "dt_mod_api.h"
#ifdef DT_PRESENT_NGX
#include "ngx-present.h"
#endif

namespace {
constexpr uint32_t ngx_success = 1;
constexpr uint32_t ngx_api = 0x15;
constexpr uint32_t ngx_api_v14 = 0x14;
constexpr uint32_t ngx_fail_invalid_param = 0xBAD00005u;
constexpr uint32_t ngx_fail_out_of_date = 0xBAD0000Cu;
constexpr uint32_t ngx_fail_not_implemented = 0xBAD00012u;
constexpr uint32_t kLoadWithAlteredSearchPath = 0x00000008u;
constexpr uint32_t kLoadLibrarySearchSystem32 = 0x00000800u;

constexpr uint32_t kKeyRead64 = 0x00020019u | 0x00000100u;
constexpr uint32_t kRegSz = 1u;
constexpr uint32_t kRegExpandSz = 2u;

constexpr uint32_t kKmtQaiUmdDriverName = 1u;
constexpr uint32_t kKmtQaiQueryRegistry = 48u;
constexpr uint32_t kKmtUmdVersionDx11 = 2u;
constexpr uint32_t kKmtUmdVersionDx12 = 3u;
constexpr uint32_t kQueryRegServiceKey = 0u;
constexpr uint32_t kQueryRegDriverStorePath = 2u;
constexpr uint32_t kQueryRegStatusSuccess = 0u;

using LogCallback = void(__attribute__((ms_abi)) *)(const char*, uint32_t, uint32_t);
struct FeatureInfo {
    const char16_t* const* paths;
    uint32_t path_count;
    const void* internal;
    LogCallback log;
    uint32_t log_level;
    bool disable_other_sinks;
};
static_assert(sizeof(FeatureInfo) == 40);

struct ProbeResult {
    void* device;
    uint32_t native_interfaces;
    uint32_t stage;
    uint32_t initialize_result, capabilities_result, availability_result, driver_result, shutdown_result;
    int32_t available, needs_driver;
};
static_assert(sizeof(ProbeResult) == 48);

// Windows WDDM D3DKMT ABI structures (d3dkmthk.h / d3dukmdt.h, Win64).
struct D3dkmtAdapterInfo {
    uint32_t h_adapter;
    uint32_t luid_low;
    int32_t luid_high;
    uint32_t num_sources;
    int32_t precise_present;
};
static_assert(sizeof(D3dkmtAdapterInfo) == 20);

struct D3dkmtEnumAdapters {
    uint32_t num_adapters;
    D3dkmtAdapterInfo adapters[16];
};
static_assert(sizeof(D3dkmtEnumAdapters) == 324);

struct D3dkmtQueryAdapterInfo {
    uint32_t h_adapter;
    uint32_t type;
    void* private_data;
    uint32_t private_data_size;
};
static_assert(sizeof(D3dkmtQueryAdapterInfo) == 24);
static_assert(offsetof(D3dkmtQueryAdapterInfo, private_data) == 8);
static_assert(offsetof(D3dkmtQueryAdapterInfo, private_data_size) == 16);

struct D3dkmtCloseAdapter {
    uint32_t h_adapter;
};
static_assert(sizeof(D3dkmtCloseAdapter) == 4);

struct D3dkmtUmdFilenameInfo {
    uint32_t version;
    char16_t filename[260];
};
static_assert(sizeof(D3dkmtUmdFilenameInfo) == 524);

struct D3dddiQueryRegistryBuffer {
    uint32_t query_type;
    uint32_t query_flags;
    char16_t value_name[260];
    uint32_t value_type;
    uint32_t physical_adapter_index;
    uint32_t output_value_size;
    uint32_t status;
    union {
        uint32_t output_dword;
        alignas(8) uint64_t output_qword;
        char16_t output_string[512];
    };
};
static_assert(offsetof(D3dddiQueryRegistryBuffer, output_string) == 544);
static_assert(sizeof(D3dddiQueryRegistryBuffer) == 544 + 1024);

using Cleanup = uint32_t(__attribute__((ms_abi)) *)(void*);
// The raw Windows driver export also returns the remaining client count.
// The public SDK form calls through an adapter and takes only the device.
using Shutdown = uint32_t(__attribute__((ms_abi)) *)(void*, uint32_t*);

using RegOpenKeyExWFn = int32_t(__attribute__((ms_abi)) *)(void*, const char16_t*, uint32_t, uint32_t, void**);
using RegQueryValueExWFn = int32_t(__attribute__((ms_abi)) *)(void*, const char16_t*, uint32_t*, uint32_t*, void*, uint32_t*);
using RegCloseKeyFn = int32_t(__attribute__((ms_abi)) *)(void*);

using D3dkmtEnumAdaptersFn = int32_t(__attribute__((ms_abi)) *)(D3dkmtEnumAdapters*);
using D3dkmtQueryAdapterInfoFn = int32_t(__attribute__((ms_abi)) *)(const D3dkmtQueryAdapterInfo*);
using D3dkmtCloseAdapterFn = int32_t(__attribute__((ms_abi)) *)(const D3dkmtCloseAdapter*);

// Keep large probe scratch buffers in .bss rather than on the stack (-mno-stack-arg-probe).
static char16_t g_game_dir[1024];
static char16_t g_mod_dir[1024];
static char16_t g_legacy_mod_dir[1024];
static char16_t g_feature_dll_path[1024];
static char16_t g_temp_dir[1024];
static char16_t g_local_app_dir[1024];
static char16_t g_reg_path[1024];
static char16_t g_expanded_path[1024];
static char16_t g_candidate_path[1024];
static const char16_t* g_feature_paths[3];
static FeatureInfo g_feature_info;
static uint8_t g_pe_hdr[4096];
static uint8_t g_warm_buf[65536];
static D3dkmtEnumAdapters g_enum_adapters;
static D3dkmtUmdFilenameInfo g_umd_info;
static D3dddiQueryRegistryBuffer g_qai_reg;
static char g_log_buf[512];

#ifdef DT_PRESENT_NGX
// Main-thread-only startup quick-peek buffers (used before any worker thread starts).
static char16_t g_peek_appdata[512];
static char16_t g_peek_path[640];
static char g_peek_toml[4096];

struct PendingNgxSession {
    void* sdl_device;
    void* d3d12_device;
    void* core_module;
    void* feature_module;
    void* params;
    NgxDestroyParameters destroy;
    NgxShutdown shutdown;
    ProbeResult status;
};

static dt_dlss::NgxAsyncInitMachine g_async{};
static PendingNgxSession g_pending{};
static void* g_async_event = nullptr;
static void* g_async_thread = nullptr;
#endif

size_t wstr_len(const char16_t* s) {
    size_t n = 0;
    while (s && s[n])
        ++n;
    return n;
}

void wstr_copy(char16_t* dst, size_t cap, const char16_t* src) {
    if (!cap)
        return;
    size_t i = 0;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = 0;
}

bool wstr_is_abs(const char16_t* s) {
    if (!s || !s[0] || !s[1])
        return false;
    return (s[1] == u':' && (s[2] == u'\\' || s[2] == u'/'))
           || (s[0] == u'\\' && s[1] == u'\\');
}

void strip_trailing_sep(char16_t* s) {
    size_t n = wstr_len(s);
    while (n > 1 && (s[n - 1] == u'\\' || s[n - 1] == u'/')) {
        if (n == 3 && s[1] == u':')
            break;
        s[--n] = 0;
    }
}

void strip_filename_in_place(char16_t* s) {
    size_t n = wstr_len(s);
    while (n && s[n - 1] != u'\\' && s[n - 1] != u'/')
        --n;
    s[n] = 0;
    strip_trailing_sep(s);
}

void buf_reset() {
    g_log_buf[0] = '\0';
}

void buf_append(const char* s) {
    size_t n = 0;
    while (n + 1 < sizeof(g_log_buf) && g_log_buf[n])
        ++n;
    for (size_t i = 0; s && s[i] && n + 1 < sizeof(g_log_buf); ++i)
        g_log_buf[n++] = s[i];
    g_log_buf[n] = '\0';
}

void buf_append_wide(const char16_t* s) {
    size_t n = 0;
    while (n + 1 < sizeof(g_log_buf) && g_log_buf[n])
        ++n;
    for (size_t i = 0; s && s[i] && n + 1 < sizeof(g_log_buf); ++i) {
        const char16_t c = s[i];
        g_log_buf[n++] = (c >= 0x20u && c <= 0x7eu) ? static_cast<char>(c) : '?';
    }
    g_log_buf[n] = '\0';
}

void buf_append_hex32(uint32_t v) {
    static constexpr char hex[] = "0123456789ABCDEF";
    char tmp[11];
    tmp[0] = '0';
    tmp[1] = 'x';
    for (int i = 0; i < 8; ++i)
        tmp[2 + i] = hex[(v >> (28 - 4 * i)) & 0xFu];
    tmp[10] = '\0';
    buf_append(tmp);
}

void buf_append_i32(int32_t v) {
    char tmp[16];
    size_t pos = 0;
    uint32_t mag = 0;
    if (v < 0) {
        tmp[pos++] = '-';
        mag = static_cast<uint32_t>(-(v + 1)) + 1u;
    } else {
        mag = static_cast<uint32_t>(v);
    }
    char rev[12];
    size_t r = 0;
    do {
        rev[r++] = static_cast<char>('0' + (mag % 10u));
        mag /= 10u;
    } while (mag);
    while (r)
        tmp[pos++] = rev[--r];
    tmp[pos] = '\0';
    buf_append(tmp);
}

} // namespace

using d3d12::child_device;
using d3d12::release;
using d3d12::same_device;

extern "C" {
extern DT_HIDDEN ProbeResult dt_ngx_status;
GAME_ABI void* dt_load_library(const char16_t* name, void* file, uint32_t flags);
GAME_ABI void* dt_get_proc(void* module, const char* name);
GAME_ABI int32_t dt_free_library(void* module);
GAME_ABI uint32_t dt_module_filename(void* module, char16_t* path, uint32_t capacity);
GAME_ABI uint32_t dt_get_env_w(const char16_t* name, char16_t* buf, uint32_t cap);
GAME_ABI uint32_t dt_expand_env_w(const char16_t* src, char16_t* dst, uint32_t cap);
GAME_ABI int32_t dt_create_dir_w(const char16_t* path);
GAME_ABI void* dt_create_file_read_w(const char16_t* path);
GAME_ABI int32_t dt_file_size(void* handle, int64_t* out_bytes);
GAME_ABI int32_t dt_read_file(void* handle, void* dst, uint32_t bytes, uint32_t* read_out);
GAME_ABI int32_t dt_close_handle(void* handle);
GAME_ABI void* dt_create_event(int32_t manual_reset, int32_t initial_state);
GAME_ABI int32_t dt_set_event(void* handle);
GAME_ABI void* dt_create_thread(uint32_t(__stdcall* entry)(void*), void* param);
GAME_ABI uint32_t dt_wait_object(void* handle, uint32_t timeout_ms);
GAME_ABI void dt_debug_string(const char* text);
GAME_ABI void dt_dlss_log(uint32_t level, const char* text);
GAME_ABI const char16_t* dt_dlss_mod_dir_w();
void* memcpy(void* dst, const void* src, size_t n);
void* memset(void* dst, int ch, size_t n);

static void __attribute__((ms_abi)) log_ngx(const char* message, uint32_t, uint32_t) {
    dt_debug_string(message);
}

static const char16_t* expand_registry_dir(const char16_t* raw) {
    if (!raw || !raw[0])
        return raw;
    bool has_pct = false;
    for (size_t i = 0; raw[i]; ++i) {
        if (raw[i] == u'%') {
            has_pct = true;
            break;
        }
    }
    if (!has_pct)
        return raw;
    memset(g_expanded_path, 0, sizeof(g_expanded_path));
    const uint32_t n = dt_expand_env_w(raw, g_expanded_path, 1024);
    if (n > 0 && n < 1024) {
        g_expanded_path[n - 1] = 0;
        return g_expanded_path;
    }
    return raw;
}

static bool join_path(char16_t* dst, size_t cap, const char16_t* dir, const char16_t* leaf) {
    if (!dir || !dir[0] || !leaf || !leaf[0])
        return false;
    wstr_copy(dst, cap, dir);
    strip_trailing_sep(dst);
    size_t len = wstr_len(dst);
    const size_t leaf_len = wstr_len(leaf);
    if (!len || len + 1 + leaf_len >= cap)
        return false;
    if (dst[len - 1] != u'\\' && dst[len - 1] != u'/')
        dst[len++] = u'\\';
    wstr_copy(dst + len, cap - len, leaf);
    return true;
}

static const char* ngx_rc_name(uint32_t rc) {
    switch (rc) {
    case 1u: return "Success";
    case 0xBAD00001u: return "FeatureNotSupported";
    case 0xBAD00002u: return "PlatformError";
    case 0xBAD00004u: return "FeatureNotFound";
    case 0xBAD00005u: return "InvalidParameter";
    case 0xBAD00007u: return "NotInitialized";
    case 0xBAD0000Bu: return "UnableToInitializeFeature";
    case 0xBAD0000Cu: return "OutOfDate";
    case 0xBAD0000Du: return "OutOfGPUMemory";
    case 0xBAD0000Fu: return "UnableToWriteToAppDataPath";
    case 0xBAD00010u: return "UnsupportedParameter";
    case 0xBAD00011u: return "Denied";
    case 0xBAD00012u: return "NotImplemented";
    default: return "Unknown";
    }
}

static uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
           | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

static bool wstr_eq_ci(const char16_t* a, const char16_t* b) {
    if (!a || !b)
        return false;
    size_t i = 0u;
    while (a[i] && b[i]) {
        char16_t ca = a[i];
        char16_t cb = b[i];
        if (ca >= u'A' && ca <= u'Z') ca = static_cast<char16_t>(ca + 32);
        if (cb >= u'A' && cb <= u'Z') cb = static_cast<char16_t>(cb + 32);
        if (ca == u'/') ca = u'\\';
        if (cb == u'/') cb = u'\\';
        if (ca != cb)
            return false;
        ++i;
    }
    return a[i] == b[i];
}

static void preflight_feature_dll(const char16_t* game_dir, const char16_t* mod_dir,
                                  const char16_t* legacy_mod_dir,
                                  char16_t* out_valid_path, size_t out_cap,
                                  bool warm_pages, const uint32_t* cancel_flag) {
    if (out_valid_path && out_cap > 0u)
        out_valid_path[0] = 0;
    const void* kInvalidHandle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
    struct SearchSpot {
        const char16_t* dir;
        const char* label;
    };
    const SearchSpot spots[3] = {
        {game_dir, "game folder"},
        {mod_dir, "plugin folder"},
        {(legacy_mod_dir && legacy_mod_dir[0] && (!mod_dir || !wstr_eq_ci(mod_dir, legacy_mod_dir))) ? legacy_mod_dir : nullptr, "mods\\dlss\\"},
    };
    for (const auto& spot : spots) {
        if (!spot.dir || !spot.dir[0])
            continue;
        if (!join_path(g_candidate_path, 1024, spot.dir, u"nvngx_dlss.dll"))
            continue;
        void* fh = dt_create_file_read_w(g_candidate_path);
        if (!fh || fh == kInvalidHandle)
            continue;

        int64_t bytes = 0;
        const bool got_size = dt_file_size(fh, &bytes) != 0;
        uint32_t got_hdr = 0;
        memset(g_pe_hdr, 0, sizeof(g_pe_hdr));
        dt_read_file(fh, g_pe_hdr, static_cast<uint32_t>(sizeof(g_pe_hdr)), &got_hdr);

        if (!got_size || bytes < (1ll << 20) || got_hdr < 0x100u || g_pe_hdr[0] != 'M' || g_pe_hdr[1] != 'Z') {
            dt_close_handle(fh);
            buf_reset();
            buf_append("nvngx_dlss.dll in ");
            buf_append(spot.label);
            buf_append(" is invalid/corrupt (too small or not a PE binary; e.g. HTML webpage download)");
            dt_dlss_log(DT_LOG_WARN, g_log_buf);
            return;
        }
        const uint32_t pe_off = read_u32_le(g_pe_hdr + 0x3Cu);
        if (pe_off < 0x40u || pe_off + 184u > got_hdr || read_u32_le(g_pe_hdr + pe_off) != 0x00004550u) {
            dt_close_handle(fh);
            dt_dlss_log(DT_LOG_WARN, "nvngx_dlss.dll has corrupt PE header");
            return;
        }
        const uint16_t machine = read_u16_le(g_pe_hdr + pe_off + 4u);
        if (machine != 0x8664u) {
            dt_close_handle(fh);
            buf_reset();
            buf_append("nvngx_dlss.dll in ");
            buf_append(spot.label);
            buf_append(" has wrong CPU architecture ");
            buf_append_hex32(machine);
            buf_append(" (expected 0x8664 Windows x64)");
            dt_dlss_log(DT_LOG_WARN, g_log_buf);
            return;
        }
        const uint16_t opt_magic = read_u16_le(g_pe_hdr + pe_off + 24u);
        const uint32_t num_dirs = (opt_magic == 0x20Bu) ? read_u32_le(g_pe_hdr + pe_off + 24u + 108u) : 0u;
        const uint32_t cert_size = (num_dirs > 4u) ? read_u32_le(g_pe_hdr + pe_off + 24u + 112u + 4u * 8u + 4u) : 0u;
        if (out_valid_path && out_cap > 0u)
            wstr_copy(out_valid_path, out_cap, g_candidate_path);
        if (cert_size == 0u) {
            buf_reset();
            buf_append("WARNING: nvngx_dlss.dll in ");
            buf_append(spot.label);
            buf_append(" has no Authenticode signature; NVIDIA NGX Core may reject unsigned binaries");
            dt_dlss_log(DT_LOG_WARN, g_log_buf);
        } else {
            buf_reset();
            buf_append("Verified Win64 signed nvngx_dlss.dll in ");
            buf_append(spot.label);
            buf_append(" (");
            buf_append_i32(static_cast<int32_t>(bytes >> 20));
            buf_append(" MiB)");
            dt_dlss_log(DT_LOG_INFO, g_log_buf);
        }
        // Sequentially warm the 56+ MiB feature DLL into the OS page cache on the background
        // worker thread before LoadLibraryExW maps it, polling cancel every 1 MiB.
        if (warm_pages) {
            uint32_t chunks = 0u;
            for (;;) {
                if (cancel_flag && (chunks & 15u) == 0u
                    && __atomic_load_n(cancel_flag, __ATOMIC_ACQUIRE) != 0u) {
                    break;
                }
                uint32_t got = 0u;
                if (!dt_read_file(fh, g_warm_buf, static_cast<uint32_t>(sizeof(g_warm_buf)), &got) || got == 0u)
                    break;
                ++chunks;
            }
        }
        dt_close_handle(fh);
        return;
    }
    dt_dlss_log(DT_LOG_WARN,
                "nvngx_dlss.dll not found beside dirttown.exe or in plugin folder (DLSS/DLAA will report unavailable)");
}

static void* try_load_ngx_in_dir(const char16_t* dir, const char* source_label, bool log_full_path) {
    const char16_t* resolved = expand_registry_dir(dir);
    if (!resolved || !resolved[0])
        return nullptr;
    static constexpr const char16_t* kNames[2] = {u"_nvngx.dll", u"nvngx.dll"};
    for (unsigned idx = 0; idx < 2; ++idx) {
        if (!join_path(g_candidate_path, 1024, resolved, kNames[idx]))
            continue;
        const uint32_t flags = wstr_is_abs(g_candidate_path) ? kLoadWithAlteredSearchPath : 0u;
        if (void* mod = dt_load_library(g_candidate_path, nullptr, flags)) {
            buf_reset();
            buf_append("Loaded NGX core via ");
            buf_append(source_label);
            buf_append(": ");
            if (log_full_path)
                buf_append_wide(g_candidate_path);
            else
                buf_append_wide(kNames[idx]);
            dt_dlss_log(DT_LOG_INFO, g_log_buf);
            return mod;
        }
    }
    return nullptr;
}

static void* load_ngx_from_registry() {
    void* advapi = dt_load_library(u"advapi32.dll", nullptr, kLoadLibrarySearchSystem32);
    if (!advapi)
        return nullptr;
    const auto reg_open = reinterpret_cast<RegOpenKeyExWFn>(dt_get_proc(advapi, "RegOpenKeyExW"));
    const auto reg_query = reinterpret_cast<RegQueryValueExWFn>(dt_get_proc(advapi, "RegQueryValueExW"));
    const auto reg_close = reinterpret_cast<RegCloseKeyFn>(dt_get_proc(advapi, "RegCloseKey"));
    void* found = nullptr;
    if (reg_open && reg_query && reg_close) {
        struct RegSpec {
            const char16_t* subkey;
            const char16_t* value_name;
            const char* label;
        };
        // Exact DCH + legacy/Proton search order used by NVIDIA NGX loader & Streamline.
        static constexpr RegSpec kSpecs[3] = {
            {u"System\\CurrentControlSet\\Services\\nvlddmkm\\Parameters\\NGXCore", u"NGXPath",
             "registry (nvlddmkm\\Parameters\\NGXCore)"},
            {u"System\\CurrentControlSet\\Services\\nvlddmkm\\NGXCore", u"NGXPath",
             "registry (nvlddmkm\\NGXCore)"},
            {u"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", u"FullPath",
             "registry (Global\\NGXCore)"},
        };
        void* const hklm = reinterpret_cast<void*>(static_cast<uintptr_t>(0x80000002u));
        for (const auto& spec : kSpecs) {
            void* key = nullptr;
            if (reg_open(hklm, spec.subkey, 0u, kKeyRead64, &key) == 0 && key) {
                uint32_t type = 0;
                uint32_t bytes = static_cast<uint32_t>((1024 - 1) * sizeof(char16_t));
                memset(g_reg_path, 0, sizeof(g_reg_path));
                const int32_t rc = reg_query(key, spec.value_name, nullptr, &type, g_reg_path, &bytes);
                reg_close(key);
                if (rc == 0 && (type == kRegSz || type == kRegExpandSz) && bytes >= sizeof(char16_t)) {
                    size_t chars = bytes / sizeof(char16_t);
                    if (chars >= 1024)
                        chars = 1023;
                    g_reg_path[chars] = 0;
                    found = try_load_ngx_in_dir(g_reg_path, spec.label, true);
                    if (found)
                        break;
                }
            }
        }
    }
    dt_free_library(advapi);
    return found;
}

static void* load_ngx_from_d3dkmt() {
    void* gdi32 = dt_load_library(u"gdi32.dll", nullptr, kLoadLibrarySearchSystem32);
    if (!gdi32)
        return nullptr;
    const auto enum_adapters = reinterpret_cast<D3dkmtEnumAdaptersFn>(dt_get_proc(gdi32, "D3DKMTEnumAdapters"));
    const auto query_info = reinterpret_cast<D3dkmtQueryAdapterInfoFn>(dt_get_proc(gdi32, "D3DKMTQueryAdapterInfo"));
    const auto close_adapter = reinterpret_cast<D3dkmtCloseAdapterFn>(dt_get_proc(gdi32, "D3DKMTCloseAdapter"));
    void* found = nullptr;
    if (enum_adapters && query_info && close_adapter) {
        memset(&g_enum_adapters, 0, sizeof(g_enum_adapters));
        if (enum_adapters(&g_enum_adapters) >= 0) {
            uint32_t count = g_enum_adapters.num_adapters;
            if (count > 16u)
                count = 16u;
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t h_adapter = g_enum_adapters.adapters[i].h_adapter;
                if (!found && h_adapter) {
                    static constexpr const char16_t* kQaiKeys[2] = {
                        u"Parameters\\NGXCore\\NGXPath",
                        u"NGXCore\\NGXPath",
                    };
                    for (unsigned k = 0; k < 2 && !found; ++k) {
                        memset(&g_qai_reg, 0, sizeof(g_qai_reg));
                        g_qai_reg.query_type = kQueryRegServiceKey;
                        g_qai_reg.value_type = kRegSz;
                        wstr_copy(g_qai_reg.value_name, 260, kQaiKeys[k]);
                        const D3dkmtQueryAdapterInfo q{h_adapter, kKmtQaiQueryRegistry, &g_qai_reg,
                                                       static_cast<uint32_t>(sizeof(g_qai_reg))};
                        if (query_info(&q) >= 0 && g_qai_reg.status == kQueryRegStatusSuccess) {
                            g_qai_reg.output_string[511] = 0;
                            found = try_load_ngx_in_dir(g_qai_reg.output_string, "D3DKMT QueryRegistry", true);
                        }
                    }
                    if (!found) {
                        memset(&g_qai_reg, 0, sizeof(g_qai_reg));
                        g_qai_reg.query_type = kQueryRegDriverStorePath;
                        const D3dkmtQueryAdapterInfo q{h_adapter, kKmtQaiQueryRegistry, &g_qai_reg,
                                                       static_cast<uint32_t>(sizeof(g_qai_reg))};
                        if (query_info(&q) >= 0 && g_qai_reg.status == kQueryRegStatusSuccess) {
                            g_qai_reg.output_string[511] = 0;
                            found = try_load_ngx_in_dir(g_qai_reg.output_string, "D3DKMT DriverStorePath", true);
                        }
                    }
                    static constexpr uint32_t kUmdVersions[2] = {kKmtUmdVersionDx12, kKmtUmdVersionDx11};
                    for (unsigned v = 0; v < 2 && !found; ++v) {
                        memset(&g_umd_info, 0, sizeof(g_umd_info));
                        g_umd_info.version = kUmdVersions[v];
                        const D3dkmtQueryAdapterInfo q{h_adapter, kKmtQaiUmdDriverName, &g_umd_info,
                                                       static_cast<uint32_t>(sizeof(g_umd_info))};
                        if (query_info(&q) >= 0) {
                            g_umd_info.filename[259] = 0;
                            strip_filename_in_place(g_umd_info.filename);
                            found = try_load_ngx_in_dir(g_umd_info.filename, "D3DKMT UMD DriverStore", true);
                        }
                    }
                }
                if (h_adapter) {
                    const D3dkmtCloseAdapter close_req{h_adapter};
                    close_adapter(&close_req);
                }
            }
        }
    }
    dt_free_library(gdi32);
    return found;
}

static void* load_ngx_core_library(const char16_t* game_dir) {
    // 1. Windows DCH / legacy / Proton NGXCore registry keys (DriverStore path on Win10/11 DCH).
    if (void* mod = load_ngx_from_registry())
        return mod;
    // 2. Per-adapter WDDM D3DKMT QueryAdapterInfo (DriverStore path without global registry keys).
    if (void* mod = load_ngx_from_d3dkmt())
        return mod;
    // 3. System32 fallback (Proton / Wine prefixes that install _nvngx.dll directly in System32).
    if (void* mod = dt_load_library(u"_nvngx.dll", nullptr, kLoadLibrarySearchSystem32)) {
        dt_dlss_log(DT_LOG_INFO, "Loaded NGX core via System32: _nvngx.dll");
        return mod;
    }
    if (void* mod = dt_load_library(u"nvngx.dll", nullptr, kLoadLibrarySearchSystem32)) {
        dt_dlss_log(DT_LOG_INFO, "Loaded NGX core via System32: nvngx.dll");
        return mod;
    }
    // 4. Last-resort fallback beside dirttown.exe (local override/proxy).
    if (void* mod = try_load_ngx_in_dir(game_dir, "game directory", false))
        return mod;
    return nullptr;
}

static uint32_t resolve_game_dirs() {
    // Resolve the game directory and plugin directory (supporting both dt_mods\dlss and mods\dlss).
    memset(g_game_dir, 0, sizeof(g_game_dir));
    memset(g_mod_dir, 0, sizeof(g_mod_dir));
    memset(g_legacy_mod_dir, 0, sizeof(g_legacy_mod_dir));
    uint32_t length = dt_module_filename(nullptr, g_game_dir, 1024);
    if (length >= 1024)
        length = 0;
    g_game_dir[length] = 0;
    strip_filename_in_place(g_game_dir);
    length = static_cast<uint32_t>(wstr_len(g_game_dir));
    if (length)
        join_path(g_legacy_mod_dir, 1024, g_game_dir, u"mods\\dlss");
    const char16_t* host_mod_dir = dt_dlss_mod_dir_w();
    if (host_mod_dir && host_mod_dir[0]) {
        wstr_copy(g_mod_dir, 1024, host_mod_dir);
        strip_trailing_sep(g_mod_dir);
    } else if (g_legacy_mod_dir[0]) {
        wstr_copy(g_mod_dir, 1024, g_legacy_mod_dir);
    }
    return length;
}

struct NgxInitOutputs {
    void* params;
    Cleanup destroy;
    Shutdown shutdown;
    bool cancelled;
};

// Shared D3D12 NGX initialization + capability check + AllocateParameters.
// Runs on the background worker thread in async mode, or on the main thread when DT_DLSS_SYNC_INIT=1.
// Returns true iff SuperSampling is ready and out.{params, destroy, shutdown} hold an open NGX session.
static bool run_ngx_device_init(void* device, void* module, uint32_t game_dir_len,
                                const uint32_t* cancel_flag, ProbeResult& result,
                                NgxInitOutputs& out) {
    out = {};
    auto is_cancelled = [&]() -> bool {
        return cancel_flag && __atomic_load_n(cancel_flag, __ATOMIC_ACQUIRE) != 0u;
    };

    using Init = uint32_t(__attribute__((ms_abi)) *)(const char*, uint32_t, const char*,
                                                     const char16_t*, void*, uint32_t, const FeatureInfo*);
    using Caps = uint32_t(__attribute__((ms_abi)) *)(void**);
    using DeviceCaps = uint32_t(__attribute__((ms_abi)) *)(void*, void**);
    const auto init = reinterpret_cast<Init>(dt_get_proc(module, "NVSDK_NGX_D3D12_Init_ProjectID"));
    const auto alloc_params = reinterpret_cast<Caps>(dt_get_proc(module, "NVSDK_NGX_D3D12_AllocateParameters"));
    const auto caps = reinterpret_cast<Caps>(dt_get_proc(module, "NVSDK_NGX_D3D12_GetCapabilityParameters"));
    const auto device_caps = reinterpret_cast<DeviceCaps>(
        dt_get_proc(module, "NVSDK_NGX_D3D12_GetDeviceCapabilityParameters"));
    const auto legacy_params = reinterpret_cast<Caps>(dt_get_proc(module, "NVSDK_NGX_D3D12_GetParameters"));
    const auto destroy = reinterpret_cast<Cleanup>(dt_get_proc(module, "NVSDK_NGX_D3D12_DestroyParameters"));
    const auto shutdown = reinterpret_cast<Shutdown>(dt_get_proc(module, "NVSDK_NGX_D3D12_Shutdown1"));
    const bool has_feature_exports = dt_get_proc(module, "NVSDK_NGX_D3D12_CreateFeature") != nullptr
                                  && dt_get_proc(module, "NVSDK_NGX_D3D12_EvaluateFeature") != nullptr
                                  && dt_get_proc(module, "NVSDK_NGX_D3D12_ReleaseFeature") != nullptr;
    result.stage = 4;
    if (!init || !(device_caps || caps || legacy_params) || !destroy || !shutdown || !has_feature_exports) {
        dt_dlss_log(DT_LOG_ERROR, "NGX probe failed at stage 4: required NVSDK_NGX_D3D12_* exports missing");
        return false;
    }

    constexpr char project[] = "f6154546-9aa4-4737-9008-d822bc5391a4";
    uint32_t path_count = 0;
    if (game_dir_len)
        g_feature_paths[path_count++] = g_game_dir;
    if (g_mod_dir[0])
        g_feature_paths[path_count++] = g_mod_dir;
    if (g_legacy_mod_dir[0] && (!g_mod_dir[0] || !wstr_eq_ci(g_mod_dir, g_legacy_mod_dir)))
        g_feature_paths[path_count++] = g_legacy_mod_dir;
    uint32_t ngx_log_level = 0u;
    char log_env[8]{};
    const uint32_t log_env_len = dt_get_env("DT_DLSS_LOG", log_env, sizeof(log_env));
    if (log_env_len == 1u && log_env[0] == '1')
        ngx_log_level = 2u;
    g_feature_info = {g_feature_paths, path_count, nullptr, log_ngx, ngx_log_level, true};

    // Keep app-data write paths in .bss; try %LOCALAPPDATA%\DirtTown_NGX -> %TEMP% -> game dir
    // so read-only Program Files installs never cause silent NGX init failures.
    const char16_t* app_paths[3] = {nullptr, nullptr, nullptr};
    uint32_t app_path_count = 0;
    memset(g_local_app_dir, 0, sizeof(g_local_app_dir));
    const uint32_t local_len = dt_get_env_w(u"LOCALAPPDATA", g_local_app_dir, 1000);
    if (local_len > 0 && local_len < 1000) {
        g_local_app_dir[local_len] = 0;
        strip_trailing_sep(g_local_app_dir);
        const size_t cur = wstr_len(g_local_app_dir);
        if (cur > 0 && cur + 16 < 1024) {
            wstr_copy(g_local_app_dir + cur, 1024 - cur, u"\\DirtTown_NGX");
            dt_create_dir_w(g_local_app_dir);
            app_paths[app_path_count++] = g_local_app_dir;
        }
    }
    memset(g_temp_dir, 0, sizeof(g_temp_dir));
    const uint32_t tlen = dt_get_env_w(u"TEMP", g_temp_dir, 1024);
    if (tlen > 0 && tlen < 1024) {
        g_temp_dir[tlen] = 0;
        strip_trailing_sep(g_temp_dir);
        app_paths[app_path_count++] = g_temp_dir;
    }
    app_paths[app_path_count++] = game_dir_len ? g_game_dir : u".";

    dt_debug_string("Dirt Town NGX probe: initializing D3D12");
    result.initialize_result = 0;
    const uint32_t api_versions[2] = {ngx_api, ngx_api_v14};
    for (unsigned v = 0; v < 2 && result.initialize_result != ngx_success; ++v) {
        const uint32_t api_ver = api_versions[v];
        if (v > 0 && result.initialize_result != ngx_fail_out_of_date
            && result.initialize_result != ngx_fail_invalid_param
            && result.initialize_result != ngx_fail_not_implemented) {
            break;
        }
        for (uint32_t p = 0; p < app_path_count; ++p) {
            if (is_cancelled()) {
                out.cancelled = true;
                return false;
            }
            result.initialize_result = init(project, 0, "0.1.0", app_paths[p], device, api_ver, &g_feature_info);
            if (result.initialize_result == ngx_success)
                break;
        }
    }
    result.stage = 5;
    if (result.initialize_result != ngx_success) {
        buf_reset();
        buf_append("NGX probe failed at stage 5: NVSDK_NGX_D3D12_Init_ProjectID returned ");
        buf_append_hex32(result.initialize_result);
        buf_append(" (");
        buf_append(ngx_rc_name(result.initialize_result));
        buf_append(")");
        dt_dlss_log(DT_LOG_ERROR, g_log_buf);
        return false;
    }

    if (is_cancelled()) {
        uint32_t remaining = 0;
        result.shutdown_result = shutdown(device, &remaining);
        out.cancelled = true;
        return false;
    }

    dt_debug_string(device_caps ? "Dirt Town NGX probe: reading device capability parameters"
                                : "Dirt Town NGX probe: reading global capability parameters");
    void* params = nullptr;
    bool should_destroy = true;
    result.capabilities_result = device_caps ? device_caps(device, &params) : (caps ? caps(&params) : 0);
    if ((result.capabilities_result != ngx_success || !params) && device_caps && caps) {
        if (params) {
            destroy(params);
            params = nullptr;
        }
        result.capabilities_result = caps(&params);
    }
    if ((result.capabilities_result != ngx_success || !params) && legacy_params) {
        if (params) {
            destroy(params);
            params = nullptr;
        }
        result.capabilities_result = legacy_params(&params);
        should_destroy = false;
    }
    result.stage = 6;
    if (result.capabilities_result == ngx_success && params) {
        // Slot 11 = Get(int*), slot 12 = Get(unsigned int*) in MSVC NVSDK_NGX_Parameter vtable.
        using GetInt = uint32_t(__attribute__((ms_abi)) *)(void*, const char*, int32_t*);
        using GetUint = uint32_t(__attribute__((ms_abi)) *)(void*, const char*, uint32_t*);
        const auto get_int = native_method<GetInt>(params, 11);
        const auto get_uint = native_method<GetUint>(params, 12);
        result.availability_result = get_int(params, "SuperSampling.Available", &result.available);
        result.driver_result = get_int(params, "SuperSampling.NeedsUpdatedDriver", &result.needs_driver);
#ifdef DT_PRESENT_NGX
        if (result.availability_result == ngx_success && result.driver_result == ngx_success
            && result.available == 1 && result.needs_driver == 0) {
            if (is_cancelled()) {
                if (should_destroy)
                    destroy(params);
                uint32_t remaining = 0;
                result.shutdown_result = shutdown(device, &remaining);
                out.cancelled = true;
                return false;
            }
            void* session_params = nullptr;
            bool session_should_destroy = false;
            if (alloc_params && alloc_params(&session_params) == ngx_success && session_params) {
                session_should_destroy = true;
            } else {
                session_params = params;
                session_should_destroy = should_destroy;
            }
            if (session_params != params && params && should_destroy)
                destroy(params);
            out.params = session_params;
            out.destroy = session_should_destroy ? destroy : nullptr;
            out.shutdown = shutdown;
            result.stage = 8;
            return true;
        }
#endif
        uint32_t min_major = 0, min_minor = 0;
        const uint32_t major_rc = get_uint(params, "SuperSampling.MinDriverVersionMajor", &min_major);
        const uint32_t minor_rc = get_uint(params, "SuperSampling.MinDriverVersionMinor", &min_minor);
        int32_t feat_init_rc = -1;
        const uint32_t init_rc = get_int(params, "SuperSampling.FeatureInitResult", &feat_init_rc);

        buf_reset();
        buf_append("NGX probe failed at stage 7: SuperSampling.Available=");
        buf_append_i32(result.available);
        buf_append(" (rc=");
        buf_append_hex32(result.availability_result);
        buf_append("), NeedsUpdatedDriver=");
        buf_append_i32(result.needs_driver);
        buf_append(" (rc=");
        buf_append_hex32(result.driver_result);
        buf_append(")");
        if (major_rc == ngx_success && minor_rc == ngx_success && (min_major || min_minor)) {
            buf_append(", MinDriver=");
            buf_append_i32(static_cast<int32_t>(min_major));
            buf_append(".");
            buf_append_i32(static_cast<int32_t>(min_minor));
        }
        if (init_rc == ngx_success) {
            buf_append(", FeatureInitResult=");
            buf_append_hex32(static_cast<uint32_t>(feat_init_rc));
        }
        buf_append(". Ensure RTX GPU/driver supports DLSS and nvngx_dlss.dll (310.9.16 x64) is next to dirttown.exe or in mods\\dlss\\.");
        dt_dlss_log(DT_LOG_WARN, g_log_buf);
        result.stage = 7;
    } else {
        buf_reset();
        buf_append("NGX probe failed at stage 6: GetCapabilityParameters returned ");
        buf_append_hex32(result.capabilities_result);
        buf_append(" (");
        buf_append(ngx_rc_name(result.capabilities_result));
        buf_append(")");
        dt_dlss_log(DT_LOG_ERROR, g_log_buf);
    }
    if (params && should_destroy)
        destroy(params);
    uint32_t remaining_clients = 0;
    result.shutdown_result = shutdown(device, &remaining_clients);
    dt_debug_string("Dirt Town NGX probe: shut down");
    return false;
}

GAME_ABI void dt_probe_ngx(void* sdl_device, void* command, void* color, void* depth, void* motion,
                          [[maybe_unused]] const float* jitter) {
    auto& result = dt_ngx_status;
    if (sdl_device == result.device)
        return;
    result = {};
    result.device = sdl_device;
    result.stage = 1;
    result.available = result.needs_driver = -1;
    dt_debug_string("Dirt Town NGX probe: checking native command list");

    void* native = d3d12::list_for_sdl_device(command, sdl_device);
    if (!native) {
        dt_dlss_log(DT_LOG_WARN, "NGX probe failed at stage 1: D3D12 command list not found");
        return;
    }
    void* device = child_device(native);
    if (!device) {
        dt_dlss_log(DT_LOG_WARN, "NGX probe failed at stage 1: ID3D12Device query failed");
        release(native);
        return;
    }
    result.native_interfaces = 1 | (same_device(color, device) << 1)
                                 | (same_device(depth, device) << 2)
                                 | (same_device(motion, device) << 3);
    result.stage = 2;
    if (result.native_interfaces != 15) {
        dt_dlss_log(DT_LOG_WARN, "NGX probe failed at stage 2: D3D12 texture device mismatch");
        release(native);
        release(device);
        return;
    }

    const uint32_t length = resolve_game_dirs();
    dt_debug_string("Dirt Town NGX probe: native D3D12 inputs verified");
    preflight_feature_dll(g_game_dir, g_mod_dir, g_legacy_mod_dir, g_feature_dll_path, 1024, false, nullptr);
    void* module = load_ngx_core_library(g_game_dir);
    result.stage = 3;
    if (!module) {
        dt_dlss_log(DT_LOG_ERROR,
                    "NGX probe failed at stage 3: could not load _nvngx.dll or nvngx.dll "
                    "(checked NGXCore registry, D3DKMT DriverStore, System32, and game directory)");
        release(native);
        release(device);
        return;
    }

    NgxInitOutputs out{};
    if (run_ngx_device_init(device, module, length, nullptr, result, out)) {
#ifdef DT_PRESENT_NGX
        if (take_ngx_session(device, module, nullptr, out.params, out.destroy, out.shutdown)) {
            dt_dlss_log(DT_LOG_INFO, "NGX D3D12 SuperSampling ready (sync init; DLSS/DLAA available)");
            release(native);
            return;
        }
#endif
        if (out.params && out.destroy)
            out.destroy(out.params);
        uint32_t remaining_clients = 0;
        if (out.shutdown)
            out.shutdown(device, &remaining_clients);
    }
    dt_free_library(module);
    release(native);
    release(device);
}
}

#ifdef DT_PRESENT_NGX
namespace {

uint32_t __stdcall ngx_async_worker_proc(void*) {
    auto release_pending_device = []() {
        void* sdl_dev = nullptr;
        void* d3d12_dev = nullptr;
        if (g_async.claim_submitted_device(sdl_dev, d3d12_dev) && d3d12_dev)
            release(d3d12_dev);
    };

    // Phase 1: resolve paths, preflight + page-warm nvngx_dlss.dll, load _nvngx.dll + nvngx_dlss.dll
    // in parallel with Dirt Town's startup audio/shader loading.
    const uint32_t game_dir_len = resolve_game_dirs();
    preflight_feature_dll(g_game_dir, g_mod_dir, g_legacy_mod_dir, g_feature_dll_path, 1024, true, &g_async.cancel);
    if (g_async.is_cancelled()) {
        release_pending_device();
        g_async.worker_publish_cancelled();
        return 0u;
    }

    void* core_module = load_ngx_core_library(g_game_dir);
    if (!core_module) {
        g_pending = {};
        g_pending.status.stage = 3;
        g_pending.status.available = g_pending.status.needs_driver = -1;
        dt_dlss_log(DT_LOG_ERROR,
                    "NGX async preload failed at stage 3: could not load _nvngx.dll or nvngx.dll "
                    "(checked NGXCore registry, D3DKMT DriverStore, System32, and game directory)");
        release_pending_device();
        g_async.worker_publish_failed();
        return 0u;
    }

    if (g_async.is_cancelled()) {
        dt_free_library(core_module);
        release_pending_device();
        g_async.worker_publish_cancelled();
        return 0u;
    }

    // Preload 56+ MiB nvngx_dlss.dll on the worker thread so NGX Init_ProjectID hits an already-mapped image.
    void* feature_module = nullptr;
    if (g_feature_dll_path[0] != 0) {
        const uint32_t flags = wstr_is_abs(g_feature_dll_path) ? kLoadWithAlteredSearchPath : 0u;
        feature_module = dt_load_library(g_feature_dll_path, nullptr, flags);
    }

    if (g_async.is_cancelled()) {
        if (feature_module)
            dt_free_library(feature_module);
        dt_free_library(core_module);
        release_pending_device();
        g_async.worker_publish_cancelled();
        return 0u;
    }

    g_async.worker_mark_preload_ready();
    dt_dlss_log(DT_LOG_INFO,
                feature_module
                    ? "NGX background preload ready (_nvngx.dll + nvngx_dlss.dll warmed off main thread)"
                    : "NGX background preload ready (_nvngx.dll loaded off main thread)");

    // Wait for main thread to hand off an AddRef'd ID3D12Device* (or cancel on shutdown).
    void* sdl_dev = nullptr;
    void* d3d12_dev = nullptr;
    for (;;) {
        if (g_async.is_cancelled()) {
            if (feature_module)
                dt_free_library(feature_module);
            dt_free_library(core_module);
            release_pending_device();
            g_async.worker_publish_cancelled();
            return 0u;
        }
        if (g_async.claim_submitted_device(sdl_dev, d3d12_dev))
            break;
        dt_wait_object(g_async_event, 0xFFFFFFFFu);
    }

    // Phase 2: NVSDK_NGX_D3D12_Init_ProjectID + capability parameters + AllocateParameters off main thread.
    if (!g_async.worker_begin_init()) {
        release(d3d12_dev);
        if (feature_module)
            dt_free_library(feature_module);
        dt_free_library(core_module);
        g_async.worker_publish_cancelled();
        return 0u;
    }

    ProbeResult status{};
    status.device = sdl_dev;
    status.native_interfaces = 1u;
    status.stage = 3u;
    status.available = status.needs_driver = -1;

    NgxInitOutputs out{};
    if (run_ngx_device_init(d3d12_dev, core_module, game_dir_len, &g_async.cancel, status, out)) {
        if (g_async.is_cancelled()) {
            if (out.params && out.destroy)
                out.destroy(out.params);
            uint32_t remaining = 0;
            if (out.shutdown)
                out.shutdown(d3d12_dev, &remaining);
            release(d3d12_dev);
            if (feature_module)
                dt_free_library(feature_module);
            dt_free_library(core_module);
            g_async.worker_publish_cancelled();
            return 0u;
        }
        g_pending.sdl_device = sdl_dev;
        g_pending.d3d12_device = d3d12_dev;
        g_pending.core_module = core_module;
        g_pending.feature_module = feature_module;
        g_pending.params = out.params;
        g_pending.destroy = out.destroy;
        g_pending.shutdown = out.shutdown;
        g_pending.status = status;
        dt_dlss_log(DT_LOG_INFO, "NGX D3D12 SuperSampling ready (async init complete; DLSS/DLAA available)");
        g_async.worker_publish_ready();
        return 0u;
    }

    release(d3d12_dev);
    if (feature_module)
        dt_free_library(feature_module);
    dt_free_library(core_module);
    if (out.cancelled || g_async.is_cancelled()) {
        g_async.worker_publish_cancelled();
    } else {
        g_pending = {};
        g_pending.status = status;
        g_async.worker_publish_failed();
    }
    return 0u;
}

void reap_finished_worker_nonblocking() {
    if (g_async_thread && dt_wait_object(g_async_thread, 0u) == 0u) {
        dt_close_handle(g_async_thread);
        g_async_thread = nullptr;
        if (g_async_event) {
            dt_close_handle(g_async_event);
            g_async_event = nullptr;
        }
        void* leftover_sdl = nullptr;
        void* leftover_d3d = nullptr;
        if (g_async.claim_submitted_device(leftover_sdl, leftover_d3d) && leftover_d3d)
            release(leftover_d3d);
    }
}

} // namespace

bool dt_ngx_sync_init_requested() {
    static uint8_t s_checked = 0u;
    static uint8_t s_sync = 0u;
    if (!s_checked) {
        s_checked = 1u;
        char env[16]{};
        const uint32_t len = dt_get_env("DT_DLSS_SYNC_INIT", env, sizeof(env));
        if (len > 0u && len < sizeof(env) && dt_dlss::env_token_is_truthy(env, len))
            s_sync = 1u;
    }
    return s_sync != 0u;
}

bool dt_ngx_settings_disable_upscaler() {
    memset(g_peek_appdata, 0, sizeof(g_peek_appdata));
    const uint32_t n = dt_get_env_w(u"APPDATA", g_peek_appdata, 500u);
    if (n == 0u || n >= 500u)
        return false;
    g_peek_appdata[n] = 0;
    if (!join_path(g_peek_path, 640u, g_peek_appdata, u"Dirt Town\\settings.machine.toml"))
        return false;
    const void* kInvalidHandle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
    void* fh = dt_create_file_read_w(g_peek_path);
    if (!fh || fh == kInvalidHandle)
        return false;
    uint32_t got = 0u;
    memset(g_peek_toml, 0, sizeof(g_peek_toml));
    dt_read_file(fh, g_peek_toml, static_cast<uint32_t>(sizeof(g_peek_toml) - 1u), &got);
    dt_close_handle(fh);
    return got > 0u && dt_dlss::toml_disables_upscaler(g_peek_toml, got);
}

void dt_ngx_start_preload() {
    if (dt_ngx_sync_init_requested())
        return;
    if (!g_async.try_begin_preload())
        return;
    g_pending = {};
    if (!g_async_event)
        g_async_event = dt_create_event(0, 0);
    if (!g_async_event) {
        g_async.abort_begin_preload();
        return;
    }
    g_async_thread = dt_create_thread(&ngx_async_worker_proc, nullptr);
    if (!g_async_thread) {
        dt_close_handle(g_async_event);
        g_async_event = nullptr;
        g_async.abort_begin_preload();
        dt_dlss_log(DT_LOG_WARN, "Could not spawn NGX preload thread; will fall back to sync init");
    }
}

void dt_ngx_kick_async_init(void* sdl_device, void* command) {
    if (!sdl_device || !command || dt_ngx_sync_init_requested())
        return;
    const auto phase = g_async.current_phase();
    if (phase == dt_dlss::kNgxPhaseReady || phase == dt_dlss::kNgxPhaseFailed
        || phase == dt_dlss::kNgxPhaseIniting) {
        return;
    }
    if (phase == dt_dlss::kNgxPhaseIdle)
        dt_ngx_start_preload();
    const auto active_phase = g_async.current_phase();
    if (active_phase != dt_dlss::kNgxPhasePreloading && active_phase != dt_dlss::kNgxPhasePreloadReady)
        return;
    // Fast-path skip if we already handed off a device for this async run.
    if (__atomic_load_n(&g_async.device_submitted, __ATOMIC_ACQUIRE) != 0u)
        return;
    void* native = d3d12::list_for_sdl_device(command, sdl_device);
    if (!native)
        return;
    void* d3d12_dev = child_device(native);
    release(native);
    if (!d3d12_dev)
        return;
    if (g_async.try_submit_device(sdl_device, d3d12_dev)) {
        if (g_async_event)
            dt_set_event(g_async_event);
    } else {
        release(d3d12_dev);
    }
}

dt_dlss::NgxOpenStatus dt_ngx_poll_async_open(void* sdl_device, void* command,
                                              void* color, void* depth, void* motion) {
    if (dt_ngx_sync_init_requested()) {
        dt_probe_ngx(sdl_device, command, color, depth, motion, dt_view_history.jitter);
        return (dt_ngx_status.stage == 8u) ? dt_dlss::kNgxOpenReady : dt_dlss::kNgxOpenFailed;
    }

    auto phase = g_async.current_phase();
    if (phase == dt_dlss::kNgxPhaseIdle) {
        dt_ngx_start_preload();
        phase = g_async.current_phase();
        // If thread creation failed, fall back cleanly to synchronous probe.
        if (phase == dt_dlss::kNgxPhaseIdle) {
            dt_probe_ngx(sdl_device, command, color, depth, motion, dt_view_history.jitter);
            return (dt_ngx_status.stage == 8u) ? dt_dlss::kNgxOpenReady : dt_dlss::kNgxOpenFailed;
        }
    }

    if (phase == dt_dlss::kNgxPhasePreloading || phase == dt_dlss::kNgxPhasePreloadReady) {
        dt_ngx_kick_async_init(sdl_device, command);
        phase = g_async.current_phase();
    }

    if (phase == dt_dlss::kNgxPhaseFailed) {
        reap_finished_worker_nonblocking();
        if (dt_ngx_status.device != sdl_device) {
            dt_ngx_status = g_pending.status;
            dt_ngx_status.device = sdl_device;
        }
        return dt_dlss::kNgxOpenFailed;
    }

    if (phase != dt_dlss::kNgxPhaseReady)
        return dt_dlss::kNgxOpenPending;

    // Worker published a complete D3D12 NGX session! Adopt it once on the main render thread.
    if (!g_async.try_adopt_ready_session())
        return dt_dlss::kNgxOpenFailed;

    reap_finished_worker_nonblocking();
    dt_ngx_status = g_pending.status;
    dt_ngx_status.device = sdl_device;

    const bool dev_match = (g_pending.sdl_device == sdl_device) && g_pending.d3d12_device
                        && same_device(color, g_pending.d3d12_device)
                        && same_device(depth, g_pending.d3d12_device)
                        && same_device(motion, g_pending.d3d12_device);
    dt_ngx_status.native_interfaces = 1u
        | (static_cast<uint32_t>(same_device(color, g_pending.d3d12_device)) << 1)
        | (static_cast<uint32_t>(same_device(depth, g_pending.d3d12_device)) << 2)
        | (static_cast<uint32_t>(same_device(motion, g_pending.d3d12_device)) << 3);

    if (dev_match && take_ngx_session(g_pending.d3d12_device, g_pending.core_module,
                                      g_pending.feature_module, g_pending.params,
                                      g_pending.destroy, g_pending.shutdown)) {
        g_pending = {};
        return dt_dlss::kNgxOpenReady;
    }

    dt_dlss_log(DT_LOG_WARN, "NGX async adopt failed: D3D12 texture device mismatch or export error");
    if (g_pending.params && g_pending.destroy)
        g_pending.destroy(g_pending.params);
    if (g_pending.shutdown && g_pending.d3d12_device) {
        uint32_t clients = 0u;
        g_pending.shutdown(g_pending.d3d12_device, &clients);
    }
    if (g_pending.d3d12_device)
        release(g_pending.d3d12_device);
    if (g_pending.feature_module)
        dt_free_library(g_pending.feature_module);
    if (g_pending.core_module)
        dt_free_library(g_pending.core_module);
    g_pending = {};
    dt_ngx_status.stage = 2u;
    g_async.worker_publish_failed();
    return dt_dlss::kNgxOpenFailed;
}

void dt_ngx_shutdown_async() {
    g_async.request_cancel();
    if (g_async_event)
        dt_set_event(g_async_event);
    if (g_async_thread) {
        dt_wait_object(g_async_thread, 0xFFFFFFFFu);
        dt_close_handle(g_async_thread);
        g_async_thread = nullptr;
    }
    if (g_async_event) {
        dt_close_handle(g_async_event);
        g_async_event = nullptr;
    }
    void* leftover_sdl = nullptr;
    void* leftover_d3d = nullptr;
    if (g_async.claim_submitted_device(leftover_sdl, leftover_d3d) && leftover_d3d)
        release(leftover_d3d);
    if (g_async.current_phase() == dt_dlss::kNgxPhaseReady && !g_async.is_session_adopted()) {
        if (g_pending.params && g_pending.destroy)
            g_pending.destroy(g_pending.params);
        if (g_pending.shutdown && g_pending.d3d12_device) {
            uint32_t clients = 0u;
            g_pending.shutdown(g_pending.d3d12_device, &clients);
        }
        if (g_pending.d3d12_device)
            release(g_pending.d3d12_device);
        if (g_pending.feature_module)
            dt_free_library(g_pending.feature_module);
        if (g_pending.core_module)
            dt_free_library(g_pending.core_module);
    }
    g_pending = {};
    g_async.reset();
}

void clear_ngx_probe(void* sdl_device) {
    if (dt_ngx_status.device == sdl_device)
        dt_ngx_status = {};
}
#endif
