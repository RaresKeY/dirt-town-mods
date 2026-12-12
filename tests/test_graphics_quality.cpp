#include "dt_graphics_quality.h"

#include <cassert>
#include <cstddef>

namespace {
struct Settings { int32_t ignored; int32_t quality; };
struct Renderer { int32_t quality; int32_t ignored; };
Settings settings{42, 1};
bool available = true;
unsigned calls = 0;

#ifndef _WIN32
__attribute__((ms_abi))
#endif
void* get_settings() {
    ++calls;
    return available ? &settings : nullptr;
}
}

int main() {
    Renderer renderer{2, 42};
    auto read = [](const Renderer* frame, DtGraphicsSettingsFn getter) {
        return dt_read_graphics_quality(frame, offsetof(Renderer, quality),
                                        getter, offsetof(Settings, quality));
    };
    assert(read(nullptr, get_settings) == 3);
    assert(read(nullptr, nullptr) == 3);
    assert(calls == 0);
    assert(read(&renderer, get_settings) == 1);
    settings.quality = 0;
    assert(read(&renderer, get_settings) == 0);
    assert(calls == 2);
    available = false;
    assert(read(&renderer, get_settings) == 2);
    assert(read(&renderer, nullptr) == 2);
    assert(calls == 3);
}
