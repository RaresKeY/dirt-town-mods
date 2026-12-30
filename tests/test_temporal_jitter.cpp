#include "temporal-present.h"

#include <array>
#include <cassert>
#include <cstring>

struct JitterHistory {
    CameraHistory camera;
    float projection[16];
    float pixel[2];
    uint64_t phase;
};
static_assert(offsetof(JitterHistory, projection) == 288 && offsetof(JitterHistory, phase) == 360);

extern "C" {
JitterHistory history asm("dt_view_history"){};
TemporalPresent dt_temporal_present{};
uint8_t dt_mip_bias_in_scene{};
float dt_temporal_jitter_points[2][2]{{0.25f, 0.5f}, {-0.25f, -0.5f}};
uint64_t run_public(void* renderer, float* view);
uint64_t run_public_27535554(void* renderer, float* view);
uint64_t run_staging(void* renderer, float* view);
}

// Enter the production assembly with the live registers from each call site.
// The continuation returns the stock reload so the test observes that register too.
asm(R"(
.text
.globl dt_jitter_continue, run_public, run_public_27535554, run_staging
dt_jitter_continue:
    ret
run_public:
    push %rbx
    push %rbp
    push %r12
    mov %rdi, %rbx
    mov %rsi, %rdi
    xor %r12d, %r12d
    call dt_jitter_view_27267753
    mov %r12, %rax
    pop %r12
    pop %rbp
    pop %rbx
    ret
run_public_27535554:
    push %rbx
    mov %rdi, %rbx
    mov %rsi, %rdi
    xor %eax, %eax
    call dt_jitter_view_27535554
    pop %rbx
    ret
run_staging:
    push %rbx
    push %rbp
    push %r12
    mov %rdi, %rbx
    mov %rsi, %rbp
    xor %r8d, %r8d
    call dt_jitter_view_27397682
    mov %r8, %rax
    pop %r12
    pop %rbp
    pop %rbx
    ret
)");

int main() {
    std::array<unsigned char, 0x9058> renderer{};
    constexpr uint32_t size[]{1280, 720};
    constexpr uint64_t marker = 0x0123456789abcdefull;
    std::memcpy(renderer.data() + 0x140, size, sizeof(size));
    std::memcpy(renderer.data() + 0x9050, &marker, sizeof(marker));
    const auto pristine = renderer;
    std::array<float, 32> identity{};
    for (int i = 0; i < 16; i += 5)
        identity[i] = identity[i + 16] = 1.0f;

    for (auto run : {run_public, run_public_27535554, run_staging}) {
        auto& present = dt_temporal_present;
        present.render_width = size[0];
        present.render_height = size[1];
        present.jitter_phases = 2;
        present.jitter_enabled = 1;
        history.phase = 0;
        for (int frame = 0; frame < 3; ++frame) {
            auto view = identity;
            assert(run(renderer.data(), view.data()) == marker);
            const float dx = frame == 1 ? -0.5f / size[0] : 0.5f / size[0];
            const float dy = frame == 1 ? 1.f / size[1] : -1.f / size[1];
            auto expected = identity;
            expected[12] = dx;
            expected[13] = dy;
            expected[28] = -dx;
            expected[29] = -dy;
            assert(view == expected && renderer == pristine);
            assert(std::memcmp(history.projection, identity.data(), sizeof(history.projection)) == 0);
            assert(history.phase == 1u + frame % 2 && dt_mip_bias_in_scene == 1);
        }
        for (bool resized : {true, false}) {
            present.jitter_enabled = resized;
            present.render_width = resized ? 640 : size[0];
            auto view = identity;
            assert(run(renderer.data(), view.data()) == marker);
            assert(view == identity && renderer == pristine);
            assert(history.phase == 0 && !dt_mip_bias_in_scene);
            assert(history.pixel[0] == 0 && history.pixel[1] == 0);
        }
    }
}
