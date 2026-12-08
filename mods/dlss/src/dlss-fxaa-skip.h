#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dt_dlss {

// Safety contract for skipping Dirt Town's redundant post-process `fxaa_fs` pass under DLSS.
//
// Dirt Town's post-chain (`0xC11570` on Build 27184849 / `0xBCBC90` on Build 27140130) runs:
//   outline -> bloom bright -> bloom -> composite (writes RGBA8 `composite_out` at renderer+0xb50+rd)
//   -> fxaa (reads `composite_out`, writes RGBA8 `frame.output` at renderer+0x138).
//
// When DLSS is steady-state active:
//   - `dt_present_blit` consumes `composite_out` (pre-FXAA SDR color), NEVER reading `frame.output`.
//   - Skipping `fxaa_fs` eliminates a full-screen 9-tap render pass, uniform push, and RT write.
//
// Render-graph invariants enforced so presentation and screenshots can NEVER break:
//   1. Backdrop renders (`0xA39D85 -> post_chain`) do NOT set `in_main_scene_post`, so FXAA always runs.
//   2. First frame, mode/resolution/preset changes, Upscaler=Off, and provider failures require
//      `present_status == 3` + `active_provider == 1` + `has_present_output` + `!preset_dirty`, so
//      stock FXAA runs whenever DLSS is not already verified & steady-state active.
//   3. If DLSS fails transiently during `dt_present_blit` on a frame where FXAA was skipped,
//      `needs_blit_fallback_color()` redirects the stock fallback blit to read `composite_out`.
//   4. If the user takes a screenshot or Workshop overview (`0xC13CB0` / `0xBCDEC0`),
//      `needs_screenshot_materialize()` runs a 1-tap FXAA pass-through (`flags_0.x == 0`, A=1.0)
//      on demand into `renderer+0x138` before readback.
struct FxaaSkipInputs {
    bool feature_enabled;
    bool in_main_scene_post;
    bool needs_motion;
    bool preset_dirty;
    uint32_t present_status;
    uint32_t active_provider;
    bool has_present_output;
    bool same_renderer_and_cmd;
    bool dimensions_match;
    bool target_is_frame_output;
    bool composite_color_valid;
};

inline constexpr uint32_t kDlssStatusPresenting = 3u;
inline constexpr uint32_t kDlssProviderId = 1u;

inline bool should_skip_fxaa_pass(const FxaaSkipInputs& in) {
    return in.feature_enabled
        && in.in_main_scene_post
        && in.needs_motion
        && !in.preset_dirty
        && in.present_status == kDlssStatusPresenting
        && in.active_provider == kDlssProviderId
        && in.has_present_output
        && in.same_renderer_and_cmd
        && in.dimensions_match
        && in.target_is_frame_output
        && in.composite_color_valid;
}

struct FxaaSkipTracker {
    void* skipped_renderer;
    void* skipped_command;
    uint64_t skipped_sequence;
    uint64_t skipped_passes;
    uint64_t fallback_substitutions;
    uint64_t screenshot_materializations;

    void record_skip(void* renderer, void* command, uint64_t sequence) {
        skipped_renderer = renderer;
        skipped_command = command;
        skipped_sequence = sequence;
        ++skipped_passes;
    }

    void record_stock_run(void* renderer) {
        if (skipped_renderer == renderer) {
            skipped_renderer = nullptr;
            skipped_command = nullptr;
            skipped_sequence = 0u;
        }
    }

    bool needs_blit_fallback_color(void* command, uint64_t sequence) const {
        return command != nullptr && sequence != 0u
            && skipped_command == command && skipped_sequence == sequence;
    }

    void note_fallback_substitution() {
        ++fallback_substitutions;
    }

    bool needs_screenshot_materialize(void* renderer) const {
        return renderer != nullptr && skipped_renderer == renderer;
    }

    void mark_materialized(void* renderer) {
        if (skipped_renderer == renderer) {
            skipped_renderer = nullptr;
            skipped_command = nullptr;
            skipped_sequence = 0u;
            ++screenshot_materializations;
        }
    }

    void reset() {
        skipped_renderer = nullptr;
        skipped_command = nullptr;
        skipped_sequence = 0u;
    }
};

} // namespace dt_dlss
