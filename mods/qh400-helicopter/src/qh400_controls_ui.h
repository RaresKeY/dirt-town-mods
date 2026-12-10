#pragma once
// Native Dirt Town Paper-UI Helicopter sections injected inside the game's CONTROLS menu.
// Uses Dirt Town's own clipped window drawlist, fonts, paper buttons, checkboxes, and headers.

#include <stddef.h>
#include <stdint.h>

#if __has_include("dt_controls_ui_api.h")
#include "dt_controls_ui_api.h"
#else
#include "../../../sdk/dt_controls_ui_api.h"
#endif
#include "qh400_bindings.h"
#include "qh400_hud.h"

namespace qh_ui {

struct CaptureState {
    bool active = false;
    uint8_t action = 0;
    uint8_t column = 0; // 0 = KB/Mouse, 1 = Gamepad
    uint8_t slot = 0;   // 0 = Primary, 1 = Alt
    uint8_t debounce_frames = 0;
    float prev_pad_axes[6]{};
};

struct ControlsUiContext {
    static constexpr const char* kFilterId = "qh400_helicopter";
    static constexpr const char* kFilterLabel = "helicopter";

    bool heli_filter_only = false; // Local fallback when "dt.controls_ui" v1 is absent
    bool in_showing_combo = false;
    bool state_masked_14 = false;
    void* active_state = nullptr;
    uint32_t prev_fold_mask = 0;
    bool have_prev_fold = false;

    bool sec_open[qh::SecCount] = {true, true, false};
    CaptureState capture{};

    static bool has_valid_coord(const DtControlsUiApi* svc) {
        return svc != nullptr
            && svc->api_version == DT_CONTROLS_UI_API_VERSION
            && DT_CONTROLS_UI_HAS_FIELD(svc, clear_if_vanilla_changed)
            && svc->set_active_filter != nullptr
            && svc->get_active_filter != nullptr
            && svc->is_filter_active != nullptr
            && svc->clear_if_vanilla_changed != nullptr;
    }

    bool is_mine(const DtControlsUiApi* svc) const {
        if (has_valid_coord(svc)) {
            return svc->is_filter_active(kFilterId) != 0u;
        }
        return heli_filter_only;
    }

    bool any_mod_filter_active(const DtControlsUiApi* svc) const {
        if (has_valid_coord(svc)) {
            const char* active = svc->get_active_filter();
            return active != nullptr && active[0] != '\0';
        }
        return heli_filter_only;
    }

    void select_mine(const DtControlsUiApi* svc) {
        if (has_valid_coord(svc)) {
            svc->set_active_filter(kFilterId);
        }
        heli_filter_only = true;
    }

    void clear_active_filter(const DtControlsUiApi* svc) {
        if (has_valid_coord(svc)) {
            svc->set_active_filter(nullptr);
        }
        heli_filter_only = false;
    }

    void open_all_sections() {
        for (int s = 0; s < qh::SecCount; ++s) sec_open[s] = true;
    }

    // Step 1a: Entry of hook_controls_panel — clear active mod filter if vanilla category changed.
    void on_panel_begin(void* state, const DtControlsUiApi* svc) {
        active_state = state;
        in_showing_combo = false;
        state_masked_14 = false;
        auto* showing_ptr = state ? static_cast<int32_t*>(state) : nullptr;
        if (showing_ptr) {
            if (has_valid_coord(svc)) {
                svc->clear_if_vanilla_changed(*showing_ptr);
            } else if (heli_filter_only && *showing_ptr >= 0 && *showing_ptr != DT_CONTROLS_UI_SHOWING_MOD_MASK) {
                heli_filter_only = false;
            }
        }
    }

    // Step 1b: Exit of hook_controls_panel — restore temporary 14 / -2 sentinel back to -1.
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

    // Step 2a: Replace "##view" combo preview label when our filter is active.
    const char* on_showing_begin_preview(const char* preview, const DtControlsUiApi* svc) const {
        return is_mine(svc) ? kFilterLabel : preview;
    }

    // Step 2b: When "##view" combo opens and ANY mod filter is active while *showing_ptr == -1,
    // guard with -2 so vanilla's "everything" item is not highlighted.
    void on_showing_combo_opened(const DtControlsUiApi* svc) {
        in_showing_combo = true;
        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        if (showing_ptr && any_mod_filter_active(svc)
            && *showing_ptr == DT_CONTROLS_UI_SHOWING_EVERYTHING) {
            *showing_ptr = DT_CONTROLS_UI_SHOWING_COMBO_GUARD;
        }
    }

    // Step 3: Process "helicopter" selectable click inside "##view" without clobbering sibling mods' -2 pick.
    void on_showing_end_result(bool picked_heli, const DtControlsUiApi* svc) {
        in_showing_combo = false;
        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        if (picked_heli) {
            select_mine(svc);
            if (showing_ptr) *showing_ptr = DT_CONTROLS_UI_SHOWING_COMBO_GUARD;
            open_all_sections();
        } else if (showing_ptr && *showing_ptr >= DT_CONTROLS_UI_SHOWING_EVERYTHING) {
            if (any_mod_filter_active(svc)) {
                clear_active_filter(svc);
            }
        }
    }

    // Step 4: Temporarily mask *showing_ptr = 14 before vanilla's category filter loop when ANY mod filter is active.
    void on_before_filter(const DtControlsUiApi* svc) {
        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        if (!showing_ptr) return;
        if (any_mod_filter_active(svc)
            && (*showing_ptr == DT_CONTROLS_UI_SHOWING_EVERYTHING
                || *showing_ptr == DT_CONTROLS_UI_SHOWING_COMBO_GUARD)) {
            *showing_ptr = DT_CONTROLS_UI_SHOWING_MOD_MASK;
            state_masked_14 = true;
        }
    }

    // Step 5: Restore 14 / -2 -> -1 and decide whether QH-400 sections render in scroll_end.
    bool on_scroll_end_should_draw(const DtControlsUiApi* svc) {
        auto* showing_ptr = active_state ? static_cast<int32_t*>(active_state) : nullptr;
        if (showing_ptr && (state_masked_14
                            || *showing_ptr == DT_CONTROLS_UI_SHOWING_MOD_MASK
                            || *showing_ptr == DT_CONTROLS_UI_SHOWING_COMBO_GUARD)) {
            *showing_ptr = DT_CONTROLS_UI_SHOWING_EVERYTHING;
            state_masked_14 = false;
        }
        const int32_t showing = showing_ptr ? *showing_ptr : DT_CONTROLS_UI_SHOWING_EVERYTHING;
        return is_mine(svc) || (!any_mod_filter_active(svc) && showing == DT_CONTROLS_UI_SHOWING_EVERYTHING);
    }

    // Step 6: Auto-showing hook — select "qh400_helicopter" when flying, and ONLY clear if ours was active.
    int32_t on_auto_showing(bool in_heli, int32_t stock_res, const DtControlsUiApi* svc) {
        if (in_heli) {
            select_mine(svc);
            open_all_sections();
            return DT_CONTROLS_UI_SHOWING_EVERYTHING;
        }
        if (is_mine(svc)) {
            clear_active_filter(svc);
        }
        return stock_res;
    }
};

inline const char* section_title(uint8_t sec) {
    switch (sec) {
        case qh::SecFlight:   return "HELICOPTER - FLIGHT";
        case qh::SecSwitches: return "HELICOPTER - SWITCHES & SYSTEMS";
        case qh::SecCamera:   return "HELICOPTER - CAMERA & SETUP";
        default:              return "HELICOPTER";
    }
}

inline void format_bind_button_label(const char* prefix_id, qh::BindSlot b, bool capturing, char* out, int cap) {
    qh_hud::StrBuf sb{};
    sb.clear();
    if (capturing) {
        sb.puts("...###");
    } else {
        char disp[32]{};
        qh::format_bind(b, disp, sizeof(disp));
        sb.puts(disp);
        sb.puts("###");
    }
    sb.puts(prefix_id);
    int i = 0;
    while (sb.data[i] && i + 1 < cap) {
        out[i] = sb.data[i];
        ++i;
    }
    out[i] = '\0';
}

inline void format_cell_id(const char* tag, int a, int c, int s, char* out, int cap) {
    qh_hud::StrBuf sb{};
    sb.clear();
    sb.puts(tag);
    sb.put('_');
    sb.put_int(a);
    sb.put('_');
    sb.put_int(c);
    sb.put('_');
    sb.put_int(s);
    int i = 0;
    while (sb.data[i] && i + 1 < cap) {
        out[i] = sb.data[i];
        ++i;
    }
    out[i] = '\0';
}

// Dirt Town's paper_button computes width = text_width + arg4 * font_size (em padding, NOT pixels).
// Convert a desired pixel target width into the exact em-padding multiplier so columns stay aligned.
inline float paper_button_em_pad(const qh_hud::ImGuiApi& ui, const char* label, float target_px, float unit) {
    const float tw = qh_hud::measure_text(ui, label, unit).x;
    const float safe_unit = qh::maxf(12.0f, unit);
    const float max_em = qh::maxf(0.45f, target_px / safe_unit);
    return qh::clampf((target_px - tw) / safe_unit, 0.35f, max_em);
}

inline bool paper_button_sized(const qh_hud::ImGuiApi& ui, const char* label, uint32_t style,
                               uint8_t active, float target_px, float unit) {
    const float pad_em = paper_button_em_pad(ui, label, target_px, unit);
    return ui.paper_button(label, style, active, pad_em, nullptr);
}

// Draws Helicopter sections inside Dirt Town's scrollable CONTROLS container.
// Returns true if any binding or setup option changed and should be persisted to settings.qh400.toml.
inline bool draw_helicopter_controls_sections(
    const qh_hud::ImGuiApi& ui,
    ControlsUiContext& ctx,
    qh::HeliBindings& bindings,
    qh::ControlLayout& heli_layout,
    const DtControlsUiApi* svc = nullptr)
{
    if (!ui.cursor || !ui.set_cursor || !ui.available || !ui.font_size || !ui.draw_label
        || !ui.paper_button || !ui.dummy || !ui.push_id || !ui.pop_id) {
        return false;
    }

    bool changed = false;
    const float unit = qh::maxf(12.0f, ui.font_size());
    const float avail_w = ui.available().x;
    if (avail_w < 220.0f) return false;

    void* dl = ui.get_window_drawlist ? ui.get_window_drawlist() : nullptr;

    constexpr uint32_t kRule   = qh_hud::abgr(120, 108, 86, 96);
    constexpr uint32_t kAccent = qh_hud::abgr(212, 62, 34, 210);
    constexpr uint32_t kMutedBg = qh_hud::abgr(226, 215, 180, 120);

    ui.push_id("qh400_controls_root");

    // Synchronize fold/open with Dirt Town's top "open all / fold all" button ([state + 0x08]).
    if (ctx.active_state) {
        uint32_t cur_fold = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(ctx.active_state) + 0x08u);
        if (!ctx.have_prev_fold) {
            ctx.prev_fold_mask = cur_fold;
            ctx.have_prev_fold = true;
        } else if (cur_fold != ctx.prev_fold_mask) {
            bool all_open = (cur_fold != 0u);
            for (int s = 0; s < qh::SecCount; ++s) ctx.sec_open[s] = all_open;
            ctx.prev_fold_mask = cur_fold;
        }
    }

    // Small breathing space after vanilla sections when in Everything view
    if (!ctx.is_mine(svc)) {
        ui.dummy({avail_w, unit * 0.55f});
    }

    // Quick Header Banner: title on top row, 4 preset buttons cleanly below, mouse cyclic + invert Y on row 3.
    {
        const qh_hud::Vec2 p0 = ui.cursor();
        const float pad = unit * 0.55f;
        const float gap = unit * 0.42f;
        const float preset_row_y = p0.y + unit * 1.60f;
        const float row2_y = p0.y + unit * 3.45f;

        const float mc_lbl_w = qh_hud::measure_text(ui, "Mouse cyclic stick:", unit).x;
        const bool stack_mouse = (avail_w < mc_lbl_w + unit * 20.0f);
        const float inv_y = stack_mouse ? (row2_y + unit * 1.75f) : row2_y;
        const float box_h = (inv_y - p0.y) + unit * 1.85f;

        if (dl && ui.add_rect_filled && ui.add_rect) {
            ui.add_rect_filled(dl, p0, {p0.x + avail_w, p0.y + box_h}, kMutedBg, 2.0f, 0);
            ui.add_rect(dl, p0, {p0.x + avail_w, p0.y + box_h}, kRule, 2.0f, 1.0f, 0);
        }

        ui.draw_label(2, {p0.x + pad, p0.y + unit * 0.32f}, "QH-400 HELICOPTER PRESET", 0.0f, 0);

        const float pre_avail = avail_w - pad * 2.0f;
        const float btn_w = qh::maxf(unit * 4.2f, (pre_avail - gap * 3.0f) * 0.25f);
        const float start_x = p0.x + pad;

        auto preset_btn = [&](int idx, qh::ControlLayout lay, const char* lbl) {
            ui.set_cursor({start_x + static_cast<float>(idx) * (btn_w + gap), preset_row_y});
            uint8_t active = (bindings.layout == lay) ? 1u : 0u;
            if (paper_button_sized(ui, lbl, 0, active, btn_w, unit)) {
                bindings.apply_flight_preset(lay);
                heli_layout = lay;
                changed = true;
            }
        };
        preset_btn(0, qh::ControlLayout::DualHand,     "Dual-Hand###qh_pre_dh");
        preset_btn(1, qh::ControlLayout::FarmSimMouse, "Farm-Sim Mouse###qh_pre_fs");
        preset_btn(2, qh::ControlLayout::ClassicWasd,  "Classic WASD###qh_pre_cl");

        ui.set_cursor({start_x + 3.0f * (btn_w + gap), preset_row_y});
        if (paper_button_sized(ui, "Reset All###qh_pre_rst", 1, 0, btn_w, unit)) {
            bindings.reset_all(qh::ControlLayout::DualHand);
            heli_layout = qh::ControlLayout::DualHand;
            ctx.capture.active = false;
            changed = true;
        }

        // Mouse cyclic behavior + Invert mouse Y
        ui.draw_label(3, {p0.x + pad, row2_y + unit * 0.16f}, "Mouse cyclic stick:", 0.0f, 0);

        const float mc_x = p0.x + pad + mc_lbl_w + unit * 0.6f;
        const float mc_w = qh::clampf(stack_mouse ? (avail_w - pad - mc_x + p0.x) : (avail_w * 0.30f), unit * 8.0f, unit * 16.0f);
        ui.set_cursor({mc_x, row2_y});
        qh_hud::StrBuf mc_lbl{};
        mc_lbl.clear();
        mc_lbl.puts(qh::mouse_cyclic_name(bindings.mouse_cyclic));
        mc_lbl.puts("###qh_mouse_cyc");
        if (paper_button_sized(ui, mc_lbl.data, 0, 0, mc_w, unit)) {
            bindings.mouse_cyclic = static_cast<qh::MouseCyclicMode>(
                (static_cast<uint8_t>(bindings.mouse_cyclic) + 1u) % static_cast<uint8_t>(qh::MouseCyclicMode::Count));
            changed = true;
        }

        if (ui.checkbox) {
            ui.set_cursor({stack_mouse ? (p0.x + pad) : qh::maxf(mc_x + mc_w + unit * 0.8f, p0.x + avail_w * 0.65f), inv_y + unit * 0.05f});
            bool inv = bindings.invert_mouse_y;
            if (ui.checkbox("Invert mouse Y###qh_inv_y", &inv)) {
                bindings.invert_mouse_y = inv;
                changed = true;
            }
        }

        ui.set_cursor({p0.x, p0.y + box_h + unit * 0.45f});
        ui.dummy({avail_w, 1.0f});
    }

    // Active capture prompt strip
    if (ctx.capture.active && ctx.capture.action < qh::ActionCount) {
        const qh_hud::Vec2 cp = ui.cursor();
        const float ch = unit * 1.75f;
        if (dl && ui.add_rect && ui.add_rect_filled) {
            ui.add_rect_filled(dl, cp, {cp.x + avail_w, cp.y + ch}, qh_hud::abgr(248, 224, 210, 200), 2.0f, 0);
            ui.add_rect(dl, cp, {cp.x + avail_w, cp.y + ch}, kAccent, 2.0f, 1.5f, 0);
        }
        qh_hud::StrBuf msg{};
        msg.clear();
        msg.puts(ctx.capture.column == 0 ? "Listening (Keyboard/Mouse) for: " : "Listening (Gamepad) for: ");
        msg.puts(qh::kActionDefs[ctx.capture.action].label);
        msg.puts("  [Esc cancels]");
        ui.draw_label(2, {cp.x + unit * 0.55f, cp.y + unit * 0.25f}, msg.data, 0.0f, 0);
        ui.set_cursor({cp.x, cp.y + ch + unit * 0.30f});
        ui.dummy({avail_w, 1.0f});
    }

    // Render each collapsible Helicopter section with guaranteed non-overlapping columns at 100%..200% UI scale.
    const float row_h = unit * 1.75f;
    const float hdr_h = unit * 1.95f;
    const float pad_r = unit * 0.45f;
    const float col_gap = unit * 0.55f;
    const float gap = unit * 0.18f;
    const float clr_w = unit * 1.35f;
    const float max_lbl_w = qh_hud::measure_text(ui, "Anti-Torque Yaw Right", unit).x;
    const float label_col_w = qh::clampf(max_lbl_w + unit * 0.90f, avail_w * 0.30f, avail_w * 0.44f);
    const float group_w = qh::maxf(unit * 6.5f, (avail_w - label_col_w - pad_r - col_gap) * 0.5f);
    const float btn_bind_w = qh::maxf(unit * 2.4f, (group_w - clr_w - gap * 2.0f) * 0.5f);
    const float col_kb_x = label_col_w;
    const float col_pad_x = col_kb_x + group_w + col_gap;

    for (uint8_t sec = 0; sec < qh::SecCount; ++sec) {
        const qh_hud::Vec2 hp = ui.cursor();
        qh_hud::StrBuf hlbl{};
        hlbl.clear();
        hlbl.puts(ctx.sec_open[sec] ? "-  " : "+  ");
        hlbl.puts(section_title(sec));
        hlbl.puts("###qh_sec_");
        hlbl.put_int(sec);

        ui.set_cursor(hp);
        if (paper_button_sized(ui, hlbl.data, 0, ctx.sec_open[sec] ? 1u : 0u, avail_w, unit)) {
            ctx.sec_open[sec] = !ctx.sec_open[sec];
        }
        ui.set_cursor({hp.x, hp.y + hdr_h + unit * 0.20f});
        ui.dummy({avail_w, 1.0f});

        if (!ctx.sec_open[sec]) continue;

        // Column headers matching Dirt Town style
        {
            const qh_hud::Vec2 chp = ui.cursor();
            ui.draw_label(3, {chp.x + unit * 0.35f, chp.y}, "ACTION", 0.0f, 0);
            ui.draw_label(3, {chp.x + col_kb_x, chp.y}, "KEYBOARD & MOUSE", 0.0f, 0);
            ui.draw_label(3, {chp.x + col_pad_x, chp.y}, "GAMEPAD", 0.0f, 0);
            if (dl && ui.add_line) {
                float ry = chp.y + unit * 1.15f;
                ui.add_line(dl, {chp.x, ry}, {chp.x + avail_w, ry}, kRule, 1.0f);
            }
            ui.set_cursor({chp.x, chp.y + unit * 1.35f});
            ui.dummy({avail_w, 1.0f});
        }

        for (int a = 0; a < qh::ActionCount; ++a) {
            if (qh::kActionDefs[a].section != sec) continue;
            const qh_hud::Vec2 rp = ui.cursor();
            const float rx0 = rp.x;
            const float ry0 = rp.y;

            // Left label
            ui.draw_label(2, {rx0 + unit * 0.35f, ry0 + unit * 0.20f}, qh::kActionDefs[a].label, 0.0f, 0);

            char lbl[48]{};
            char idbuf[24]{};

            // Column 0: KB & Mouse (Primary, Alt) + Clear
            for (int s = 0; s < 2; ++s) {
                bool is_cap = ctx.capture.active && ctx.capture.action == a && ctx.capture.column == 0 && ctx.capture.slot == s;
                format_cell_id("qkb", a, 0, s, idbuf, sizeof(idbuf));
                format_bind_button_label(idbuf, bindings.actions[a].kb[s], is_cap, lbl, sizeof(lbl));
                ui.set_cursor({rx0 + col_kb_x + static_cast<float>(s) * (btn_bind_w + gap), ry0});
                if (paper_button_sized(ui, lbl, 0, is_cap ? 1u : 0u, btn_bind_w, unit)) {
                    ctx.capture.active = !is_cap;
                    ctx.capture.action = static_cast<uint8_t>(a);
                    ctx.capture.column = 0;
                    ctx.capture.slot = static_cast<uint8_t>(s);
                    ctx.capture.debounce_frames = 2;
                }
            }
            {
                qh_hud::StrBuf clid{};
                clid.clear();
                clid.puts("x###qckb_");
                clid.put_int(a);
                ui.set_cursor({rx0 + col_kb_x + 2.0f * (btn_bind_w + gap), ry0});
                if (paper_button_sized(ui, clid.data, 0, 0, clr_w, unit)) {
                    bindings.clear_kb_binds(static_cast<uint8_t>(a));
                    ctx.capture.active = false;
                    changed = true;
                }
            }

            // Column 1: Gamepad (Primary, Alt) + Clear
            for (int s = 0; s < 2; ++s) {
                bool is_cap = ctx.capture.active && ctx.capture.action == a && ctx.capture.column == 1 && ctx.capture.slot == s;
                format_cell_id("qpd", a, 1, s, idbuf, sizeof(idbuf));
                format_bind_button_label(idbuf, bindings.actions[a].pad[s], is_cap, lbl, sizeof(lbl));
                ui.set_cursor({rx0 + col_pad_x + static_cast<float>(s) * (btn_bind_w + gap), ry0});
                if (paper_button_sized(ui, lbl, 0, is_cap ? 1u : 0u, btn_bind_w, unit)) {
                    ctx.capture.active = !is_cap;
                    ctx.capture.action = static_cast<uint8_t>(a);
                    ctx.capture.column = 1;
                    ctx.capture.slot = static_cast<uint8_t>(s);
                    ctx.capture.debounce_frames = 2;
                }
            }
            {
                qh_hud::StrBuf clid{};
                clid.clear();
                clid.puts("x###qcpd_");
                clid.put_int(a);
                ui.set_cursor({rx0 + col_pad_x + 2.0f * (btn_bind_w + gap), ry0});
                if (paper_button_sized(ui, clid.data, 0, 0, clr_w, unit)) {
                    bindings.clear_pad_binds(static_cast<uint8_t>(a));
                    ctx.capture.active = false;
                    changed = true;
                }
            }

            // Faint row separator line
            if (dl && ui.add_line) {
                float sy = ry0 + row_h - 1.0f;
                ui.add_line(dl, {rx0 + unit * 0.25f, sy}, {rx0 + avail_w - unit * 0.25f, sy}, kRule, 1.0f);
            }
            ui.set_cursor({rx0, ry0 + row_h + unit * 0.14f});
            ui.dummy({avail_w, 1.0f});
        }

        ui.dummy({avail_w, unit * 0.45f});
    }

    ui.pop_id();
    return changed;
}

} // namespace qh_ui
