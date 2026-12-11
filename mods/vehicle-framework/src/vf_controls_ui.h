#pragma once
/* Dirt Town Vehicle Framework — Native Paper-UI Controls & Multi-Mod Coordinator (vf_controls_ui.h)
 *
 * Renders Vehicle Framework's rebindable control sections inside Dirt Town's native
 * Settings -> Controls -> EDIT panel using the game's clipped window drawlist, fonts,
 * and paper buttons, while coordinating cleanly with other plugins (qh400-helicopter,
 * ridge10-glider, third-party mods) via the shared "dt.controls_ui" v1 C ABI service.
 *
 * Pure freestanding C++20: zero CRT, zero STL, zero heap, safe under -Wframe-larger-than=3584.
 */

#include <stddef.h>
#include <stdint.h>

#include "dt_controls_ui_api.h"
#include "dt_paper_button.h"
#include "vf_bindings.h"
#include "vf_math.h"

namespace dt_vf {

#ifdef _WIN32
#define VF_CTRL_UI_ABI
#else
#define VF_CTRL_UI_ABI __attribute__((ms_abi))
#endif

struct VfUiVec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct VfControlsImGuiApi {
    void*    (VF_CTRL_UI_ABI *get_window_drawlist)() = nullptr;
    void     (VF_CTRL_UI_ABI *add_line)(void* dl, const VfUiVec2& p1, const VfUiVec2& p2, uint32_t col, float thickness) = nullptr;
    // Dirt Town ImGui ABI order: (dl, p_min, p_max, col, rounding, thickness, flags)
    void     (VF_CTRL_UI_ABI *add_rect)(void* dl, const VfUiVec2& p_min, const VfUiVec2& p_max, uint32_t col, float rounding, float thickness, int flags) = nullptr;
    void     (VF_CTRL_UI_ABI *add_rect_filled)(void* dl, const VfUiVec2& p_min, const VfUiVec2& p_max, uint32_t col, float rounding, int flags) = nullptr;

    VfUiVec2 (VF_CTRL_UI_ABI *cursor)() = nullptr;
    void     (VF_CTRL_UI_ABI *set_cursor)(const VfUiVec2&) = nullptr;
    VfUiVec2 (VF_CTRL_UI_ABI *available)() = nullptr;
    void     (VF_CTRL_UI_ABI *draw_label)(int, VfUiVec2, const char*, float, int) = nullptr;
    float    (VF_CTRL_UI_ABI *font_size)() = nullptr;
    void     (VF_CTRL_UI_ABI *push_id)(const char*) = nullptr;
    void     (VF_CTRL_UI_ABI *pop_id)() = nullptr;
    void     (VF_CTRL_UI_ABI *dummy)(const VfUiVec2&) = nullptr;
    DtPaperButton paper_button;
    bool     (VF_CTRL_UI_ABI *selectable)(const char*, bool, int, const VfUiVec2&) = nullptr;
    VfUiVec2 (VF_CTRL_UI_ABI *calc_text_size)(const char*, const char*, bool, float) = nullptr;
};

/* Freestanding backing state for publishing the "dt.controls_ui" v1 C service vtable. */
struct VfControlsUiCoordinator {
    char active_filter[64]{};

    void set_active_filter(const char* filter_id) {
        if (!filter_id || !filter_id[0]) {
            active_filter[0] = '\0';
            return;
        }
        cstr_copy(active_filter, sizeof(active_filter), filter_id);
    }

    const char* get_active_filter() const {
        return active_filter[0] ? active_filter : nullptr;
    }

    uint8_t is_filter_active(const char* filter_id) const {
        if (!filter_id || !filter_id[0] || !active_filter[0]) return 0u;
        return cstr_eq(active_filter, filter_id) ? 1u : 0u;
    }

    void clear_if_vanilla_changed(int32_t showing_val) {
        if (showing_val >= 0 && showing_val != DT_CONTROLS_UI_SHOWING_MOD_MASK) {
            active_filter[0] = '\0';
        }
    }
};

enum class VfCaptureResult : uint8_t {
    None      = 0,
    Cancelled = 1,
    Bound     = 2,
};

struct VfCaptureState {
    bool active = false;
    uint8_t action = 0u;
    uint8_t column = 0u; // 0 = KB/Mouse, 1 = Gamepad
    uint8_t slot = 0u;   // 0 = Primary, 1 = Alt
    uint8_t debounce_frames = 0u;
    bool lb_chord_armed = false;
    uint32_t prev_pad_buttons = 0u;
    float prev_pad_axes[6]{};

    void cancel() {
        active = false;
        lb_chord_armed = false;
    }

    void begin(uint8_t act, uint8_t col, uint8_t sl) {
        active = true;
        action = act;
        column = col;
        slot = sl;
        debounce_frames = 2u;
        lb_chord_armed = false;
    }
};

struct VfControlsUiContext {
    const char* filter_id = "vehicle_framework";
    const char* filter_label = "mod vehicles";

    bool local_filter_only = false; // Fallback when no DtControlsUiApi coordinator is bound
    bool in_showing_combo = false;
    bool state_masked_14 = false;
    void* active_state = nullptr;
    uint32_t prev_fold_mask = 0u;
    bool have_prev_fold = false;

    bool sec_open[VfSectionCount] = {true, true, false, false};
    VfCaptureState capture{};

    bool is_our_filter_active(const DtControlsUiApi* coord) const {
        if (coord && DT_CONTROLS_UI_HAS_FIELD(coord, is_filter_active) && coord->is_filter_active) {
            return coord->is_filter_active(filter_id) != 0u;
        }
        return local_filter_only;
    }

    bool is_any_mod_filter_active(const DtControlsUiApi* coord) const {
        if (coord && DT_CONTROLS_UI_HAS_FIELD(coord, get_active_filter) && coord->get_active_filter) {
            const char* f = coord->get_active_filter();
            return (f != nullptr && f[0] != '\0');
        }
        return local_filter_only;
    }

    void select_our_filter(const DtControlsUiApi* coord) {
        if (coord && DT_CONTROLS_UI_HAS_FIELD(coord, set_active_filter) && coord->set_active_filter) {
            coord->set_active_filter(filter_id);
        }
        local_filter_only = true;
    }

    void clear_active_filter(const DtControlsUiApi* coord) {
        if (coord && DT_CONTROLS_UI_HAS_FIELD(coord, set_active_filter) && coord->set_active_filter) {
            coord->set_active_filter(nullptr);
        }
        local_filter_only = false;
    }

    void open_all_sections() {
        for (int s = 0; s < VfSectionCount; ++s) sec_open[s] = true;
    }

    /* Call at entry of hook_controls_panel(void* state, ...). */
    void on_panel_begin(void* state, const DtControlsUiApi* coord) {
        active_state = state;
        in_showing_combo = false;
        state_masked_14 = false;
        auto* showing_ptr = state ? static_cast<int32_t*>(state) : nullptr;
        if (showing_ptr) {
            if (coord && DT_CONTROLS_UI_HAS_FIELD(coord, clear_if_vanilla_changed) && coord->clear_if_vanilla_changed) {
                coord->clear_if_vanilla_changed(*showing_ptr);
            } else if (local_filter_only && *showing_ptr >= 0 && *showing_ptr != DT_CONTROLS_UI_SHOWING_MOD_MASK) {
                local_filter_only = false;
            }
        }
    }

    /* Call at exit of hook_controls_panel(void* state, ...). */
    void on_panel_end(void* state) {
        auto* showing_ptr = state ? static_cast<int32_t*>(state) : nullptr;
        if (showing_ptr && (state_masked_14
                            || *showing_ptr == DT_CONTROLS_UI_SHOWING_MOD_MASK
                            || *showing_ptr == DT_CONTROLS_UI_SHOWING_COMBO_GUARD)) {
            *showing_ptr = DT_CONTROLS_UI_SHOWING_EVERYTHING;
            state_masked_14 = false;
        }
        active_state = nullptr;
    }

    /* Call in hook_controls_showing_begin when label == "##view" before calling orig. */
    const char* on_showing_combo_begin(const char* preview, const DtControlsUiApi* coord) const {
        if (is_our_filter_active(coord) && filter_label && filter_label[0]) {
            return filter_label;
        }
        return preview;
    }

    /* Call in hook_controls_showing_begin when orig("##view", ...) returns true. */
    void on_showing_combo_opened(const DtControlsUiApi* coord) {
        in_showing_combo = true;
        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        if (showing_ptr && is_any_mod_filter_active(coord)
            && *showing_ptr == DT_CONTROLS_UI_SHOWING_EVERYTHING) {
            *showing_ptr = DT_CONTROLS_UI_SHOWING_COMBO_GUARD;
        }
    }

    /* Call in hook_controls_showing_end BEFORE calling orig EndCombo.
     * Supports arbitrary N chained mod hooks without clobbering sibling selections. */
    void on_showing_combo_end(const VfControlsImGuiApi& ui, const DtControlsUiApi* coord) {
        if (!in_showing_combo) return;
        in_showing_combo = false;
        if (!ui.selectable || !filter_label) return;

        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        const bool is_mine = is_our_filter_active(coord);
        const bool picked = ui.selectable(filter_label, is_mine, 0, VfUiVec2{0.0f, 0.0f});
        if (picked) {
            select_our_filter(coord);
            if (showing_ptr) *showing_ptr = DT_CONTROLS_UI_SHOWING_COMBO_GUARD;
            open_all_sections();
        } else if (showing_ptr && *showing_ptr >= DT_CONTROLS_UI_SHOWING_EVERYTHING) {
            // Vanilla's combo item was selected (or was already active with no mod pick yet).
            if (is_any_mod_filter_active(coord)) {
                clear_active_filter(coord);
            }
        }
    }

    /* Call in hook_controls_before_filter after calling orig SetCursorPos. */
    void on_before_filter(const DtControlsUiApi* coord) {
        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        if (!showing_ptr) return;
        if (is_any_mod_filter_active(coord)
            && (*showing_ptr == DT_CONTROLS_UI_SHOWING_EVERYTHING
                || *showing_ptr == DT_CONTROLS_UI_SHOWING_COMBO_GUARD)) {
            *showing_ptr = DT_CONTROLS_UI_SHOWING_MOD_MASK;
            state_masked_14 = true;
        }
    }

    /* Call in hook_controls_scroll_end BEFORE chaining to orig.
     * Restores the temporary sentinel and returns true iff our sections should render. */
    bool on_scroll_end_should_draw(const DtControlsUiApi* coord) {
        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        if (showing_ptr && (state_masked_14
                            || *showing_ptr == DT_CONTROLS_UI_SHOWING_MOD_MASK
                            || *showing_ptr == DT_CONTROLS_UI_SHOWING_COMBO_GUARD)) {
            *showing_ptr = DT_CONTROLS_UI_SHOWING_EVERYTHING;
            state_masked_14 = false;
        }
        const int32_t showing = showing_ptr ? *showing_ptr : DT_CONTROLS_UI_SHOWING_EVERYTHING;
        if (is_our_filter_active(coord)) return true;
        return !is_any_mod_filter_active(coord) && (showing == DT_CONTROLS_UI_SHOWING_EVERYTHING);
    }

    /* Call in hook_controls_auto_showing after calling orig.
     * Never clobbers another mod's auto-selected filter when local_in_our_vehicle is false. */
    int32_t on_auto_showing(bool local_in_our_vehicle, int32_t stock_result, const DtControlsUiApi* coord) {
        if (local_in_our_vehicle) {
            select_our_filter(coord);
            open_all_sections();
            return DT_CONTROLS_UI_SHOWING_EVERYTHING;
        }
        if (is_our_filter_active(coord)) {
            clear_active_filter(coord);
        }
        return stock_result;
    }
};

/* Process SDL KEY_DOWN during active KB/Mouse rebind capture. */
inline VfCaptureResult vf_process_key_capture(
    VfControlsUiContext& ctx,
    VfBindings& bindings,
    uint32_t scancode,
    bool is_repeat
) {
    if (!ctx.capture.active || is_repeat) return VfCaptureResult::None;
    if (scancode == kSdlScancodeEsc) {
        ctx.capture.cancel();
        return VfCaptureResult::Cancelled;
    }
    if (ctx.capture.column == 0u && scancode < 512u
        && ctx.capture.action < VfActionCount && ctx.capture.slot < 2u) {
        bindings.set_kb_bind(ctx.capture.action, ctx.capture.slot, key_bind(static_cast<uint16_t>(scancode)));
        ctx.capture.cancel();
        return VfCaptureResult::Bound;
    }
    return VfCaptureResult::None;
}

/* Process SDL MOUSE_DOWN during active KB/Mouse rebind capture (MMB, RMB, Mouse4, Mouse5). */
inline VfCaptureResult vf_process_mouse_capture(
    VfControlsUiContext& ctx,
    VfBindings& bindings,
    uint8_t mouse_btn
) {
    if (!ctx.capture.active || ctx.capture.column != 0u || ctx.capture.debounce_frames > 0u) {
        return VfCaptureResult::None;
    }
    // Reserve LMB (1) for UI clicks/clear/cancel; bind MMB(2), RMB(3), Mouse4(4), Mouse5(5).
    if (mouse_btn >= 2u && mouse_btn <= 5u
        && ctx.capture.action < VfActionCount && ctx.capture.slot < 2u) {
        bindings.set_kb_bind(ctx.capture.action, ctx.capture.slot, mouse_bind(mouse_btn));
        ctx.capture.cancel();
        return VfCaptureResult::Bound;
    }
    return VfCaptureResult::None;
}

/* Process live gamepad state during active Gamepad rebind capture.
 * Supports single buttons, LB+Button chords (hold LB then press 2nd button), bare LB tap
 * (press & release LB alone), analog triggers, and stick axes. */
inline VfCaptureResult vf_process_gamepad_capture(
    VfControlsUiContext& ctx,
    VfBindings& bindings,
    const GamepadRawState& pad,
    uint32_t extra_pad_btn_mask = 0u
) {
    if (!ctx.capture.active) return VfCaptureResult::None;

    float axes[6]{};
    pad_raw_to_axes(pad, axes);
    const uint32_t cur_btns = pad_raw_to_btn_mask(pad, extra_pad_btn_mask);

    if (ctx.capture.debounce_frames > 0u) {
        --ctx.capture.debounce_frames;
        for (int i = 0; i < 6; ++i) ctx.capture.prev_pad_axes[i] = axes[i];
        ctx.capture.prev_pad_buttons = cur_btns;
        ctx.capture.lb_chord_armed = false;
        return VfCaptureResult::None;
    }
    if (ctx.capture.column != 1u) return VfCaptureResult::None;

    if (!pad.connected) {
        ctx.capture.prev_pad_buttons = 0u;
        for (int i = 0; i < 6; ++i) ctx.capture.prev_pad_axes[i] = 0.0f;
        ctx.capture.lb_chord_armed = false;
        return VfCaptureResult::None;
    }

    const uint32_t prev_btns = ctx.capture.prev_pad_buttons;
    const uint32_t pressed = cur_btns & ~prev_btns;
    const bool cur_lb = (cur_btns & (1u << kSdlPadBtnLb)) != 0u;
    const bool prev_lb = (prev_btns & (1u << kSdlPadBtnLb)) != 0u;

    BindSlot captured = kNoBind;

    // 1. Check any non-LB button rising edge first: produces LB+Button chord when LB is held!
    for (uint16_t b = 0u; b < kSdlPadBtnCount; ++b) {
        if (b == kSdlPadBtnLb) continue;
        if ((pressed & (1u << b)) != 0u) {
            captured = cur_lb ? pad_chord_btn(b) : pad_btn(b);
            break;
        }
    }

    // 2. Arm chord mode when LB alone is pressed; bind bare LB if released without a 2nd button.
    if (captured.is_empty()) {
        if (cur_lb && !prev_lb) {
            ctx.capture.lb_chord_armed = true;
        } else if (ctx.capture.lb_chord_armed && prev_lb && !cur_lb) {
            captured = pad_btn(kSdlPadBtnLb);
        }
    }

    // 3. Triggers (LT / RT) and analog stick axes (only when not holding LB for a chord).
    if (captured.is_empty() && !cur_lb) {
        for (uint16_t ax = 4u; ax <= 5u; ++ax) {
            if (axes[ax] > 0.55f && ctx.capture.prev_pad_axes[ax] <= 0.35f) {
                captured = pad_trig(ax);
                break;
            }
        }
    }
    if (captured.is_empty() && !cur_lb) {
        for (uint16_t ax = 0u; ax < 4u; ++ax) {
            if (axes[ax] < -0.62f && ctx.capture.prev_pad_axes[ax] >= -0.35f) {
                captured = pad_axis_neg(ax);
                break;
            }
            if (axes[ax] > 0.62f && ctx.capture.prev_pad_axes[ax] <= 0.35f) {
                captured = pad_axis_pos(ax);
                break;
            }
        }
    }

    ctx.capture.prev_pad_buttons = cur_btns;
    for (int i = 0; i < 6; ++i) ctx.capture.prev_pad_axes[i] = axes[i];

    if (!captured.is_empty() && ctx.capture.action < VfActionCount && ctx.capture.slot < 2u) {
        bindings.set_pad_bind(ctx.capture.action, ctx.capture.slot, captured);
        ctx.capture.cancel();
        return VfCaptureResult::Bound;
    }
    return VfCaptureResult::None;
}

namespace ctrl_ui_detail {

inline constexpr uint32_t abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) {
    return (static_cast<uint32_t>(a) << 24u)
         | (static_cast<uint32_t>(b) << 16u)
         | (static_cast<uint32_t>(g) << 8u)
         |  static_cast<uint32_t>(r);
}

inline int visible_cstr_len(const char* s) {
    int n = 0;
    while (s && s[n]) {
        if (s[n] == '#' && s[n + 1] == '#') break;
        ++n;
    }
    return n;
}

inline VfUiVec2 measure_text(const VfControlsImGuiApi& ui, const char* txt, float fs) {
    if (!txt || !txt[0]) return {0.0f, fs};
    if (ui.calc_text_size) {
        const VfUiVec2 s = ui.calc_text_size(txt, nullptr, true, -1.0f);
        if (s.x > 0.0f && s.y > 0.0f) return s;
    }
    return {static_cast<float>(visible_cstr_len(txt)) * fs * 0.56f, fs * 1.15f};
}

// Dirt Town's paper_button computes width = text_width + arg4 * font_size (em padding, NOT pixels).
inline float paper_button_em_pad(const VfControlsImGuiApi& ui, const char* label, float target_px, float unit) {
    const float tw = measure_text(ui, label, unit).x;
    const float safe_unit = maxf(12.0f, unit);
    const float max_em = maxf(0.45f, target_px / safe_unit);
    return clampf((target_px - tw) / safe_unit, 0.35f, max_em);
}

inline bool paper_button_sized(const VfControlsImGuiApi& ui, const char* label, uint32_t style,
                               uint8_t active, float target_px, float unit) {
    const float pad_em = paper_button_em_pad(ui, label, target_px, unit);
    return ui.paper_button(label, style, active, pad_em, nullptr);
}

inline void format_cell_id(const char* tag, int a, int c, int s, char* out, size_t cap) {
    if (!out || cap == 0u) return;
    out[0] = '\0';
    bind_detail::StrCursor sc{out, cap, 0u};
    sc.puts(tag);
    sc.put('_');
    sc.put_u32(static_cast<uint32_t>(a));
    sc.put('_');
    sc.put_u32(static_cast<uint32_t>(c));
    sc.put('_');
    sc.put_u32(static_cast<uint32_t>(s));
}

inline void format_bind_button_label(const char* id_tag, BindSlot b, bool capturing, char* out, size_t cap) {
    if (!out || cap == 0u) return;
    out[0] = '\0';
    bind_detail::StrCursor sc{out, cap, 0u};
    if (capturing) {
        sc.puts("...###");
    } else {
        char disp[32]{};
        format_bind(b, disp, static_cast<int>(sizeof(disp)));
        sc.puts(disp);
        sc.puts("###");
    }
    sc.puts(id_tag);
}

} // namespace ctrl_ui_detail

/* Render Vehicle Framework's native Dirt Town Paper-UI preset banner, capture strip, and
 * 4 collapsible rebindable sections inside the scrollable CONTROLS container.
 * Returns true if any binding or layout preset changed and should be saved to
 * settings.vehicle_framework.toml. */
inline bool draw_vf_controls_sections(
    const VfControlsImGuiApi& ui,
    VfControlsUiContext& ctx,
    VfBindings& bindings,
    bool settings_ready,
    const DtControlsUiApi* coord = nullptr
) {
    if (!ui.cursor || !ui.set_cursor || !ui.available || !ui.font_size || !ui.draw_label
        || !ui.paper_button || !ui.dummy || !ui.push_id || !ui.pop_id) {
        return false;
    }

    bool changed = false;
    const float unit = maxf(12.0f, ui.font_size());
    const float avail_w = ui.available().x;
    if (avail_w < 220.0f) return false;
    if (!settings_ready) {
        const VfUiVec2 pos = ui.cursor();
        ui.draw_label(0, {pos.x, pos.y + unit * 0.25f}, "Waiting for Vehicle Framework settings", 0.0f, 0);
        ui.dummy({avail_w, unit * 1.55f});
        return false;
    }

    void* dl = ui.get_window_drawlist ? ui.get_window_drawlist() : nullptr;

    constexpr uint32_t kRule    = ctrl_ui_detail::abgr(120, 108, 86, 96);
    constexpr uint32_t kAccent  = ctrl_ui_detail::abgr(212, 62, 34, 210);
    constexpr uint32_t kMutedBg = ctrl_ui_detail::abgr(226, 215, 180, 120);
    constexpr uint32_t kCapBg   = ctrl_ui_detail::abgr(248, 224, 210, 200);

    ui.push_id("vf_controls_root");

    // Synchronize fold/open with Dirt Town's top "open all / fold all" button ([state + 0x08]).
    if (ctx.active_state) {
        const uint32_t cur_fold = *reinterpret_cast<const uint32_t*>(
            static_cast<const uint8_t*>(ctx.active_state) + 0x08u);
        if (!ctx.have_prev_fold) {
            ctx.prev_fold_mask = cur_fold;
            ctx.have_prev_fold = true;
        } else if (cur_fold != ctx.prev_fold_mask) {
            const bool all_open = (cur_fold != 0u);
            for (int s = 0; s < VfSectionCount; ++s) ctx.sec_open[s] = all_open;
            ctx.prev_fold_mask = cur_fold;
        }
    }

    // Small breathing space after vanilla/sibling sections when viewing Everything.
    if (!ctx.is_our_filter_active(coord)) {
        ui.dummy({avail_w, unit * 0.55f});
    }

    // 1. Quick Preset Switcher Banner: title on top row + responsive 3x2 (or 2x3 at 200% scale) grid.
    {
        const VfUiVec2 p0 = ui.cursor();
        const float pad = unit * 0.55f;
        const float gap = unit * 0.42f;
        const float pre_avail = maxf(60.0f, avail_w - pad * 2.0f);
        const float min_pre_btn_w = ctrl_ui_detail::measure_text(ui, "Dual-Stick ISO", unit).x + unit * 0.42f;
        const int pre_cols = (pre_avail >= 3.0f * min_pre_btn_w + 2.0f * gap) ? 3 : 2;
        const int pre_rows = (pre_cols == 3) ? 2 : 3;
        const float row_stride = unit * 1.85f;
        const float row0_y = p0.y + unit * 1.60f;
        const float box_h = (row0_y - p0.y) + static_cast<float>(pre_rows - 1) * row_stride + unit * 1.85f;

        if (dl && ui.add_rect_filled && ui.add_rect) {
            ui.add_rect_filled(dl, p0, {p0.x + avail_w, p0.y + box_h}, kMutedBg, 2.0f, 0);
            ui.add_rect(dl, p0, {p0.x + avail_w, p0.y + box_h}, kRule, 2.0f, 1.0f, 0);
        }

        ui.draw_label(2, {p0.x + pad, p0.y + unit * 0.32f}, "VEHICLE FRAMEWORK CONTROL PRESET", 0.0f, 0);

        const float btn_w = maxf(10.0f, (pre_avail - static_cast<float>(pre_cols - 1) * gap) / static_cast<float>(pre_cols));
        const float start_x = p0.x + pad;

        auto preset_btn = [&](int idx, SkidControlLayout lay, const char* lbl) {
            const int col = idx % pre_cols;
            const int row = idx / pre_cols;
            ui.set_cursor({start_x + static_cast<float>(col) * (btn_w + gap), row0_y + static_cast<float>(row) * row_stride});
            const uint8_t active = (bindings.layout == lay) ? 1u : 0u;
            if (ctrl_ui_detail::paper_button_sized(ui, lbl, 0u, active, btn_w, unit)) {
                bindings.apply_layout_preset(lay);
                changed = true;
            }
        };

        preset_btn(0, SkidControlLayout::ClassicKb,    "DirtTown Dozer###vf_pre_dozer");
        preset_btn(1, SkidControlLayout::FarmSimMouse, "FarmSim Mouse###vf_pre_farm");
        preset_btn(2, SkidControlLayout::TrackLevers,  "Track Levers###vf_pre_track");
        preset_btn(3, SkidControlLayout::PadHoldLb,    "Pad Hold LB###vf_pre_padlb");
        preset_btn(4, SkidControlLayout::DualStickIso, "Dual-Stick ISO###vf_pre_iso");

        const int rst_col = 5 % pre_cols;
        const int rst_row = 5 / pre_cols;
        ui.set_cursor({start_x + static_cast<float>(rst_col) * (btn_w + gap), row0_y + static_cast<float>(rst_row) * row_stride});
        if (ctrl_ui_detail::paper_button_sized(ui, "Reset All###vf_pre_rst", 1u, 0u, btn_w, unit)) {
            bindings.apply_defaults(SkidControlLayout::ClassicKb);
            ctx.capture.cancel();
            changed = true;
        }

        ui.set_cursor({p0.x, p0.y + box_h + unit * 0.45f});
        ui.dummy({avail_w, 1.0f});
    }

    char scratch[144]{};

    // 2. Active Key / Mouse / Gamepad (incl. LB+Button Chord) Capture Prompt Strip.
    if (ctx.capture.active && ctx.capture.action < VfActionCount) {
        const VfUiVec2 cp = ui.cursor();
        const float ch = unit * 1.75f;
        if (dl && ui.add_rect_filled && ui.add_rect) {
            ui.add_rect_filled(dl, cp, {cp.x + avail_w, cp.y + ch}, kCapBg, 2.0f, 0);
            ui.add_rect(dl, cp, {cp.x + avail_w, cp.y + ch}, kAccent, 2.0f, 1.5f, 0);
        }
        scratch[0] = '\0';
        bind_detail::StrCursor msg{scratch, sizeof(scratch), 0u};
        if (ctx.capture.column == 0u) {
            msg.puts("Listening (Keyboard/Mouse) for: ");
        } else if (ctx.capture.lb_chord_armed) {
            msg.puts("Holding LB + press 2nd button (or release LB) for: ");
        } else {
            msg.puts("Listening (Gamepad or LB+Btn) for: ");
        }
        msg.puts(kVfActionDefs[ctx.capture.action].label);
        msg.puts("  [Esc cancels]");
        ui.draw_label(2, {cp.x + unit * 0.55f, cp.y + unit * 0.25f}, scratch, 0.0f, 0);
        ui.set_cursor({cp.x, cp.y + ch + unit * 0.30f});
        ui.dummy({avail_w, 1.0f});
    }

    // 3. Render 4 collapsible sections with guaranteed non-overlapping columns at 100%..200% UI scale.
    const float row_h = unit * 1.75f;
    const float hdr_h = unit * 1.95f;
    const float pad_r = unit * 0.45f;
    const float col_gap = unit * 0.55f;
    const float gap = unit * 0.18f;
    const float max_lbl_w = ctrl_ui_detail::measure_text(ui, "Winch attach / release", unit).x;
    const float min_bind_w = ctrl_ui_detail::measure_text(ui, "LB+D-Right", unit).x + unit * 0.40f;
    const float clr_w = maxf(unit * 1.35f, ctrl_ui_detail::measure_text(ui, "x", unit).x + unit * 0.40f);
    const float label_col_w = clampf(max_lbl_w + unit * 0.90f, avail_w * 0.28f, avail_w * 0.42f);
    const float group_w = maxf(24.0f, (avail_w - label_col_w - pad_r - col_gap) * 0.5f);
    const float btn_bind_w = maxf(10.0f, (group_w - clr_w - gap * 2.0f) * 0.5f);
    const bool stacked_rows = (btn_bind_w < min_bind_w);
    const float col_kb_x = label_col_w;
    const float col_pad_x = col_kb_x + group_w + col_gap;
    const float stack_tag_w = maxf(unit * 2.6f, ctrl_ui_detail::measure_text(ui, "PAD", unit).x + unit * 0.55f);
    const float stack_btn_w = maxf(10.0f, (avail_w - stack_tag_w - pad_r - clr_w - gap * 2.0f) * 0.5f);

    char lbl[48]{};
    char idbuf[24]{};

    for (uint8_t sec = 0u; sec < VfSectionCount; ++sec) {
        const VfUiVec2 hp = ui.cursor();
        scratch[0] = '\0';
        bind_detail::StrCursor hlbl{scratch, sizeof(scratch), 0u};
        hlbl.puts(ctx.sec_open[sec] ? "-  " : "+  ");
        hlbl.puts(vf_section_title(sec));
        hlbl.puts("###vf_sec_");
        hlbl.put_u32(sec);

        ui.set_cursor(hp);
        if (ctrl_ui_detail::paper_button_sized(ui, scratch, 0u, ctx.sec_open[sec] ? 1u : 0u, avail_w, unit)) {
            ctx.sec_open[sec] = !ctx.sec_open[sec];
        }
        ui.set_cursor({hp.x, hp.y + hdr_h + unit * 0.20f});
        ui.dummy({avail_w, 1.0f});

        if (!ctx.sec_open[sec]) continue;

        // Column headers matching Dirt Town style
        if (!stacked_rows) {
            const VfUiVec2 chp = ui.cursor();
            ui.draw_label(3, {chp.x + unit * 0.35f, chp.y}, "ACTION", 0.0f, 0);
            ui.draw_label(3, {chp.x + col_kb_x, chp.y}, "KEYBOARD & MOUSE", 0.0f, 0);
            ui.draw_label(3, {chp.x + col_pad_x, chp.y}, "GAMEPAD", 0.0f, 0);
            if (dl && ui.add_line) {
                const float ry = chp.y + unit * 1.15f;
                ui.add_line(dl, {chp.x, ry}, {chp.x + avail_w, ry}, kRule, 1.0f);
            }
            ui.set_cursor({chp.x, chp.y + unit * 1.35f});
            ui.dummy({avail_w, 1.0f});
        }

        for (int a = 0; a < VfActionCount; ++a) {
            if (kVfActionDefs[a].section != sec) continue;
            const VfUiVec2 rp = ui.cursor();
            const float rx0 = rp.x;
            const float ry0 = rp.y;

            const float kb_x = stacked_rows ? (rx0 + stack_tag_w) : (rx0 + col_kb_x);
            const float kb_y = stacked_rows ? (ry0 + unit * 1.35f) : ry0;
            const float pd_x = stacked_rows ? (rx0 + stack_tag_w) : (rx0 + col_pad_x);
            const float pd_y = stacked_rows ? (kb_y + row_h) : ry0;
            const float bw = stacked_rows ? stack_btn_w : btn_bind_w;

            ui.draw_label(2, {rx0 + unit * 0.35f, ry0 + unit * 0.20f}, kVfActionDefs[a].label, 0.0f, 0);
            if (stacked_rows) {
                ui.draw_label(3, {rx0 + unit * 0.45f, kb_y + unit * 0.20f}, "KB", 0.0f, 0);
                ui.draw_label(3, {rx0 + unit * 0.45f, pd_y + unit * 0.20f}, "PAD", 0.0f, 0);
            }

            // Column 0: Keyboard & Mouse (Primary, Alt) + Clear
            for (int s = 0; s < 2; ++s) {
                const bool is_cap = ctx.capture.active && ctx.capture.action == a
                                 && ctx.capture.column == 0u && ctx.capture.slot == s;
                ctrl_ui_detail::format_cell_id("vkb", a, 0, s, idbuf, sizeof(idbuf));
                ctrl_ui_detail::format_bind_button_label(idbuf, bindings.actions[a].kb[s], is_cap, lbl, sizeof(lbl));
                ui.set_cursor({kb_x + static_cast<float>(s) * (bw + gap), kb_y});
                if (ctrl_ui_detail::paper_button_sized(ui, lbl, 0u, is_cap ? 1u : 0u, bw, unit)) {
                    if (is_cap) ctx.capture.cancel();
                    else ctx.capture.begin(static_cast<uint8_t>(a), 0u, static_cast<uint8_t>(s));
                }
            }
            {
                idbuf[0] = '\0';
                bind_detail::StrCursor cl{idbuf, sizeof(idbuf), 0u};
                cl.puts("x###vckb_");
                cl.put_u32(static_cast<uint32_t>(a));
                ui.set_cursor({kb_x + 2.0f * (bw + gap), kb_y});
                if (ctrl_ui_detail::paper_button_sized(ui, idbuf, 0u, 0u, clr_w, unit)) {
                    bindings.clear_kb_binds(static_cast<uint8_t>(a));
                    ctx.capture.cancel();
                    changed = true;
                }
            }

            // Column 1: Gamepad (Primary, Alt) + Clear
            for (int s = 0; s < 2; ++s) {
                const bool is_cap = ctx.capture.active && ctx.capture.action == a
                                 && ctx.capture.column == 1u && ctx.capture.slot == s;
                ctrl_ui_detail::format_cell_id("vpd", a, 1, s, idbuf, sizeof(idbuf));
                ctrl_ui_detail::format_bind_button_label(idbuf, bindings.actions[a].pad[s], is_cap, lbl, sizeof(lbl));
                ui.set_cursor({pd_x + static_cast<float>(s) * (bw + gap), pd_y});
                if (ctrl_ui_detail::paper_button_sized(ui, lbl, 0u, is_cap ? 1u : 0u, bw, unit)) {
                    if (is_cap) ctx.capture.cancel();
                    else ctx.capture.begin(static_cast<uint8_t>(a), 1u, static_cast<uint8_t>(s));
                }
            }
            {
                idbuf[0] = '\0';
                bind_detail::StrCursor cl{idbuf, sizeof(idbuf), 0u};
                cl.puts("x###vcpd_");
                cl.put_u32(static_cast<uint32_t>(a));
                ui.set_cursor({pd_x + 2.0f * (bw + gap), pd_y});
                if (ctrl_ui_detail::paper_button_sized(ui, idbuf, 0u, 0u, clr_w, unit)) {
                    bindings.clear_pad_binds(static_cast<uint8_t>(a));
                    ctx.capture.cancel();
                    changed = true;
                }
            }

            const float end_y = stacked_rows ? (pd_y + row_h) : (ry0 + row_h);
            if (dl && ui.add_line) {
                const float sy = end_y - 1.0f;
                ui.add_line(dl, {rx0 + unit * 0.25f, sy}, {rx0 + avail_w - unit * 0.25f, sy}, kRule, 1.0f);
            }
            ui.set_cursor({rx0, end_y + unit * 0.14f});
            ui.dummy({avail_w, 1.0f});
        }

        ui.dummy({avail_w, unit * 0.45f});
    }

    ui.pop_id();
    return changed;
}

} // namespace dt_vf
