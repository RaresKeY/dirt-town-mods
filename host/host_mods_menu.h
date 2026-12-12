#pragma once
/* Dirt Town Native Mod Loader — Built-in MODS Panel (host_mods_menu.h)
 *
 * Modular freestanding header included by host/host.cpp (version.dll).
 * Zero CRT dependencies, zero DLL imports, stack-frame safe (-Wframe-larger-than=3072).
 * Uses Dirt Town's existing ImGui frame and cream-paper widgets, sharing one unified
 * set of render/title/pause hooks with the host's native MOD SETTINGS submenu.
 */

#include "host_core.h"
#include "../sdk/dt_paper_button.h"

#include <stddef.h>
#include <stdint.h>

namespace dt_host_ui {

struct UiPoint {
    float x;
    float y;
};

struct UiFuncs {
    int16_t (* const* async_key_state)(int32_t);
    void (*same_line)(float, float);
    UiPoint (*cursor)();
    void (*set_cursor)(const UiPoint&);
    UiPoint (*available)();
    float (*font_size)();
    void (*draw_label)(int, UiPoint, const char*, float, int);
    DtPaperButton paper_button;
    uint32_t (*modal_setup)();
    bool (*begin_window)(const char*, bool*, uint32_t);
    void (*end_window)();
    void (*begin_card)(void*, uint32_t, float, uint8_t, uint8_t);
    void (*end_card)(void*);
    void (*header)(const char*, float, const char*, uint32_t, float, uint32_t);
    bool (*close_icon)(const char*);
    bool (*checkbox)(const char*, bool*);
    void (*set_size_constraints)(const UiPoint&, const UiPoint&, void*, void*);
    void* (*get_io)();
    void* (*get_window_drawlist)();
    void (*add_rect_filled)(void*, const UiPoint&, const UiPoint&, uint32_t, float, int);
    void (*add_rect)(void*, const UiPoint&, const UiPoint&, uint32_t, float, float, int);
    void (*add_text)(void*, const UiPoint&, uint32_t, const char*, const char*);
    UiPoint (*calc_text_size)(const char*, const char*, bool, float);
    void (*dummy)(const UiPoint&);
};

struct ModsMenuCallbacks {
    bool (*is_foreground)();
    void (*on_mods_open)();
    uint32_t (*save_ingame)(
        const uint8_t* mod_enabled,
        size_t mod_count,
        const uint8_t* chain_enabled,
        size_t chain_count,
        char* detail_out,
        size_t detail_cap
    );
    bool (*export_diagnostics)(char* detail_out, size_t detail_cap);
    void (*set_suppress_trust_warning)(bool suppress);
};

// The Pause footer is drawn before gameplay's ImGui render (site 1).
// Both panels are mutually exclusive, so only the latest open owns this lifetime.
struct PausePanelLifetime {
    bool footer_seen;
    bool opened_from_pause;
    bool opening;

    void panel_opened() {
        opening = true;
        opened_from_pause = footer_seen;
    }

    bool begin_render(size_t site) {
        if (site != 1u)
            footer_seen = false;
        if (!opened_from_pause || footer_seen)
            return false;
        opened_from_pause = false;
        return true;
    }

    void end_render() {
        // An API call can open Settings before the stock footer runs.
        if (opening)
            opened_from_pause = footer_seen;
        opening = false;
        footer_seen = false;
    }
};

enum class ModsMenuTab : uint8_t {
    Mods = 0u,
    Chainload = 1u,
};

enum class StatusKind : uint8_t {
    Normal = 0u,
    Success = 1u,
    Warn = 2u,
    Error = 3u,
};

struct BadgeStyle {
    const char* text;
    uint32_t bg;
    uint32_t border;
    uint32_t fg;
};

constexpr size_t kModsRowsPerPage = 7u;
constexpr char kDefaultStatus[] = "Changes take effect the next time you launch Dirt Town.";
constexpr char kChainloadTrustWarning[] =
    "Third-party DLLs run with full access on your PC. Only enable DLLs from trusted sources.";

constexpr uint32_t abgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return static_cast<uint32_t>(r)
         | (static_cast<uint32_t>(g) << 8)
         | (static_cast<uint32_t>(b) << 16)
         | (static_cast<uint32_t>(a) << 24);
}

struct ModsMenuState {
    bool ready;
    bool open;
    bool suppress_trust_warning;
    int32_t hotkey_vk;
    ModsMenuTab tab;
    dt_host::ModListFilter filter;

    bool prev_focused;
    bool key_toggle_down;
    bool key_esc_down;
    bool key_up_down;
    bool key_down_down;
    bool key_left_down;
    bool key_right_down;
    bool key_space_down;
    bool key_enter_down;

    size_t mod_page;
    size_t mod_selected_idx;
    size_t chain_page;
    size_t chain_selected_idx;

    uint8_t draft[dt_host::kMaxMods];
    uint8_t chain_draft[dt_host::kMaxChainloadInventory];
    size_t visible_indices[dt_host::kMaxMods];
    size_t visible_count;

    bool any_widget_activated;
    StatusKind status_kind;
    char status_buf[384];
    char label_buf[256];
    char row_issue_buf[256];
    char detail_line1[256];
    char detail_line2[384];
    char detail_line3[256];
    char detail_line4[256];
    char coop_buf[256];
    char zip_banner_buf[192];
    char tab_mods_buf[48];
    char tab_chain_buf[48];
    char filter_btn_buf[48];
    char page_buf[48];
    char hint_buf[192];
    char apply_detail_buf[320];
};

inline void sync_drafts_from_host(
    ModsMenuState& st,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count
) {
    for (size_t i = 0; i < mod_count && i < dt_host::kMaxMods; ++i)
        st.draft[i] = mods[i].enabled ? 1u : 0u;
    for (size_t i = 0; i < chain_count && i < dt_host::kMaxChainloadInventory; ++i)
        st.chain_draft[i] = chainloads[i].enabled ? 1u : 0u;
}

inline void init_mods_menu(
    ModsMenuState& st,
    int32_t hotkey_vk,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count,
    bool suppress_trust_warning = false
) {
    st.open = false;
    st.suppress_trust_warning = suppress_trust_warning;
    st.hotkey_vk = hotkey_vk;
    st.tab = ModsMenuTab::Mods;
    st.filter = dt_host::ModListFilter::All;
    st.prev_focused = false;
    st.key_toggle_down = false;
    st.key_esc_down = false;
    st.key_up_down = false;
    st.key_down_down = false;
    st.key_left_down = false;
    st.key_right_down = false;
    st.key_space_down = false;
    st.key_enter_down = false;
    st.mod_page = 0u;
    st.mod_selected_idx = 0u;
    st.chain_page = 0u;
    st.chain_selected_idx = 0u;
    sync_drafts_from_host(st, mods, mod_count, chainloads, chain_count);
    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kDefaultStatus);
    st.status_kind = StatusKind::Normal;
    st.ready = true;
}

inline void open_mods_menu(
    ModsMenuState& st,
    const ModsMenuCallbacks& cb,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count
) {
    if (cb.on_mods_open)
        cb.on_mods_open();
    sync_drafts_from_host(st, mods, mod_count, chainloads, chain_count);
    if (mod_count == 0u) {
        st.mod_page = 0u;
        st.mod_selected_idx = 0u;
    } else if (st.mod_selected_idx >= mod_count) {
        st.mod_selected_idx = 0u;
    }
    if (chain_count == 0u) {
        st.chain_page = 0u;
        st.chain_selected_idx = 0u;
    } else if (st.chain_selected_idx >= chain_count) {
        st.chain_selected_idx = 0u;
    }
    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kDefaultStatus);
    st.status_kind = StatusKind::Normal;
    st.key_esc_down = true; // Require a fresh ESC press after opening.
    st.open = true;
}

inline void close_mods_menu_discard(
    ModsMenuState& st,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count
) {
    st.open = false;
    sync_drafts_from_host(st, mods, mod_count, chainloads, chain_count);
    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kDefaultStatus);
    st.status_kind = StatusKind::Normal;
}

inline void reset_drafts_in_place(
    ModsMenuState& st,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count
) {
    sync_drafts_from_host(st, mods, mod_count, chainloads, chain_count);
    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), "Unsaved changes reset.");
    st.status_kind = StatusKind::Normal;
}

inline bool has_unsaved_changes(
    const ModsMenuState& st,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count
) {
    for (size_t i = 0; i < mod_count && i < dt_host::kMaxMods; ++i) {
        if ((st.draft[i] != 0u) != mods[i].enabled)
            return true;
    }
    for (size_t i = 0; i < chain_count && i < dt_host::kMaxChainloadInventory; ++i) {
        if ((st.chain_draft[i] != 0u) != chainloads[i].enabled)
            return true;
    }
    return false;
}

inline BadgeStyle badge_for_plugin(const dt_host::DiscoveredPlugin& p) {
    if (p.runtime_active)
        return {"Active", abgr(212, 236, 210, 235), abgr(88, 152, 92, 220), abgr(26, 94, 34, 255)};

    switch (p.skip_reason) {
    case dt_host::SkipReason::Disabled:
        return {"Off", abgr(220, 214, 200, 220), abgr(148, 138, 122, 190), abgr(92, 84, 72, 255)};
    case dt_host::SkipReason::Conflict:
        return {"Conflict", abgr(248, 212, 206, 235), abgr(196, 64, 48, 225), abgr(168, 32, 20, 255)};
    case dt_host::SkipReason::MissingRequirement:
        return {"Missing Req", abgr(250, 232, 192, 235), abgr(196, 132, 34, 225), abgr(142, 80, 10, 255)};
    case dt_host::SkipReason::MissingProvider:
        return {"No Provider", abgr(252, 224, 186, 235), abgr(202, 106, 24, 230), abgr(148, 62, 8, 255)};
    case dt_host::SkipReason::UnsupportedBuild:
        return {"Unsupported", abgr(234, 220, 236, 235), abgr(142, 94, 154, 220), abgr(102, 48, 114, 255)};
    case dt_host::SkipReason::Cycle:
    case dt_host::SkipReason::InitFailed:
        if (dt_host::cstr_contains_ci(p.skip_detail, "no dll")
            || (dt_host::cstr_contains_ci(p.skip_detail, "dll")
                && (dt_host::cstr_contains_ci(p.skip_detail, "missing")
                    || dt_host::cstr_contains_ci(p.skip_detail, "not found")))) {
            return {"No DLL", abgr(216, 224, 234, 235), abgr(102, 124, 152, 220), abgr(54, 74, 102, 255)};
        }
        return {"Failed", abgr(244, 204, 204, 235), abgr(184, 48, 48, 225), abgr(148, 24, 24, 255)};
    case dt_host::SkipReason::None:
    default:
        if (!p.enabled)
            return {"Off", abgr(220, 214, 200, 220), abgr(148, 138, 122, 190), abgr(92, 84, 72, 255)};
        return {"No DLL", abgr(216, 224, 234, 235), abgr(102, 124, 152, 220), abgr(54, 74, 102, 255)};
    }
}

inline bool mp_badge_for_scope(dt_host::MultiplayerScope scope, BadgeStyle& out) {
    switch (scope) {
    case dt_host::MultiplayerScope::ClientOnly:
        out = {"Client", abgr(216, 228, 234, 225), abgr(104, 134, 152, 200), abgr(44, 78, 98, 255)};
        return true;
    case dt_host::MultiplayerScope::AllPlayers:
        out = {"All Players", abgr(244, 228, 198, 225), abgr(178, 130, 56, 205), abgr(122, 78, 18, 255)};
        return true;
    case dt_host::MultiplayerScope::SoloOnly:
        out = {"Solo", abgr(238, 218, 222, 225), abgr(162, 98, 112, 205), abgr(114, 48, 62, 255)};
        return true;
    case dt_host::MultiplayerScope::Unknown:
    default:
        return false;
    }
}

inline BadgeStyle badge_for_chainload(dt_host::ChainloadEntryStatus status) {
    switch (status) {
    case dt_host::ChainloadEntryStatus::Loaded:
        return {"Loaded", abgr(212, 236, 210, 235), abgr(88, 152, 92, 220), abgr(26, 94, 34, 255)};
    case dt_host::ChainloadEntryStatus::Failed:
        return {"Failed", abgr(244, 204, 204, 235), abgr(184, 48, 48, 225), abgr(148, 24, 24, 255)};
    case dt_host::ChainloadEntryStatus::Pending:
        return {"Pending", abgr(216, 224, 234, 235), abgr(102, 124, 152, 220), abgr(54, 74, 102, 255)};
    case dt_host::ChainloadEntryStatus::Disabled:
    default:
        return {"Disabled", abgr(220, 214, 200, 220), abgr(148, 138, 122, 190), abgr(92, 84, 72, 255)};
    }
}

inline UiPoint measure_text(const UiFuncs& ui, const char* txt, float unit) {
    if (!txt || !txt[0])
        return {0.0f, unit};
    if (ui.calc_text_size)
        return ui.calc_text_size(txt, nullptr, true, -1.0f);
    return {static_cast<float>(dt_host::cstr_len(txt)) * unit * 0.52f, unit};
}

inline UiPoint measure_text_n(const UiFuncs& ui, const char* txt, size_t len, float unit) {
    if (!txt || len == 0u)
        return {0.0f, unit};
    if (ui.calc_text_size)
        return ui.calc_text_size(txt, txt + len, true, -1.0f);
    return {static_cast<float>(len) * unit * 0.52f, unit};
}

__attribute__((noinline))
inline size_t layout_wrapped_text(
    const UiFuncs& ui,
    void* dl,
    float x,
    float y,
    float max_w,
    float line_step,
    uint32_t col,
    const char* txt,
    float unit,
    size_t max_lines
) {
    if (!txt || !txt[0] || max_lines == 0u)
        return 0u;
    size_t lines = 0u;
    size_t pos = 0u;
    while (txt[pos] && lines < max_lines) {
        while (txt[pos] == ' ')
            ++pos;
        if (!txt[pos])
            break;
        size_t end = pos;
        size_t last_break = pos;
        while (txt[end] && txt[end] != '\n') {
            const size_t next = end + 1u;
            const float w = measure_text_n(ui, txt + pos, next - pos, unit).x;
            if (w > max_w && end > pos)
                break;
            if (txt[end] == ' ' || txt[end] == ',' || txt[end] == '|')
                last_break = next;
            end = next;
        }
        size_t line_end = end;
        if (txt[end] && txt[end] != '\n' && last_break > pos && lines + 1u < max_lines)
            line_end = last_break;
        size_t trim_end = line_end;
        while (trim_end > pos && txt[trim_end - 1u] == ' ')
            --trim_end;
        if (dl && ui.add_text && trim_end > pos)
            ui.add_text(dl, {x, y + static_cast<float>(lines) * line_step}, col, txt + pos, txt + trim_end);
        ++lines;
        pos = line_end;
        if (txt[pos] == '\n')
            ++pos;
    }
    return lines ? lines : 1u;
}

__attribute__((noinline))
inline void draw_pill(
    const UiFuncs& ui,
    void* dl,
    float right_x,
    float center_y,
    float unit,
    const BadgeStyle& b,
    float& out_left_x
) {
    const UiPoint sz = measure_text(ui, b.text, unit);
    const float pad_x = unit * 0.40f;
    const float pill_h = unit * 1.12f;
    const float pill_w = sz.x + pad_x * 2.0f;
    const float x0 = right_x - pill_w;
    const float y0 = center_y - pill_h * 0.5f;
    out_left_x = x0;
    if (!dl || !ui.add_rect_filled || !ui.add_rect || !ui.add_text)
        return;
    ui.add_rect_filled(dl, {x0, y0}, {x0 + pill_w, y0 + pill_h}, b.bg, 3.0f, 0);
    ui.add_rect(dl, {x0, y0}, {x0 + pill_w, y0 + pill_h}, b.border, 3.0f, 1.0f, 0);
    ui.add_text(dl, {x0 + pad_x, y0 + (pill_h - sz.y) * 0.5f}, b.fg, b.text, nullptr);
}

__attribute__((noinline))
inline void refresh_draft_status(
    ModsMenuState& st,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    size_t focus_idx
) {
    if (focus_idx < mod_count) {
        const uint8_t sev = dt_host::analyze_mod_draft_issue(
            mods, mod_count, st.draft, focus_idx, st.row_issue_buf, sizeof(st.row_issue_buf));
        if (sev == 2u) {
            dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf),
                               mods[focus_idx].name[0] ? mods[focus_idx].name : mods[focus_idx].id);
            dt_host::cstr_append(st.status_buf, sizeof(st.status_buf), " - ");
            dt_host::cstr_append(st.status_buf, sizeof(st.status_buf), st.row_issue_buf);
            st.status_kind = StatusKind::Error;
            return;
        }
    }
    for (size_t i = 0; i < mod_count; ++i) {
        const uint8_t sev = dt_host::analyze_mod_draft_issue(
            mods, mod_count, st.draft, i, st.row_issue_buf, sizeof(st.row_issue_buf));
        if (sev == 2u) {
            dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf),
                               mods[i].name[0] ? mods[i].name : mods[i].id);
            dt_host::cstr_append(st.status_buf, sizeof(st.status_buf), " - ");
            dt_host::cstr_append(st.status_buf, sizeof(st.status_buf), st.row_issue_buf);
            st.status_kind = StatusKind::Error;
            return;
        }
    }
    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kDefaultStatus);
    st.status_kind = StatusKind::Normal;
}

__attribute__((noinline))
inline void rebuild_visible_mods(
    ModsMenuState& st,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count
) {
    st.visible_count = 0u;
    for (size_t i = 0; i < mod_count && i < dt_host::kMaxMods; ++i) {
        const bool has_issue = (st.filter == dt_host::ModListFilter::Issues)
            ? (dt_host::analyze_mod_draft_issue(mods, mod_count, st.draft, i) > 0u)
            : false;
        if (dt_host::mod_matches_filter(mods[i], st.filter, has_issue))
            st.visible_indices[st.visible_count++] = i;
    }
}

__attribute__((noinline))
inline void apply_draft_choices(
    ModsMenuState& st,
    const ModsMenuCallbacks& cb,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count
) {
    st.apply_detail_buf[0] = '\0';
    uint32_t rc = DT_MOD_ERR_INVALID_ARG;
    if (cb.save_ingame) {
        rc = cb.save_ingame(
            st.draft, mod_count,
            st.chain_draft, chain_count,
            st.apply_detail_buf, sizeof(st.apply_detail_buf)
        );
    }
    if (rc == DT_MOD_OK) {
        sync_drafts_from_host(st, mods, mod_count, chainloads, chain_count);
        dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), "Saved. Restart Dirt Town to apply.");
        st.status_kind = StatusKind::Success;
        return;
    }

    st.status_kind = StatusKind::Error;
    if (st.apply_detail_buf[0] != '\0') {
        dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), st.apply_detail_buf);
        return;
    }
    switch (rc) {
    case DT_MOD_ERR_CONFLICT:
        dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), "Two checked mods conflict. Uncheck one and try again.");
        break;
    case DT_MOD_ERR_MISSING_REQUIREMENT:
        dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), "A checked mod requires another mod. Use Fix Deps or enable it.");
        break;
    case DT_MOD_ERR_STALE_CONFIGURATION:
        dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), "Desktop dt_mods.toml changed on disk. Restart Dirt Town.");
        break;
    default:
        dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), "Could not save choices. Try again.");
        break;
    }
}

__attribute__((noinline))
inline void run_fix_deps(
    ModsMenuState& st,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count
) {
    st.apply_detail_buf[0] = '\0';
    const dt_host::FixDepsResult res = dt_host::resolve_missing_dependencies(
        mods, mod_count, st.draft, st.apply_detail_buf, sizeof(st.apply_detail_buf));
    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), st.apply_detail_buf);
    if (res.status == dt_host::FixDepsStatus::Resolved)
        st.status_kind = StatusKind::Success;
    else if (res.status == dt_host::FixDepsStatus::NoOp)
        st.status_kind = StatusKind::Normal;
    else
        st.status_kind = StatusKind::Error;
}

__attribute__((noinline))
inline void draw_tinted_banner(
    const UiFuncs& ui,
    void* dl,
    float width,
    float unit,
    uint32_t bg,
    uint32_t border,
    uint32_t fg,
    const char* text,
    size_t max_lines
) {
    if (!text || !text[0])
        return;
    const UiPoint bp = ui.cursor();
    const float bpad = unit * 0.42f;
    const float line_step = unit * 1.18f;
    const float inner_w = width - bpad * 2.0f;
    const size_t nlines = layout_wrapped_text(ui, nullptr, 0.0f, 0.0f, inner_w, line_step, 0u, text, unit, max_lines);
    const float bh = static_cast<float>(nlines) * line_step + unit * 0.48f;
    if (dl && ui.add_rect_filled && ui.add_rect && ui.add_text) {
        ui.add_rect_filled(dl, bp, {bp.x + width, bp.y + bh}, bg, 3.0f, 0);
        ui.add_rect(dl, bp, {bp.x + width, bp.y + bh}, border, 3.0f, 1.1f, 0);
        layout_wrapped_text(ui, dl, bp.x + bpad, bp.y + unit * 0.25f, inner_w, line_step, fg, text, unit, max_lines);
    } else if (ui.draw_label) {
        ui.draw_label(0, {bp.x, bp.y + unit * 0.18f}, text, width, 0);
    }
    ui.set_cursor({bp.x, bp.y + bh + unit * 0.30f});
    if (ui.dummy)
        ui.dummy({width, 1.0f});
}

__attribute__((noinline))
inline void draw_mods_tab_content(
    ModsMenuState& st,
    const UiFuncs& ui,
    void* dl,
    float width,
    float unit,
    float mx,
    float my,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count
) {
    // Compact Co-op Loadout summary line reflecting live draft selection.
    const dt_host::CoopLoadoutSummary coop = dt_host::summarize_coop_loadout(mods, mod_count, st.draft);
    dt_host::format_coop_loadout_summary(coop, st.coop_buf, sizeof(st.coop_buf));
    uint32_t coop_bg = abgr(226, 222, 206, 175);
    uint32_t coop_border = abgr(148, 138, 118, 175);
    uint32_t coop_fg = abgr(66, 58, 46, 255);
    if (coop.total_enabled > 0u) {
        if (coop.worst_scope == dt_host::MultiplayerScope::AllPlayers) {
            coop_bg = abgr(248, 232, 198, 210);
            coop_border = abgr(186, 132, 42, 210);
            coop_fg = abgr(120, 72, 12, 255);
        } else if (coop.worst_scope == dt_host::MultiplayerScope::SoloOnly) {
            coop_bg = abgr(244, 218, 222, 210);
            coop_border = abgr(170, 92, 108, 210);
            coop_fg = abgr(118, 38, 54, 255);
        } else if (coop.worst_scope == dt_host::MultiplayerScope::ClientOnly) {
            coop_bg = abgr(214, 234, 218, 205);
            coop_border = abgr(88, 146, 98, 205);
            coop_fg = abgr(28, 88, 38, 255);
        }
    }
    draw_tinted_banner(ui, dl, width, unit, coop_bg, coop_border, coop_fg, st.coop_buf, 2u);

    rebuild_visible_mods(st, mods, mod_count);
    const size_t vcount = st.visible_count;
    const size_t total_pages = (vcount == 0u) ? 1u : ((vcount + kModsRowsPerPage - 1u) / kModsRowsPerPage);
    if (st.mod_page >= total_pages)
        st.mod_page = total_pages - 1u;
    const size_t row_start = st.mod_page * kModsRowsPerPage;
    const size_t row_end = (row_start + kModsRowsPerPage < vcount) ? (row_start + kModsRowsPerPage) : vcount;

    int32_t hovered_real = -1;
    const float row_h = unit * 1.62f;

    if (mod_count == 0u) {
        const UiPoint ep = ui.cursor();
        if (ui.draw_label)
            ui.draw_label(0, {ep.x, ep.y + unit * 0.2f}, "No plugins discovered in dt_mods/ or mods/.", 0.0f, 0);
        ui.set_cursor({ep.x, ep.y + row_h});
        if (ui.dummy)
            ui.dummy({width, 1.0f});
    } else if (vcount == 0u) {
        const UiPoint ep = ui.cursor();
        if (ui.draw_label)
            ui.draw_label(0, {ep.x, ep.y + unit * 0.2f}, "No mods match the current filter.", 0.0f, 0);
        ui.set_cursor({ep.x, ep.y + row_h});
        if (ui.dummy)
            ui.dummy({width, 1.0f});
    }

    for (size_t vi = row_start; vi < row_end; ++vi) {
        const size_t i = st.visible_indices[vi];
        const auto& p = mods[i];
        const UiPoint rp = ui.cursor();
        const bool is_sel = (i == st.mod_selected_idx);
        const bool is_hov = (mx >= rp.x && mx <= rp.x + width && my >= rp.y && my <= rp.y + row_h);
        if (is_hov)
            hovered_real = static_cast<int32_t>(i);

        const uint8_t issue_sev = dt_host::analyze_mod_draft_issue(
            mods, mod_count, st.draft, i, st.row_issue_buf, sizeof(st.row_issue_buf));
        const bool dirty_row = ((st.draft[i] != 0u) != p.enabled);

        if (dl && ui.add_rect_filled) {
            if (issue_sev == 2u) {
                ui.add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(248, 220, 214, 150), 2.0f, 0);
                ui.add_rect_filled(dl, rp, {rp.x + 3.0f, rp.y + row_h}, abgr(194, 52, 36, 235), 1.0f, 0);
            } else if (is_sel) {
                ui.add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(232, 220, 188, 175), 2.0f, 0);
                ui.add_rect_filled(dl, rp, {rp.x + 3.0f, rp.y + row_h}, abgr(176, 98, 28, 235), 1.0f, 0);
            } else if (is_hov) {
                ui.add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(236, 226, 200, 115), 2.0f, 0);
            }
        }

        dt_host::cstr_copy(st.label_buf, sizeof(st.label_buf), p.name[0] ? p.name : p.id);
        if (dirty_row)
            dt_host::cstr_append(st.label_buf, sizeof(st.label_buf), " *");
        dt_host::cstr_append(st.label_buf, sizeof(st.label_buf), "###mod_");
        dt_host::cstr_append(st.label_buf, sizeof(st.label_buf), p.id);

        ui.set_cursor({rp.x + unit * 0.35f, rp.y + unit * 0.10f});
        bool enabled = (st.draft[i] != 0u);
        if (ui.checkbox && ui.checkbox(st.label_buf, &enabled)) {
            st.any_widget_activated = true;
            st.draft[i] = enabled ? 1u : 0u;
            st.mod_selected_idx = i;
            refresh_draft_status(st, mods, mod_count, i);
        }

        // Right-aligned pills: [Warning] [MP Scope] [Runtime Status]
        float pill_right = rp.x + width - unit * 0.25f;
        const float row_mid_y = rp.y + row_h * 0.5f;
        const BadgeStyle badge = badge_for_plugin(p);
        draw_pill(ui, dl, pill_right, row_mid_y, unit, badge, pill_right);

        BadgeStyle mp_badge{};
        if (mp_badge_for_scope(p.mp_scope, mp_badge))
            draw_pill(ui, dl, pill_right - unit * 0.26f, row_mid_y, unit, mp_badge, pill_right);

        if (issue_sev == 2u) {
            const bool is_conf = dt_host::cstr_contains_ci(st.row_issue_buf, "Conflicts");
            const BadgeStyle warn_pill = is_conf
                ? BadgeStyle{"! Conflict", abgr(248, 206, 198, 240), abgr(194, 48, 34, 235), abgr(156, 24, 16, 255)}
                : BadgeStyle{"! Req", abgr(252, 232, 188, 240), abgr(194, 126, 24, 235), abgr(138, 76, 8, 255)};
            draw_pill(ui, dl, pill_right - unit * 0.26f, row_mid_y, unit, warn_pill, pill_right);
        }

        ui.set_cursor({rp.x, rp.y + row_h + unit * 0.12f});
        if (ui.dummy)
            ui.dummy({width, 1.0f});
    }

    // Hover / Selection Detail Box
    if (vcount > 0u) {
        size_t detail_idx = st.visible_indices[0];
        if (hovered_real >= 0 && static_cast<size_t>(hovered_real) < mod_count) {
            detail_idx = static_cast<size_t>(hovered_real);
        } else {
            for (size_t vi = 0; vi < vcount; ++vi) {
                if (st.visible_indices[vi] == st.mod_selected_idx) {
                    detail_idx = st.mod_selected_idx;
                    break;
                }
            }
        }
        const auto& dr = mods[detail_idx];
        const BadgeStyle db = badge_for_plugin(dr);
        const uint8_t dsev = dt_host::analyze_mod_draft_issue(
            mods, mod_count, st.draft, detail_idx, st.detail_line4, sizeof(st.detail_line4));

        dt_host::cstr_copy(st.detail_line1, sizeof(st.detail_line1), dr.name[0] ? dr.name : dr.id);
        dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), " [");
        dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), dr.id);
        dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), "]  -  ");
        dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), db.text);
        dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), "  |  MP: ");
        dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), dt_host::multiplayer_scope_label(dr.mp_scope));
        if ((st.draft[detail_idx] != 0u) != dr.enabled) {
            dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1),
                                 st.draft[detail_idx] ? " (will enable)" : " (will disable)");
        }

        st.detail_line2[0] = '\0';
        if (dr.skip_reason == dt_host::SkipReason::MissingProvider) {
            if (dr.skip_detail[0]) {
                dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "Place ");
                dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), dr.skip_detail);
                dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), " beside dirttown.exe");
            } else {
                dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "Place required provider DLL beside dirttown.exe");
            }
        }
        if (dr.requires_csv[0]) {
            if (st.detail_line2[0])
                dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "  |  ");
            dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "Requires: ");
            dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), dr.requires_csv);
        }
        if (dr.conflicts_csv[0]) {
            if (st.detail_line2[0])
                dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "  |  ");
            dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "Conflicts: ");
            dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), dr.conflicts_csv);
        }
        if (dr.skip_reason != dt_host::SkipReason::MissingProvider && dr.skip_detail[0]) {
            if (st.detail_line2[0])
                dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "  |  ");
            dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), dr.skip_detail);
        }
        if (!st.detail_line2[0])
            dt_host::cstr_copy(st.detail_line2, sizeof(st.detail_line2), "No dependencies or conflicts declared.");

        st.detail_line3[0] = '\0';
        if (dr.mp_note[0]) {
            dt_host::cstr_copy(st.detail_line3, sizeof(st.detail_line3), "MP: ");
            dt_host::cstr_append(st.detail_line3, sizeof(st.detail_line3), dr.mp_note);
        }

        const UiPoint dp = ui.cursor();
        const float pad = unit * 0.40f;
        const float inner_w = width - pad * 2.0f;
        const float step = unit * 1.16f;
        constexpr size_t max_lines = 2u;
        const float box_h = static_cast<float>(4u * max_lines) * step + unit * 0.56f;
        if (dl && ui.add_rect_filled && ui.add_rect && ui.add_text) {
            ui.add_rect_filled(dl, dp, {dp.x + width, dp.y + box_h}, abgr(232, 224, 200, 155), 3.0f, 0);
            ui.add_rect(dl, dp, {dp.x + width, dp.y + box_h}, abgr(132, 118, 96, 150), 3.0f, 1.0f, 0);
            float ty = dp.y + unit * 0.28f;
            const size_t l1 = layout_wrapped_text(ui, dl, dp.x + pad, ty, inner_w, step,
                abgr(36, 30, 24, 255), st.detail_line1, unit, max_lines);
            ty += static_cast<float>(l1) * step;
            const uint32_t l2_col = (dr.skip_reason == dt_host::SkipReason::MissingProvider)
                ? abgr(148, 62, 8, 255)
                : abgr(92, 82, 68, 255);
            const size_t l2 = layout_wrapped_text(ui, dl, dp.x + pad, ty, inner_w, step,
                l2_col, st.detail_line2, unit, max_lines);
            ty += static_cast<float>(l2) * step;
            if (st.detail_line3[0]) {
                const size_t l3 = layout_wrapped_text(ui, dl, dp.x + pad, ty, inner_w, step,
                    abgr(72, 76, 84, 255), st.detail_line3, unit, max_lines);
                ty += static_cast<float>(l3) * step;
            }
            if (dsev > 0u && st.detail_line4[0]) {
                layout_wrapped_text(ui, dl, dp.x + pad, ty, inner_w, step,
                    abgr(168, 30, 20, 255), st.detail_line4, unit, max_lines);
            }
        } else if (ui.draw_label) {
            ui.draw_label(0, {dp.x, dp.y + unit * 0.2f}, st.detail_line1, width, 0);
            ui.draw_label(0, {dp.x, dp.y + unit * 1.4f}, st.detail_line2, width, 0);
        }
        ui.set_cursor({dp.x, dp.y + box_h + unit * 0.36f});
        if (ui.dummy)
            ui.dummy({width, 1.0f});
    }

    // Pagination row
    if (vcount > 0u) {
        const UiPoint pp = ui.cursor();
        if (st.mod_page > 0u) {
            if (ui.paper_button("Previous###mods_prev", 0u, 0u, 0.85f, nullptr)) {
                st.any_widget_activated = true;
                --st.mod_page;
                st.mod_selected_idx = st.visible_indices[st.mod_page * kModsRowsPerPage];
            }
            ui.same_line(0.0f, unit * 0.45f);
        }
        dt_host::cstr_copy(st.page_buf, sizeof(st.page_buf), "Page ");
        dt_host::cstr_append_u32(st.page_buf, sizeof(st.page_buf), static_cast<uint32_t>(st.mod_page + 1u));
        dt_host::cstr_append(st.page_buf, sizeof(st.page_buf), " / ");
        dt_host::cstr_append_u32(st.page_buf, sizeof(st.page_buf), static_cast<uint32_t>(total_pages));
        const UiPoint lp = ui.cursor();
        const float pg_w = measure_text(ui, st.page_buf, unit).x;
        if (dl && ui.add_text)
            ui.add_text(dl, {lp.x, lp.y + unit * 0.26f}, abgr(74, 66, 54, 255), st.page_buf, nullptr);
        else if (ui.draw_label)
            ui.draw_label(0, {lp.x, lp.y + unit * 0.22f}, st.page_buf, 0.0f, 0);
        if (ui.dummy)
            ui.dummy({pg_w + unit * 0.25f, unit * 1.50f});

        if (row_end < vcount) {
            ui.same_line(0.0f, unit * 0.45f);
            if (ui.paper_button("Next###mods_next", 0u, 0u, 0.85f, nullptr)) {
                st.any_widget_activated = true;
                ++st.mod_page;
                st.mod_selected_idx = st.visible_indices[st.mod_page * kModsRowsPerPage];
            }
        }
        ui.set_cursor({pp.x, pp.y + unit * 1.95f});
    }
}

__attribute__((noinline))
inline void draw_chainload_tab_content(
    ModsMenuState& st,
    const UiFuncs& ui,
    const ModsMenuCallbacks& cb,
    void* dl,
    float width,
    float unit,
    float mx,
    float my,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count
) {
    if (!st.suppress_trust_warning) {
        draw_tinted_banner(
            ui, dl, width, unit,
            abgr(250, 234, 198, 230), abgr(194, 128, 28, 235), abgr(132, 74, 8, 255),
            kChainloadTrustWarning, 2u
        );
        if (ui.checkbox) {
            const UiPoint cp = ui.cursor();
            bool hide_warn = false;
            ui.set_cursor({cp.x + unit * 0.25f, cp.y});
            if (ui.checkbox("Don't warn again###chain_suppress_trust", &hide_warn) && hide_warn) {
                st.any_widget_activated = true;
                st.suppress_trust_warning = true;
                if (st.status_kind == StatusKind::Warn
                    && dt_host::cstr_eq(st.status_buf, kChainloadTrustWarning)) {
                    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kDefaultStatus);
                    st.status_kind = StatusKind::Normal;
                }
                if (cb.set_suppress_trust_warning)
                    cb.set_suppress_trust_warning(true);
            }
            ui.set_cursor({cp.x, cp.y + unit * 1.55f});
            if (ui.dummy)
                ui.dummy({width, 1.0f});
        }
    }

    const size_t total_pages = (chain_count == 0u) ? 1u : ((chain_count + kModsRowsPerPage - 1u) / kModsRowsPerPage);
    if (st.chain_page >= total_pages)
        st.chain_page = total_pages - 1u;
    const size_t row_start = st.chain_page * kModsRowsPerPage;
    const size_t row_end = (row_start + kModsRowsPerPage < chain_count) ? (row_start + kModsRowsPerPage) : chain_count;

    int32_t hovered_idx = -1;
    const float row_h = unit * 1.62f;

    if (chain_count == 0u) {
        draw_tinted_banner(
            ui, dl, width, unit,
            abgr(232, 224, 200, 155), abgr(132, 118, 96, 150), abgr(74, 66, 54, 255),
            "No chainload DLLs configured or discovered. Place dt_chainload_*.dll beside dirttown.exe or add entries under [chainload] in dt_mods.toml.",
            3u
        );
        return;
    }

    for (size_t i = row_start; i < row_end; ++i) {
        const auto& c = chainloads[i];
        const UiPoint rp = ui.cursor();
        const bool is_sel = (i == st.chain_selected_idx);
        const bool is_hov = (mx >= rp.x && mx <= rp.x + width && my >= rp.y && my <= rp.y + row_h);
        if (is_hov)
            hovered_idx = static_cast<int32_t>(i);
        const bool dirty = ((st.chain_draft[i] != 0u) != c.enabled);

        if (dl && ui.add_rect_filled) {
            if (is_sel) {
                ui.add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(232, 220, 188, 175), 2.0f, 0);
                ui.add_rect_filled(dl, rp, {rp.x + 3.0f, rp.y + row_h}, abgr(176, 98, 28, 235), 1.0f, 0);
            } else if (is_hov) {
                ui.add_rect_filled(dl, rp, {rp.x + width, rp.y + row_h}, abgr(236, 226, 200, 115), 2.0f, 0);
            }
        }

        dt_host::cstr_copy(st.label_buf, sizeof(st.label_buf), c.name);
        if (dirty)
            dt_host::cstr_append(st.label_buf, sizeof(st.label_buf), " *");
        dt_host::cstr_append(st.label_buf, sizeof(st.label_buf), "###chain_");
        dt_host::cstr_append(st.label_buf, sizeof(st.label_buf), c.name);

        ui.set_cursor({rp.x + unit * 0.35f, rp.y + unit * 0.10f});
        const bool was_enabled = (st.chain_draft[i] != 0u);
        bool enabled = was_enabled;
        if (ui.checkbox && ui.checkbox(st.label_buf, &enabled)) {
            st.any_widget_activated = true;
            st.chain_draft[i] = enabled ? 1u : 0u;
            st.chain_selected_idx = i;
            if (!was_enabled && enabled && !st.suppress_trust_warning) {
                dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kChainloadTrustWarning);
                st.status_kind = StatusKind::Warn;
            } else {
                dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kDefaultStatus);
                st.status_kind = StatusKind::Normal;
            }
        }

        float pill_right = rp.x + width - unit * 0.25f;
        const float row_mid_y = rp.y + row_h * 0.5f;
        const BadgeStyle st_badge = badge_for_chainload(c.status);
        draw_pill(ui, dl, pill_right, row_mid_y, unit, st_badge, pill_right);

        const BadgeStyle src_badge = c.auto_discovered
            ? BadgeStyle{"Auto", abgr(218, 226, 234, 220), abgr(112, 134, 152, 190), abgr(52, 74, 96, 255)}
            : BadgeStyle{"Config", abgr(230, 224, 208, 220), abgr(142, 132, 114, 190), abgr(82, 74, 62, 255)};
        draw_pill(ui, dl, pill_right - unit * 0.26f, row_mid_y, unit, src_badge, pill_right);

        if (c.isolated_mods_dir[0]) {
            const BadgeStyle iat_badge = {
                "IAT",
                abgr(218, 232, 224, 225),
                abgr(92, 146, 122, 200),
                abgr(32, 86, 62, 255)
            };
            draw_pill(ui, dl, pill_right - unit * 0.26f, row_mid_y, unit, iat_badge, pill_right);
        }

        ui.set_cursor({rp.x, rp.y + row_h + unit * 0.12f});
        if (ui.dummy)
            ui.dummy({width, 1.0f});
    }

    const size_t detail_idx = (hovered_idx >= 0 && static_cast<size_t>(hovered_idx) < chain_count)
        ? static_cast<size_t>(hovered_idx)
        : (st.chain_selected_idx < chain_count ? st.chain_selected_idx : 0u);
    const auto& dc = chainloads[detail_idx];
    dt_host::cstr_copy(st.detail_line1, sizeof(st.detail_line1), dc.name);
    dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), "  -  ");
    dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1), dt_host::chainload_entry_status_label(dc.status));
    if ((st.chain_draft[detail_idx] != 0u) != dc.enabled) {
        dt_host::cstr_append(st.detail_line1, sizeof(st.detail_line1),
                             st.chain_draft[detail_idx] ? " (will enable on next launch)" : " (will disable on next launch)");
    }

    dt_host::cstr_copy(
        st.detail_line2,
        sizeof(st.detail_line2),
        dc.auto_discovered
            ? "Source: Auto-discovered dt_chainload_*.dll beside dirttown.exe."
            : "Source: Configured in [chainload] section of dt_mods.toml."
    );
    if (dc.detail[0]) {
        dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "  |  ");
        dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), dc.detail);
    }
    if (dc.isolated_mods_dir[0]) {
        dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), "  |  IAT mods/ -> ");
        dt_host::cstr_append(st.detail_line2, sizeof(st.detail_line2), dc.isolated_mods_dir);
    }

    const UiPoint dp = ui.cursor();
    const float pad = unit * 0.40f;
    const float inner_w = width - pad * 2.0f;
    const float step = unit * 1.16f;
    constexpr size_t max_lines = 2u;
    const float box_h = static_cast<float>(2u * max_lines) * step + unit * 0.54f;
    if (dl && ui.add_rect_filled && ui.add_rect && ui.add_text) {
        ui.add_rect_filled(dl, dp, {dp.x + width, dp.y + box_h}, abgr(232, 224, 200, 155), 3.0f, 0);
        ui.add_rect(dl, dp, {dp.x + width, dp.y + box_h}, abgr(132, 118, 96, 150), 3.0f, 1.0f, 0);
        float ty = dp.y + unit * 0.28f;
        const size_t l1 = layout_wrapped_text(ui, dl, dp.x + pad, ty, inner_w, step,
            abgr(36, 30, 24, 255), st.detail_line1, unit, max_lines);
        ty += static_cast<float>(l1) * step;
        layout_wrapped_text(ui, dl, dp.x + pad, ty, inner_w, step,
            abgr(92, 82, 68, 255), st.detail_line2, unit, max_lines);
    } else if (ui.draw_label) {
        ui.draw_label(0, {dp.x, dp.y + unit * 0.2f}, st.detail_line1, width, 0);
        ui.draw_label(0, {dp.x, dp.y + unit * 1.4f}, st.detail_line2, width, 0);
    }
    ui.set_cursor({dp.x, dp.y + box_h + unit * 0.36f});
    if (ui.dummy)
        ui.dummy({width, 1.0f});

    if (total_pages > 1u) {
        const UiPoint pp = ui.cursor();
        if (st.chain_page > 0u) {
            if (ui.paper_button("Previous###chain_prev", 0u, 0u, 0.85f, nullptr)) {
                st.any_widget_activated = true;
                --st.chain_page;
                st.chain_selected_idx = st.chain_page * kModsRowsPerPage;
            }
            ui.same_line(0.0f, unit * 0.45f);
        }
        dt_host::cstr_copy(st.page_buf, sizeof(st.page_buf), "Page ");
        dt_host::cstr_append_u32(st.page_buf, sizeof(st.page_buf), static_cast<uint32_t>(st.chain_page + 1u));
        dt_host::cstr_append(st.page_buf, sizeof(st.page_buf), " / ");
        dt_host::cstr_append_u32(st.page_buf, sizeof(st.page_buf), static_cast<uint32_t>(total_pages));
        const UiPoint lp = ui.cursor();
        const float pg_w = measure_text(ui, st.page_buf, unit).x;
        if (dl && ui.add_text)
            ui.add_text(dl, {lp.x, lp.y + unit * 0.26f}, abgr(74, 66, 54, 255), st.page_buf, nullptr);
        if (ui.dummy)
            ui.dummy({pg_w + unit * 0.25f, unit * 1.50f});
        if (row_end < chain_count) {
            ui.same_line(0.0f, unit * 0.45f);
            if (ui.paper_button("Next###chain_next", 0u, 0u, 0.85f, nullptr)) {
                st.any_widget_activated = true;
                ++st.chain_page;
                st.chain_selected_idx = st.chain_page * kModsRowsPerPage;
            }
        }
        ui.set_cursor({pp.x, pp.y + unit * 1.95f});
    }
}

__attribute__((noinline))
inline void draw_mods_menu(
    ModsMenuState& st,
    const UiFuncs& ui,
    const ModsMenuCallbacks& cb,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count,
    uint32_t unextracted_zip_count
) {
    if (!ui.modal_setup || !ui.begin_window || !ui.end_window
        || !ui.begin_card || !ui.end_card || !ui.header
        || !ui.cursor || !ui.set_cursor || !ui.available
        || !ui.paper_button || !ui.same_line) {
        return;
    }

    st.any_widget_activated = false;
    const uint32_t flags = ui.modal_setup();
    const float raw_unit = ui.font_size ? ui.font_size() : 18.0f;
    const float unit = (raw_unit > 1.0f) ? raw_unit : 18.0f;
    if (ui.set_size_constraints) {
        const float w = unit * 44.0f;
        ui.set_size_constraints({w, 0.0f}, {w, unit * 49.0f}, nullptr, nullptr);
    }
    if (!ui.begin_window("dt_ingame_mods", nullptr, flags)) {
        ui.end_window();
        return;
    }

    alignas(16) unsigned char card[64]{};
    ui.begin_card(card, 0u, 0.6f, 1u, 0u);
    const float width = ui.available().x;
    const UiPoint top = ui.cursor();
    const char* header_sub = (st.status_kind == StatusKind::Normal) ? st.status_buf : kDefaultStatus;
    ui.header("MODS", width, header_sub, 0u, unit * 1.4f, 4u);
    const UiPoint first_row = ui.cursor();
    if (ui.close_icon) {
        ui.set_cursor({top.x + width - unit * 1.4f, top.y});
        if (ui.close_icon("##close_mods")) {
            st.any_widget_activated = true;
            close_mods_menu_discard(st, mods, mod_count, chainloads, chain_count);
        }
    }
    ui.set_cursor(first_row);

    void* dl = ui.get_window_drawlist ? ui.get_window_drawlist() : nullptr;

    // Read screen-space mouse position from ImGuiIO (+0xF8) for row hover details.
    float mx = -1e9f;
    float my = -1e9f;
    if (ui.get_io) {
        const auto* io = static_cast<const uint8_t*>(ui.get_io());
        if (io) {
            mx = *reinterpret_cast<const float*>(io + 0xF8u);
            my = *reinterpret_cast<const float*>(io + 0xFCu);
        }
    }

    // Tab bar: Mods (N) | Chainload (M) | Filter: <label> (on Mods tab)
    {
        const UiPoint tp = ui.cursor();
        dt_host::cstr_copy(st.tab_mods_buf, sizeof(st.tab_mods_buf), "Mods (");
        dt_host::cstr_append_u32(st.tab_mods_buf, sizeof(st.tab_mods_buf), static_cast<uint32_t>(mod_count));
        dt_host::cstr_append(st.tab_mods_buf, sizeof(st.tab_mods_buf), ")###tab_mods");
        if (ui.paper_button(st.tab_mods_buf, 0u, st.tab == ModsMenuTab::Mods ? 1u : 0u, 0.82f, nullptr)) {
            st.any_widget_activated = true;
            st.tab = ModsMenuTab::Mods;
        }
        ui.same_line(0.0f, unit * 0.40f);

        dt_host::cstr_copy(st.tab_chain_buf, sizeof(st.tab_chain_buf), "Chainload (");
        dt_host::cstr_append_u32(st.tab_chain_buf, sizeof(st.tab_chain_buf), static_cast<uint32_t>(chain_count));
        dt_host::cstr_append(st.tab_chain_buf, sizeof(st.tab_chain_buf), ")###tab_chain");
        if (ui.paper_button(st.tab_chain_buf, 0u, st.tab == ModsMenuTab::Chainload ? 1u : 0u, 0.82f, nullptr)) {
            st.any_widget_activated = true;
            st.tab = ModsMenuTab::Chainload;
        }

        if (st.tab == ModsMenuTab::Mods) {
            ui.same_line(0.0f, unit * 0.65f);
            dt_host::cstr_copy(st.filter_btn_buf, sizeof(st.filter_btn_buf), "Filter: ");
            dt_host::cstr_append(st.filter_btn_buf, sizeof(st.filter_btn_buf), dt_host::mod_list_filter_label(st.filter));
            dt_host::cstr_append(st.filter_btn_buf, sizeof(st.filter_btn_buf), "###mods_filter");
            if (ui.paper_button(st.filter_btn_buf, 0u, st.filter != dt_host::ModListFilter::All ? 1u : 0u, 0.82f, nullptr)) {
                st.any_widget_activated = true;
                st.filter = dt_host::next_mod_list_filter(st.filter);
                st.mod_page = 0u;
                rebuild_visible_mods(st, mods, mod_count);
                if (st.visible_count > 0u)
                    st.mod_selected_idx = st.visible_indices[0];
            }
        }
        ui.set_cursor({tp.x, tp.y + unit * 1.95f});
    }

    // Unextracted ZIP warning banner when loose *.zip archives sit directly in dt_mods/ or mods/.
    if (unextracted_zip_count > 0u) {
        dt_host::cstr_copy(st.zip_banner_buf, sizeof(st.zip_banner_buf), "Warning: ");
        dt_host::cstr_append_u32(st.zip_banner_buf, sizeof(st.zip_banner_buf), unextracted_zip_count);
        dt_host::cstr_append(
            st.zip_banner_buf,
            sizeof(st.zip_banner_buf),
            unextracted_zip_count == 1u
                ? " unextracted .zip file in dt_mods/ or mods/. Extract it so mod.json is visible."
                : " unextracted .zip files in dt_mods/ or mods/. Extract them so mod.json is visible."
        );
        draw_tinted_banner(
            ui, dl, width, unit,
            abgr(250, 234, 198, 230), abgr(194, 128, 28, 235), abgr(132, 74, 8, 255),
            st.zip_banner_buf, 2u
        );
    }

    // Status / Error / Warning banner directly under tabs when non-default.
    if (st.status_kind != StatusKind::Normal && st.status_buf[0] != '\0') {
        uint32_t bg = abgr(214, 236, 212, 220);
        uint32_t border = abgr(72, 146, 78, 225);
        uint32_t fg = abgr(24, 92, 32, 255);
        if (st.status_kind == StatusKind::Error) {
            bg = abgr(248, 214, 208, 230);
            border = abgr(192, 56, 40, 235);
            fg = abgr(156, 28, 18, 255);
        } else if (st.status_kind == StatusKind::Warn) {
            bg = abgr(250, 234, 198, 230);
            border = abgr(194, 128, 28, 235);
            fg = abgr(132, 74, 8, 255);
        }
        draw_tinted_banner(ui, dl, width, unit, bg, border, fg, st.status_buf, 3u);
    }

    if (st.tab == ModsMenuTab::Mods) {
        draw_mods_tab_content(st, ui, dl, width, unit, mx, my, mods, mod_count);
    } else {
        draw_chainload_tab_content(st, ui, cb, dl, width, unit, mx, my, chainloads, chain_count);
    }

    // Action row: Apply | [Fix Deps] | Reset | Export Diag | Cancel
    if (ui.paper_button("Apply###mods_apply", 0u, 1u, 0.88f, nullptr)) {
        st.any_widget_activated = true;
        apply_draft_choices(st, cb, mods, mod_count, chainloads, chain_count);
    }
    if (st.tab == ModsMenuTab::Mods && dt_host::has_missing_installed_dependency(mods, mod_count, st.draft)) {
        ui.same_line(0.0f, unit * 0.38f);
        if (ui.paper_button("Fix Deps###mods_fix_deps", 0u, 0u, 0.84f, nullptr)) {
            st.any_widget_activated = true;
            run_fix_deps(st, mods, mod_count);
        }
    }
    ui.same_line(0.0f, unit * 0.38f);
    if (ui.paper_button("Reset###mods_reset", 0u, 0u, 0.84f, nullptr)) {
        st.any_widget_activated = true;
        reset_drafts_in_place(st, mods, mod_count, chainloads, chain_count);
    }
    ui.same_line(0.0f, unit * 0.38f);
    if (ui.paper_button("Export Diag###mods_diag", 0u, 0u, 0.84f, nullptr)) {
        st.any_widget_activated = true;
        st.apply_detail_buf[0] = '\0';
        const bool ok = cb.export_diagnostics
            ? cb.export_diagnostics(st.apply_detail_buf, sizeof(st.apply_detail_buf))
            : false;
        dt_host::cstr_copy(
            st.status_buf,
            sizeof(st.status_buf),
            st.apply_detail_buf[0]
                ? st.apply_detail_buf
                : (ok ? "Exported dt_diagnostics.txt beside dirttown.exe." : "Could not export dt_diagnostics.txt.")
        );
        st.status_kind = ok ? StatusKind::Success : StatusKind::Error;
    }
    ui.same_line(0.0f, unit * 0.38f);
    if (ui.paper_button("Cancel###mods_cancel", 0u, 0u, 0.84f, nullptr)) {
        st.any_widget_activated = true;
        close_mods_menu_discard(st, mods, mod_count, chainloads, chain_count);
    }

    if (dl && ui.add_text) {
        const UiPoint hp = ui.cursor();
        st.hint_buf[0] = '\0';
        if (has_unsaved_changes(st, mods, mod_count, chainloads, chain_count))
            dt_host::cstr_append(st.hint_buf, sizeof(st.hint_buf), "Unsaved changes (*)  |  ");
        dt_host::cstr_append(st.hint_buf, sizeof(st.hint_buf), "Up/Down: Select  Space/Enter: Toggle  Esc");
        if (st.hotkey_vk != 0) {
            dt_host::cstr_append(st.hint_buf, sizeof(st.hint_buf), "/");
            dt_host::cstr_append(st.hint_buf, sizeof(st.hint_buf), dt_host::hotkey_vk_label(st.hotkey_vk));
        }
        dt_host::cstr_append(st.hint_buf, sizeof(st.hint_buf), ": Close");
        ui.add_text(dl, {hp.x, hp.y + unit * 0.24f}, abgr(104, 94, 78, 255), st.hint_buf, nullptr);
        if (ui.dummy)
            ui.dummy({width, unit * 1.30f});
    }

    ui.end_card(card);
    ui.end_window();
}

inline bool poll_key_edge(
    const UiFuncs& ui,
    bool prev_focused,
    bool focused,
    int32_t vk,
    bool& latch
) {
    if (!ui.async_key_state || !*ui.async_key_state || vk == 0) {
        latch = false;
        return false;
    }
    const bool down = focused && (((*ui.async_key_state)(vk) & 0x8000) != 0);
    const bool triggered = prev_focused && focused && down && !latch;
    latch = down;
    return triggered;
}

__attribute__((noinline))
inline void tick_and_draw_mods_menu(
    ModsMenuState& st,
    const UiFuncs& ui,
    const ModsMenuCallbacks& cb,
    const dt_host::DiscoveredPlugin* mods,
    size_t mod_count,
    const dt_host::ChainloadEntry* chainloads,
    size_t chain_count,
    uint32_t unextracted_zip_count
) {
    if (!st.ready)
        return;

    const bool need_key_poll = st.open || (st.hotkey_vk != 0);
    const bool focused = need_key_poll ? (cb.is_foreground ? cb.is_foreground() : true) : false;

    if (st.hotkey_vk != 0 && poll_key_edge(ui, st.prev_focused, focused, st.hotkey_vk, st.key_toggle_down)) {
        if (st.open)
            close_mods_menu_discard(st, mods, mod_count, chainloads, chain_count);
        else
            open_mods_menu(st, cb, mods, mod_count, chainloads, chain_count);
    }

    bool toggle_kbd_edge = false;
    if (st.open) {
        if (poll_key_edge(ui, st.prev_focused, focused, 0x1B, st.key_esc_down)) { // VK_ESCAPE
            close_mods_menu_discard(st, mods, mod_count, chainloads, chain_count);
        } else if (st.tab == ModsMenuTab::Mods) {
            rebuild_visible_mods(st, mods, mod_count);
            const size_t vcount = st.visible_count;
            if (vcount > 0u) {
                size_t vis_pos = 0u;
                for (size_t vi = 0; vi < vcount; ++vi) {
                    if (st.visible_indices[vi] == st.mod_selected_idx) {
                        vis_pos = vi;
                        break;
                    }
                }
                const size_t total_pages = (vcount + kModsRowsPerPage - 1u) / kModsRowsPerPage;
                if (poll_key_edge(ui, st.prev_focused, focused, 0x26, st.key_up_down)) { // VK_UP
                    vis_pos = (vis_pos == 0u) ? (vcount - 1u) : (vis_pos - 1u);
                    st.mod_selected_idx = st.visible_indices[vis_pos];
                    st.mod_page = vis_pos / kModsRowsPerPage;
                }
                if (poll_key_edge(ui, st.prev_focused, focused, 0x28, st.key_down_down)) { // VK_DOWN
                    vis_pos = (vis_pos + 1u >= vcount) ? 0u : (vis_pos + 1u);
                    st.mod_selected_idx = st.visible_indices[vis_pos];
                    st.mod_page = vis_pos / kModsRowsPerPage;
                }
                if (poll_key_edge(ui, st.prev_focused, focused, 0x25, st.key_left_down)
                    && total_pages > 1u && st.mod_page > 0u) { // VK_LEFT
                    --st.mod_page;
                    st.mod_selected_idx = st.visible_indices[st.mod_page * kModsRowsPerPage];
                }
                if (poll_key_edge(ui, st.prev_focused, focused, 0x27, st.key_right_down)
                    && total_pages > 1u && st.mod_page + 1u < total_pages) { // VK_RIGHT
                    ++st.mod_page;
                    st.mod_selected_idx = st.visible_indices[st.mod_page * kModsRowsPerPage];
                }
                const bool space_edge = poll_key_edge(ui, st.prev_focused, focused, 0x20, st.key_space_down);
                const bool enter_edge = poll_key_edge(ui, st.prev_focused, focused, 0x0D, st.key_enter_down);
                toggle_kbd_edge = (space_edge || enter_edge);
            }
        } else if (chain_count > 0u) {
            const size_t total_pages = (chain_count + kModsRowsPerPage - 1u) / kModsRowsPerPage;
            if (poll_key_edge(ui, st.prev_focused, focused, 0x26, st.key_up_down)) {
                st.chain_selected_idx = (st.chain_selected_idx == 0u) ? (chain_count - 1u) : (st.chain_selected_idx - 1u);
                st.chain_page = st.chain_selected_idx / kModsRowsPerPage;
            }
            if (poll_key_edge(ui, st.prev_focused, focused, 0x28, st.key_down_down)) {
                st.chain_selected_idx = (st.chain_selected_idx + 1u >= chain_count) ? 0u : (st.chain_selected_idx + 1u);
                st.chain_page = st.chain_selected_idx / kModsRowsPerPage;
            }
            if (poll_key_edge(ui, st.prev_focused, focused, 0x25, st.key_left_down)
                && total_pages > 1u && st.chain_page > 0u) {
                --st.chain_page;
                st.chain_selected_idx = st.chain_page * kModsRowsPerPage;
            }
            if (poll_key_edge(ui, st.prev_focused, focused, 0x27, st.key_right_down)
                && total_pages > 1u && st.chain_page + 1u < total_pages) {
                ++st.chain_page;
                st.chain_selected_idx = st.chain_page * kModsRowsPerPage;
            }
            const bool space_edge = poll_key_edge(ui, st.prev_focused, focused, 0x20, st.key_space_down);
            const bool enter_edge = poll_key_edge(ui, st.prev_focused, focused, 0x0D, st.key_enter_down);
            toggle_kbd_edge = (space_edge || enter_edge);
        }
    } else {
        st.key_esc_down = false;
        st.key_up_down = false;
        st.key_down_down = false;
        st.key_left_down = false;
        st.key_right_down = false;
        st.key_space_down = false;
        st.key_enter_down = false;
    }

    if (need_key_poll)
        st.prev_focused = focused;

    if (st.open) {
        draw_mods_menu(st, ui, cb, mods, mod_count, chainloads, chain_count, unextracted_zip_count);
        if (st.open && toggle_kbd_edge && !st.any_widget_activated) {
            if (st.tab == ModsMenuTab::Mods) {
                bool sel_visible = false;
                for (size_t vi = 0; vi < st.visible_count; ++vi) {
                    if (st.visible_indices[vi] == st.mod_selected_idx) {
                        sel_visible = true;
                        break;
                    }
                }
                if (sel_visible && st.mod_selected_idx < mod_count) {
                    st.draft[st.mod_selected_idx] = st.draft[st.mod_selected_idx] ? 0u : 1u;
                    refresh_draft_status(st, mods, mod_count, st.mod_selected_idx);
                }
            } else if (st.chain_selected_idx < chain_count) {
                const bool was_enabled = (st.chain_draft[st.chain_selected_idx] != 0u);
                const bool now_enabled = !was_enabled;
                st.chain_draft[st.chain_selected_idx] = now_enabled ? 1u : 0u;
                if (!was_enabled && now_enabled && !st.suppress_trust_warning) {
                    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kChainloadTrustWarning);
                    st.status_kind = StatusKind::Warn;
                } else {
                    dt_host::cstr_copy(st.status_buf, sizeof(st.status_buf), kDefaultStatus);
                    st.status_kind = StatusKind::Normal;
                }
            }
        }
    }
}

} // namespace dt_host_ui
