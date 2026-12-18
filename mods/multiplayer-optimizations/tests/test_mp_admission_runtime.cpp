// Executes the actual plugin initialization and isolated admission instructions.
// The stock executable is mapped as data only; no game imports or entry point run.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "dt_mod_api.h"

namespace {
struct Jump { uint32_t rva; void* entry; void** next; };
std::vector<Jump> jumps;
std::vector<uint8_t> image;
unsigned patch_calls, hook_calls, writes;
uint32_t failing_rva;
std::string last_error;

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }
void require(bool ok, const std::string& message) { if (!ok) fail(message); }

template <class T> T read(const std::vector<uint8_t>& bytes, size_t at) {
    require(at <= bytes.size() && sizeof(T) <= bytes.size() - at, "truncated PE");
    T value{};
    std::memcpy(&value, bytes.data() + at, sizeof(value));
    return value;
}

std::vector<uint8_t> map_fixture(const char* path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    require(input.good(), "cannot open fixture");
    const auto size = input.tellg();
    require(size > 0 && size < 128 * 1024 * 1024, "invalid fixture size");
    std::vector<uint8_t> raw(static_cast<size_t>(size));
    input.seekg(0);
    require(bool(input.read(reinterpret_cast<char*>(raw.data()), size)), "cannot read fixture");
    require(read<uint16_t>(raw, 0) == IMAGE_DOS_SIGNATURE, "not MZ");
    const auto pe = read<uint32_t>(raw, 0x3c);
    require(read<uint32_t>(raw, pe) == IMAGE_NT_SIGNATURE, "not PE");
    const auto coff = read<IMAGE_FILE_HEADER>(raw, pe + 4);
    require(coff.Machine == IMAGE_FILE_MACHINE_AMD64, "not Win64");
    const auto opt = read<IMAGE_OPTIONAL_HEADER64>(raw, pe + 4 + sizeof(coff));
    require(opt.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC, "not PE32+");
    require(opt.SizeOfImage && opt.SizeOfImage < 128 * 1024 * 1024, "invalid image size");
    std::vector<uint8_t> mapped(opt.SizeOfImage);
    require(opt.SizeOfHeaders <= raw.size() && opt.SizeOfHeaders <= mapped.size(), "invalid headers");
    std::copy_n(raw.begin(), opt.SizeOfHeaders, mapped.begin());
    const size_t sections = pe + 4 + sizeof(coff) + coff.SizeOfOptionalHeader;
    for (unsigned i = 0; i < coff.NumberOfSections; ++i) {
        const auto s = read<IMAGE_SECTION_HEADER>(raw, sections + i * sizeof(IMAGE_SECTION_HEADER));
        require(s.PointerToRawData <= raw.size() && s.SizeOfRawData <= raw.size() - s.PointerToRawData,
                "invalid section file range");
        require(s.VirtualAddress <= mapped.size() && s.SizeOfRawData <= mapped.size() - s.VirtualAddress,
                "invalid section image range");
        std::copy_n(raw.begin() + s.PointerToRawData, s.SizeOfRawData, mapped.begin() + s.VirtualAddress);
    }
    return mapped;
}

uint8_t* at(uint32_t rva, size_t count = 1) {
    if (rva > image.size() || count > image.size() - rva) return nullptr;
    return image.data() + rva;
}
struct TestVec { uint8_t* begin; uint8_t* end; uint8_t* cap; };
using GhostSerializer = void (*)(const void*, TestVec*);
GhostSerializer ghost_serializer = nullptr;
uint32_t deflate_rva, ghost_call;
bool span_abi, payload_ok;

void capture_span(TestVec** out, const uint8_t* src, size_t count) {
    constexpr uint8_t expected[] = {2,0,1,9,2,10,3,11,4,12,5,13,6,14,7,15,8,16};
    payload_ok = count == sizeof(expected) && src && !std::memcmp(src, expected, count)
        && out && *out && (*out)->end == (*out)->begin + 28 && (*out)->begin[0] == 0x0B;
}
uint64_t capture_vectors(TestVec** writer, TestVec* out, const TestVec* input) {
    if (writer && *writer == out && input)
        capture_span(writer, input->begin, static_cast<size_t>(input->end - input->begin));
    return 0;
}
void* resolve(uint32_t rva) {
    if (rva == deflate_rva)
        return span_abi ? reinterpret_cast<void*>(&capture_span) : reinterpret_cast<void*>(&capture_vectors);
    return at(rva);
}
void check_ghost_deflater() {
    require(ghost_serializer != nullptr, "missing ghost serializer");
    uint8_t grains[16];
    for (size_t i = 0; i < sizeof(grains); ++i) grains[i] = static_cast<uint8_t>(i + 1);
    struct { uint8_t header[0x20]; TestVec data; } msg{{}, {grains, grains + 16, grains + 16}};
    uint8_t storage[2048]{};
    TestVec out{storage, storage, storage + sizeof(storage)};
    ghost_serializer(&msg, &out);
    require(payload_ok, "ghost compressor ABI or transposed payload mismatch");
    std::printf("GHOST deflate=%s wire_header=28 payload=18\n", span_abi ? "span" : "vectors");
}
void log_message(uint32_t level, const char* tag, const char* message) {
    if (level == DT_LOG_ERROR) last_error = std::string(tag ? tag : "") + ": " + (message ? message : "");
}
uint32_t mismatch(uint32_t rva) {
    failing_rva = rva;
    return DT_MOD_ERR_BYTES_MISMATCH;
}
uint32_t patch_bytes(uint32_t rva, const uint8_t* before, const uint8_t* after, size_t count) {
    ++patch_calls;
    auto* target = at(rva, count);
    if (!target || !before || !after || !count) return mismatch(rva);
    if (!std::memcmp(target, after, count)) return DT_MOD_OK;
    if (std::memcmp(target, before, count)) return mismatch(rva);
    std::memcpy(target, after, count);
    ++writes;
    return DT_MOD_OK;
}
uint32_t hook_jump(uint32_t rva, const uint8_t* expected, size_t count, void* replacement, void** next) {
    ++hook_calls;
    auto* target = at(rva, count);
    if (!target || !expected || !replacement || count < 5 || std::memcmp(target, expected, count))
        return mismatch(rva);
    jumps.push_back({rva, replacement, next});
    if (next) *next = target + count;
    return DT_MOD_OK;
}
uint32_t hook_call(uint32_t rva, uint32_t expected_target, void* replacement, void** original) {
    ++hook_calls;
    auto* target = at(rva, 5);
    if (!target || !replacement || (target[0] != 0xe8 && target[0] != 0xe9)) return mismatch(rva);
    int32_t displacement;
    std::memcpy(&displacement, target + 1, 4);
    if (int64_t(rva) + 5 + displacement != expected_target) return mismatch(rva);
    if (rva == ghost_call) ghost_serializer = reinterpret_cast<GhostSerializer>(replacement);
    if (original) *original = at(expected_target);
    return DT_MOD_OK;
}
uint32_t unexpected_thunk(uint32_t, uint32_t, void*, void**) {
    fail("unexpected thunk callback in multiplayer plugin");
}

struct SlotHooks {
    uint32_t write, duplicate, clear, read1, read2, roster, hold_write, hold_read, avatar;
    uint32_t ids_offset, hold_offset, avatar_offset;
};

struct LeafRegisters {
    uint64_t rax = 0, rbx = 0, rcx = 0, rdx = 0, rsi = 0, rdi = 0, rbp = 0;
    uint64_t r9 = 0, r12 = 0, r13 = 0, r14 = 0, local = 0, equal = 0;
};

__attribute__((naked)) void return_to_test() { __asm__("ret"); }

// Exercise only the DLL's leaf slot hooks. The two unused scratch registers
// hold the test state and target. No stock code or external calls are reachable.
void invoke_slot_hook(uint32_t rva, LeafRegisters& regs) {
    auto site = std::find_if(jumps.begin(), jumps.end(), [rva](const Jump& item) { return item.rva == rva; });
    require(site != jumps.end() && site->next, "missing slot hook");
    void* continuation = *site->next;
    *site->next = reinterpret_cast<void*>(&return_to_test);
    register LeafRegisters* state __asm__("r10") = &regs;
    register void* entry __asm__("r11") = site->entry;
    __asm__ volatile(
        "pushq %%rbp\n\t"
        "movq 0(%%r10), %%rax\n\t"
        "movq 8(%%r10), %%rbx\n\t"
        "movq 16(%%r10), %%rcx\n\t"
        "movq 24(%%r10), %%rdx\n\t"
        "movq 32(%%r10), %%rsi\n\t"
        "movq 40(%%r10), %%rdi\n\t"
        "movq 48(%%r10), %%rbp\n\t"
        "movq 56(%%r10), %%r9\n\t"
        "movq 64(%%r10), %%r12\n\t"
        "movq 72(%%r10), %%r13\n\t"
        "movq 80(%%r10), %%r14\n\t"
        "cmpq $1, 88(%%r10)\n\t"
        "call *%%r11\n\t"
        "sete 96(%%r10)\n\t"
        "movq %%rax, 0(%%r10)\n\t"
        "movq %%rbx, 8(%%r10)\n\t"
        "movq %%rsi, 32(%%r10)\n\t"
        "movq %%rdi, 40(%%r10)\n\t"
        "movq %%rbp, 48(%%r10)\n\t"
        "movq %%r13, 72(%%r10)\n\t"
        "popq %%rbp\n\t"
        : "+r"(state), "+r"(entry)
        :
        : "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r12", "r13", "r14", "cc", "memory");
    *site->next = continuation;
}

void check_slot_banks(const std::string& build) {
    const bool is_27489676 = (build == "27489676");
    const bool is_27427751 = (build == "27427751");
    const bool uses_rsi_avatar = is_27489676 || is_27427751;
    const bool staging3 = uses_rsi_avatar || (build == "27397682");
    const auto sites = is_27489676
        ? SlotHooks{0xC4A421,0xC49B56,0xC3C331,0xD7134A,0x10F7252,0x10F705E,0xC4CBD8,0x1049750,0x1009E02,
                    0x15C50,0x10E10,0x120A0}
        : is_27427751
        ? SlotHooks{0xC3FD61,0xC3F496,0xC31C71,0xD6594A,0x10E4C52,0x10E4A5E,0xC42518,0x1038290,0xFF88AA,
                    0x15BB0,0x10DD0,0x12048}
        : staging3
        ? SlotHooks{0xC305A1,0xC2FCD6,0xC224B1,0xD560CA,0x10D0252,0x10D005E,0xC32B8B,0x1023C90,0xFE4B2C,
                    0x159F0,0x10CB0,0x11EE0}
        : SlotHooks{0xBC9A5D,0xBC9880,0xBBBE0D,0xCEC19B,0xCED558,0xCF3BBD,0xBCAE18,0xFA6890,0xF68616,
                    0x158B0,0x10BF0,0x11DB0};
    std::vector<uint8_t> world(0x18000, 0x5a);
    auto expected = world;
    const auto base = reinterpret_cast<uintptr_t>(world.data());
    auto id = [](uint64_t slot) { return 0x200000001ULL + slot; };
    for (uint64_t slot = 0; slot <= 16; ++slot) {
        LeafRegisters regs;
        regs.rax = slot;
        regs.r13 = base;
        regs.rdi = id(slot);
        invoke_slot_hook(sites.write, regs);
        regs.rcx = 0x200u;
        regs.rdx = slot + 1;
        invoke_slot_hook(sites.hold_write, regs);
        if (slot < 8) {
            const uint64_t identity = id(slot), hold = (0x200ULL << 32) + slot + 1;
            std::memcpy(expected.data() + sites.ids_offset + slot * 8, &identity, 8);
            std::memcpy(expected.data() + sites.hold_offset + slot * 8, &hold, 8);
        }
        require(world == expected, "slot wrote outside the native Steam ID or hold bank");
    }
    uint64_t first_high_roster = 0;
    for (uint64_t slot = 0; slot < 16; ++slot) {
        LeafRegisters regs;
        regs.r13 = base;
        regs.r9 = slot;
        regs.rdi = id(slot);
        invoke_slot_hook(sites.duplicate, regs);
        require(regs.equal, "duplicate peer missed");
        ++regs.rdi;
        invoke_slot_hook(sites.duplicate, regs);
        require(!regs.equal, "different peer marked duplicate");
        regs.rax = slot;
        regs.rcx = base;
        invoke_slot_hook(sites.read1, regs);
        require((staging3 ? regs.rsi : regs.rbx) == id(slot), "incorrect first Steam ID read");
        regs.rbx = regs.rsi = base;
        regs.r12 = slot;
        invoke_slot_hook(sites.read2, regs);
        require(regs.r13 == id(slot), "incorrect second Steam ID read");
        regs.rsi = slot;
        regs.rdi = base;
        invoke_slot_hook(sites.hold_read, regs);
        require(regs.r13 == (0x200ULL << 32) + slot + 1, "hold pair did not round-trip");

        regs.rsi = base;
        regs.rbx = regs.rcx = slot;
        regs.rdx = slot * 0x30;
        regs.rax = staging3 ? regs.rdx : base;
        regs.rbp = base;
        invoke_slot_hook(sites.roster, regs);
        const uint64_t tree = staging3 ? regs.rbp : regs.rax;
        if (slot == 8) {
            first_high_roster = tree;
            require(tree && (tree < base || tree >= base + world.size()), "high roster overlaps World");
        }
        require(tree == (slot < 8 ? base + sites.ids_offset + 64 + slot * 0x30
                                  : first_high_roster + (slot - 8) * 0x30), "wrong roster bank");
        regs.local = 1;
        regs.rax = regs.rbp = base;
        invoke_slot_hook(sites.roster, regs);
        require((staging3 ? regs.rbp : regs.rax) == base, "local roster lost");
        regs.r12 = regs.rbp = base;
        regs.rbx = slot;
        invoke_slot_hook(sites.clear, regs);
        regs.rax = slot;
        regs.rcx = base;
        invoke_slot_hook(sites.read1, regs);
        require((staging3 ? regs.rsi : regs.rbx) == 0, "disconnected peer still present");
    }
    LeafRegisters avatar;
    (uses_rsi_avatar ? avatar.rsi : avatar.rbx) = 8;
    (staging3 ? avatar.r14 : avatar.r12) = base;
    invoke_slot_hook(sites.avatar, avatar);
    require(avatar.rdi == base + sites.avatar_offset, "avatar descriptor did not wrap");
    std::puts("SLOT_BANKS ids=16 duplicate=16 clear=16 hold=16 roster=16 avatar_wrap=ok");
}

struct ExecutableGuard {
    using Fn = uint32_t (*)(uint32_t);
    uint8_t* memory = nullptr;
    // Keep stock comparison and conditional branch, relocate only its destination
    // to two local boolean-return blocks. Preserve Win64 nonvolatile RSI.
    ExecutableGuard(const uint8_t* stock, bool welcome, bool v02) {
        const uint8_t welcome_prefix[] = {0x56, 0x89, 0xce}; // push rsi; mov esi, ecx
        const uint8_t host_prefix[] = {0x56, 0x41, 0x89, 0xc8}; // push rsi; mov r8d, ecx
        const uint8_t suffix[] = {0xb8,1,0,0,0,0x5e,0xc3,0x31,0xc0,0x5e,0xc3};
        // Public 27366926 and Staging 3 pass the assigned slot in r9d on welcome.
        // On the host, r10d is the candidate slot and sil selects the capacity check.
        const uint8_t v02_welcome[] = {0x56, 0x41, 0x89, 0xc9};
        const uint8_t v02_host[] = {0x56, 0x41, 0x89, 0xca, 0xbe, 1, 0, 0, 0};
        const auto* prefix = v02 ? (welcome ? v02_welcome : v02_host) : (welcome ? welcome_prefix : host_prefix);
        const size_t plen = v02 ? (welcome ? sizeof(v02_welcome) : sizeof(v02_host))
                                : (welcome ? sizeof(welcome_prefix) : sizeof(host_prefix));
        const size_t size = v02 ? (welcome ? 13u : 15u) : (welcome ? 12u : 10u);
        if (v02 && !welcome) {
            const uint8_t check[] = {0x7e, 0x09, 0x40, 0x84, 0xf6};
            require(!std::memcmp(stock + 4, check, sizeof(check)), "unexpected host capacity condition");
        }
        require(stock[size - 6] == 0x0f && stock[size - 5] == (welcome ? 0x87 : (v02 ? 0x85 : 0x8f)),
                "unexpected guard branch");
        memory = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        require(memory != nullptr, "cannot allocate isolated guard");
        std::memcpy(memory, prefix, plen);
        std::memcpy(memory + plen, stock, size);
        const int32_t local_reject = 7;
        std::memcpy(memory + plen + size - 4, &local_reject, 4);
        std::memcpy(memory + plen + size, suffix, sizeof(suffix));
        DWORD old = 0;
        require(VirtualProtect(memory, 4096, PAGE_EXECUTE_READ, &old) != 0, "cannot protect isolated guard");
        require(FlushInstructionCache(GetCurrentProcess(), memory, 4096) != 0, "cannot flush guard");
    }
    ~ExecutableGuard() { if (memory) VirtualFree(memory, 0, MEM_RELEASE); }
    uint32_t operator()(uint32_t slot) const { return reinterpret_cast<Fn>(memory)(slot); }
};

struct Sites {
    uint32_t host, welcome, deflater, serialize_ghost;
    bool v02 = false;
};
Sites sites_for(const std::string& build) {
    if (build == "27489676") return {0xC4610E, 0xC2267C, 0x8E9510, 0xC2638B, true};
    if (build == "27427751") return {0xC3BA4E, 0xC17FBC, 0x8DF390, 0xC1BCCB, true};
    if (build == "27397682") return {0xC2C28E, 0xC087EC, 0x8D1B50, 0xC0C50B, true};
    if (build == "27366926") return {0xBC56BE, 0xBA1AEC, 0x886960, 0xBA558B, true};
    if (build == "27314317") return {0xB68F48, 0xB46CCB, 0x838A00, 0xB4A48B};
    if (build == "27290801") return {0xB51108, 0xB2EE8B, 0x8218C0, 0xB3264B};
    if (build == "27267753") return {0xB17148, 0xAF4ECB, 0x7E8B00, 0xAF868B};
    if (build == "27184849") return {0xB9487A, 0, 0x73A7C0, 0xB7390B};
    if (build == "27140130") return {0xB53D8B, 0, 0x709C10, 0xB3454B};
    fail("unknown fixture build");
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 6, "usage: harness DLL EXE BUILD SHA256 MODE");
        const std::string build = argv[3], mode = argv[5];
        const auto sites = sites_for(build);
        deflate_rva = sites.deflater;
        ghost_call = sites.serialize_ghost;
        span_abi = sites.v02;
        image = map_fixture(argv[2]);
        const auto stock = image;
        SetEnvironmentVariableA("DT_MP_OPT", mode == "disabled" ? "off" : nullptr);
        SetEnvironmentVariableA("DT_MP_OPT_LOG", "1");
        HMODULE dll = LoadLibraryA(argv[1]);
        require(dll != nullptr, "cannot load first-party DLL, Win32 error " + std::to_string(GetLastError()));
        using Init = uint32_t (*)(const DtHostApi*);
        const auto symbol = GetProcAddress(dll, "dt_mod_init");
        Init init = nullptr;
        static_assert(sizeof(init) == sizeof(symbol));
        std::memcpy(&init, &symbol, sizeof(init));
        require(init != nullptr, "missing dt_mod_init");
        if (mode == "mismatch") {
            const auto conflict = sites.welcome ? sites.welcome : sites.host;
            image[conflict] ^= 1;
        }
        DtHostApi api{};
        api.api_version = DT_HOST_API_VERSION;
        api.struct_size = sizeof(api);
        api.exe_base = reinterpret_cast<uintptr_t>(image.data());
        api.exe_image_size = static_cast<uint32_t>(image.size());
        api.exe_sha256 = mode == "unsupported" ? "unrecognized fixture hash" : argv[4];
        api.build_id = build.c_str();
        api.game_dir = ".";
        api.mod_dir = ".";
        api.log = log_message;
        api.resolve_rva = resolve;
        api.patch_bytes = patch_bytes;
        api.hook_jump = hook_jump;
        api.hook_call = hook_call;
        api.hook_sdl_thunk = unexpected_thunk;
        const uint32_t result = init(&api);
        if (mode == "unsupported") {
            require(result == DT_MOD_ERR_UNSUPPORTED_BUILD && patch_calls == 0 && hook_calls == 0,
                    "unsupported hash installed hooks");
        } else if (mode == "disabled") {
            require(result == DT_MOD_OK && patch_calls == 0 && hook_calls == 0 && image == stock,
                    "disabled plugin changed image");
        } else if (mode == "mismatch") {
            const auto conflict = sites.welcome ? sites.welcome : sites.host;
            require(result == DT_MOD_ERR_BYTES_MISMATCH && failing_rva == conflict &&
                    patch_calls == 1 && hook_calls == 0 && writes == 0 && !last_error.empty(),
                    "mismatching admission bytes were not rejected before writes");
        } else {
            require(mode == "normal", "unknown mode");
            require(result == DT_MOD_OK, "plugin init failed, result " + std::to_string(result) +
                    " at RVA " + std::to_string(failing_rva) + " " + last_error);
            require(writes && hook_calls, "plugin installed no patches/hooks");
            check_ghost_deflater();
            if (sites.v02) check_slot_banks(build);
            ExecutableGuard stock_host(stock.data() + sites.host, false, sites.v02);
            ExecutableGuard patched_host(at(sites.host), false, sites.v02);
            for (uint32_t slot = 1; slot <= 65535; ++slot) {
                require(bool(stock_host(slot)) == (slot <= 3), "stock host cap mismatch");
                require(bool(patched_host(slot)) == (slot <= 15), "patched host cap mismatch");
            }
            if (sites.welcome) {
                ExecutableGuard stock_welcome(stock.data() + sites.welcome, true, sites.v02);
                ExecutableGuard patched_welcome(at(sites.welcome), true, sites.v02);
                for (uint32_t slot = 0; slot <= 65535; ++slot) {
                    require(bool(stock_welcome(slot)) == (slot >= 1 && slot <= 3), "stock welcome cap mismatch");
                    require(bool(patched_welcome(slot)) == (slot >= 1 && slot <= 15), "patched welcome cap mismatch");
                }
                for (const uint32_t slot : {UINT32_MAX, UINT32_MAX - 1, uint32_t(0x80000000)})
                    require(!patched_welcome(slot), "invalid welcome slot accepted");
                // Same player occupies fourth place, then fifth, and final valid slot.
                for (const uint32_t slot : {3u, 4u, 15u})
                    require(patched_host(slot) && patched_welcome(slot), "host/client admission disagrees");
                require(!patched_host(16) && !patched_welcome(16), "seventeenth player admitted");
                std::printf("ADMISSION build=%s stock_slot4=reject patched_slots1_15=accept invalid=reject\n", build.c_str());
            } else {
                std::printf("ADMISSION build=%s host_slots1_15=accept welcome_guard=not_present_in_stock_profile\n", build.c_str());
            }
        }
        std::printf("PASS build=%s mode=%s init=%u patch_calls=%u hook_calls=%u writes=%u\n",
                    build.c_str(), mode.c_str(), result, patch_calls, hook_calls, writes);
        FreeLibrary(dll);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
