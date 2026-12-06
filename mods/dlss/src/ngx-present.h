#pragma once

#include "renderer-state.h"

using NgxDestroyParameters = uint32_t(__attribute__((ms_abi)) *)(void*);
using NgxShutdown = uint32_t(__attribute__((ms_abi)) *)(void*, uint32_t*);

bool take_ngx_session(void* native_device, void* module, void* params,
                      NgxDestroyParameters destroy, NgxShutdown shutdown);
void clear_ngx_probe(void* sdl_device);
