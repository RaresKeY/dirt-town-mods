#pragma once

#include "dlss-async-init.h"
#include "renderer-state.h"

using NgxDestroyParameters = uint32_t(__attribute__((ms_abi)) *)(void*);
using NgxShutdown = uint32_t(__attribute__((ms_abi)) *)(void*, uint32_t*);

bool take_ngx_session(void* native_device, void* module, void* feature_module, void* params,
                      NgxDestroyParameters destroy, NgxShutdown shutdown);
void clear_ngx_probe(void* sdl_device);

// Async background NGX preload & D3D12 init hooks implemented in ngx-probe.cpp.
bool dt_ngx_sync_init_requested();
bool dt_ngx_settings_disable_upscaler();
void dt_ngx_start_preload();
void dt_ngx_kick_async_init(void* sdl_device, void* command);
dt_dlss::NgxOpenStatus dt_ngx_poll_async_open(void* sdl_device, void* command,
                                              void* color, void* depth, void* motion);
void dt_ngx_shutdown_async();
