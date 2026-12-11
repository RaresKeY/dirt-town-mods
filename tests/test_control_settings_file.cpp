#include "dt_control_settings_file.h"

#include <cassert>

namespace {

struct Fixture {
    dt_control_settings::FileState state;
    bool can_read = false;
    bool can_rename = true;
    int reads = 0;
    int resets = 0;
    int writes = 0;
    int binding = 1;
    int volume = 100;
    int disk_binding = 42;
    int disk_volume = 67;

    void service(uint64_t now) {
        state.service(now, [&] {
            ++reads;
            if (!can_read) return false;
            binding = disk_binding;
            volume = disk_volume;
            return true;
        }, [&] {
            ++resets;
            binding = 1;
        }, [&] {
            ++writes;
            if (!can_rename) return false;
            disk_binding = binding;
            disk_volume = volume;
            return true;
        });
    }
};

void unavailable_settings_are_read_again_without_overwriting_them() {
    Fixture f;
    f.service(0);
    f.state.changed();
    f.service(500);
    assert(f.reads == 1 && f.writes == 0);
    assert(!f.state.ready() && f.disk_binding == 42);

    f.can_read = true;
    f.service(1000);
    assert(f.reads == 2 && f.binding == 42 && f.volume == 67);
    assert(f.state.ready() && !f.state.needs_service() && f.writes == 0);

    f.binding = 85;
    f.state.changed();
    f.service(1001);
    assert(f.reads == 2 && f.writes == 1 && f.disk_binding == 85);
    assert(f.disk_volume == 67);
}

void confirmed_reset_waits_for_read_and_retries_the_replace() {
    Fixture f;
    f.service(0);
    f.state.request_reset();
    f.service(1);
    assert(!f.state.ready() && f.resets == 0 && f.writes == 0);

    f.can_read = true;
    f.can_rename = false;
    f.service(1001);
    assert(f.state.ready() && f.state.needs_service());
    assert(f.resets == 1 && f.writes == 1 && f.disk_binding == 42);
    assert(f.binding == 1 && f.volume == 67);
    f.service(1200);
    assert(f.writes == 1);

    f.can_rename = true;
    f.service(2001);
    assert(f.resets == 1 && f.writes == 2 && f.disk_binding == 1);
    assert(f.disk_volume == 67 && !f.state.needs_service());
}

} // namespace

int main() {
    unavailable_settings_are_read_again_without_overwriting_them();
    confirmed_reset_waits_for_read_and_retries_the_replace();
}
