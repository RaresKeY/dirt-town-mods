#pragma once

#include "temporal-present.h"

namespace d3d12 {

struct Guid { uint32_t first; uint16_t second, third; unsigned char tail[8]; };
struct Luid { uint32_t low; int32_t high; };
static_assert(sizeof(Luid) == 8);
inline constexpr Guid device_iid{0x189819f1, 0x1db6, 0x4b57, {0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7}};
inline constexpr Guid command_iid{0x5b160d0f, 0xac1b, 0x4185, {0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55}};
inline constexpr Guid resource_iid{0x696442be, 0xa72e, 0x4059, {0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad}};

inline void release(void* object) {
    using Release = uint32_t(__attribute__((ms_abi)) *)(void*);
    native_method<Release>(object, 2)(object);
}

inline void* query_interface(void* object, const Guid& interface) {
    using Query = int32_t(__attribute__((ms_abi)) *)(void*, const Guid*, void**);
    void* result = nullptr;
    if (object && native_method<Query>(object, 0)(object, &interface, &result) >= 0)
        return result;
    return nullptr;
}

inline void* child_device(void* child) {
    using GetDevice = int32_t(__attribute__((ms_abi)) *)(void*, const Guid*, void**);
    void* device = nullptr;
    if (native_method<GetDevice>(child, 7)(child, &device_iid, &device) >= 0)
        return device;
    return nullptr;
}

inline bool same_device(void* texture, void* expected) {
    const auto* container = static_cast<unsigned char*>(texture);
    if (!container)
        return false;
    const auto* active = *reinterpret_cast<unsigned char* const*>(container + 0x28);
    if (!active || *reinterpret_cast<void* const*>(active) != texture)
        return false;
    void* resource = query_interface(*reinterpret_cast<void* const*>(active + 0x20), resource_iid);
    if (!resource)
        return false;
    void* device = child_device(resource);
    const bool match = device == expected;
    if (device)
        release(device);
    release(resource);
    return match;
}

inline void* list_for_sdl_device(void* command, void* device) {
    const auto* cmd = static_cast<const unsigned char*>(command);
    if (*reinterpret_cast<void* const*>(cmd) != device)
        return nullptr;
    const auto* renderer = *reinterpret_cast<unsigned char* const*>(cmd + 0x110);
    if (!renderer || *reinterpret_cast<void* const*>(renderer) != device)
        return nullptr;
    return query_interface(*reinterpret_cast<void* const*>(cmd + 0x120), command_iid);
}

inline bool adapter_luid(void* device, Luid& out) {
    if (!device)
        return false;
    // ID3D12Device::GetAdapterLuid (vtable slot 43 / +0x158) returns LUID by value;
    // MSVC x64 C++ member ABI passes a hidden sret pointer in RDX.
    using GetAdapterLuid = Luid*(__attribute__((ms_abi)) *)(void*, Luid*);
    out = {};
    native_method<GetAdapterLuid>(device, 43)(device, &out);
    return out.low != 0u || out.high != 0;
}

inline void restore_sdl_descriptor_heaps(void* sdl_command_buffer, void* native_command_list) {
    if (!sdl_command_buffer || !native_command_list)
        return;
    // Verified on dirttown.exe Builds 27184849 & 27140130: D3D12CommandBuffer caches
    // gpuResourceDescriptorHeap wrapper at +0x1e0 and gpuSamplerDescriptorHeap wrapper at +0x1e8;
    // offset +0x00 inside each wrapper is the raw ID3D12DescriptorHeap* COM pointer.
    const auto* cmd = static_cast<const unsigned char*>(sdl_command_buffer);
    auto* res_wrapper = *reinterpret_cast<void* const* const*>(cmd + 0x1e0);
    auto* smp_wrapper = *reinterpret_cast<void* const* const*>(cmd + 0x1e8);
    if (!res_wrapper || !smp_wrapper)
        return;
    void* heaps[2] = {*res_wrapper, *smp_wrapper};
    if (!heaps[0] || !heaps[1])
        return;
    using SetHeaps = void(__attribute__((ms_abi)) *)(void*, uint32_t, void* const*);
    native_method<SetHeaps>(native_command_list, 28)(native_command_list, 2u, heaps);
}

} // namespace d3d12
