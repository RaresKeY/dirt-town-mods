#pragma once
/* Safety contract for skipping Dirt Town's redundant post-process `fxaa_fs` pass under FSR. */

#include <stddef.h>
#include <stdint.h>

namespace dt_fsr {

struct FxaaSkipInputs {
    bool feature_enabled;
    bool in_main_scene_post;
    bool needs_motion;
    uint32_t present_status;
    uint32_t active_provider;
    bool has_present_output;
    bool same_renderer_and_cmd;
    bool dimensions_match;
    bool target_is_frame_output;
    bool composite_color_valid;
};

inline constexpr uint32_t kFsrStatusPresenting = 3u;
inline constexpr uint32_t kFsrProviderId = 2u;

inline bool should_skip_fxaa_pass(const FxaaSkipInputs& in) {
    return in.feature_enabled
        && in.in_main_scene_post
        && in.needs_motion
        && in.present_status == kFsrStatusPresenting
        && in.active_provider == kFsrProviderId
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

} // namespace dt_fsr
