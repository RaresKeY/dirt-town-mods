// The optional mod menu uses the game's existing ImGui frame and widgets.
#include "dt_mod_api.h"

namespace {

struct Point { float x, y; };

constexpr char kPluginId[] = "ingame-control";
constexpr char kBuild27184849Sha[] = "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140";
constexpr char kBuild27140130Sha[] = "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee";

struct MenuBuildTable {
    uint32_t stock_render;
    uint32_t stock_same_line;
    uint32_t title_site;
    uint32_t render_sites[4];
    uint32_t async_key_state;
    uint32_t cursor;
    uint32_t available;
    uint32_t set_cursor;
    uint32_t font_size;
    uint32_t paper_button;
    uint32_t modal_setup;
    uint32_t begin_window;
    uint32_t end_window;
    uint32_t begin_card;
    uint32_t end_card;
    uint32_t header;
    uint32_t close_icon;
    uint32_t checkbox;
    uint32_t set_size_constraints;
};

constexpr MenuBuildTable kBuild27184849 = {
    0x18152F0u, 0x17E1D00u, 0x128F9CBu,
    {0x7BF612u, 0x7CB05Au, 0x82FF5Eu, 0x842363u},
    0x27B86E8u, 0x17E1DD0u, 0x17E2930u, 0x17E1DF0u, 0x17DC9F0u,
    0x1308B90u, 0x12D8120u, 0x1803750u, 0x1810070u, 0x1306BF0u,
    0x1307AC0u, 0x12DDD50u, 0x13095E0u, 0x1882560u, 0x17DC800u,
};

constexpr MenuBuildTable kBuild27140130 = {
    0x17A1FB0u, 0x176E9C0u, 0x121D922u,
    {0x78E8F2u, 0x798BDAu, 0x7F7508u, 0x8083B3u},
    0x272D698u, 0x176EA90u, 0x176F5F0u, 0x176EAB0u, 0x17696B0u,
    0x1296150u, 0x1266500u, 0x1790410u, 0x179CD30u, 0x12941B0u,
    0x1295080u, 0x126B890u, 0x1296BA0u, 0x180F220u, 0x17694C0u,
};

bool str_eq(const char* a, const char* b) {
    if (!a || !b)
        return false;
    size_t i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i])
            return false;
        ++i;
    }
    return a[i] == b[i];
}
constexpr size_t kMaxChoices = 64;
constexpr size_t kRowsPerPage = 8;

bool (*read_choice)(size_t, DtModChoice*);
uint32_t (*save_choices)(const uint8_t*, size_t);
int16_t (* const* async_key_state)(int32_t);
void (*render_chain[4])();
void (*same_line_chain)(float, float);
void (*same_line)(float, float);
Point (*cursor)();
Point (*available)();
void (*set_cursor)(const Point&);
float (*font_size)();
bool (*paper_button)(const char*, uint32_t, uint8_t, float, const char*);
uint32_t (*modal_setup)();
bool (*begin_window)(const char*, bool*, uint32_t);
void (*end_window)();
void (*begin_card)(void*, uint32_t, float, uint8_t, uint8_t);
void (*end_card)(void*);
void (*header)(const char*, float, const char*, uint32_t, float, uint32_t);
bool (*close_icon)(const char*);
bool (*checkbox)(const char*, bool*);
void (*set_size_constraints)(const Point&, const Point&, void*, void*);

bool open;
bool f6_down;
bool ready;
size_t page;
size_t count;
DtModChoice choices[kMaxChoices];
uint8_t draft[kMaxChoices];
const char* status = "Changes take effect the next time you launch Dirt Town.";

template<typename T>
T resolve(const DtHostApi* api, uint32_t rva) {
    return reinterpret_cast<T>(api->resolve_rva(rva));
}

void copy_text(char*& dst, char* end, const char* src) {
    if (!src)
        return;
    while (*src && dst + 1 < end)
        *dst++ = *src++;
}

void draw_menu() {
    const uint32_t flags = modal_setup();
    if (set_size_constraints && font_size) {
        const float u = font_size();
        const float w = u * 35.0f;
        set_size_constraints({w, 0.0f}, {w, u * 44.0f}, nullptr, nullptr);
    }
    if (!begin_window("dt_ingame_mods", nullptr, flags)) {
        end_window();
        return;
    }

    alignas(16) unsigned char card[64]{};
    begin_card(card, 0, 0.6f, 1, 0);
    const float unit = font_size();
    const float width = available().x;
    const Point top = cursor();
    header("MODS", width, status, 0, unit * 1.4f, 4);
    const Point first_row = cursor();
    set_cursor({top.x + width - unit * 1.4f, top.y});
    if (close_icon("##close_mods"))
        open = false;
    set_cursor(first_row);

    const size_t end = (page + 1) * kRowsPerPage;
    for (size_t i = page * kRowsPerPage; i < end && i < count; ++i) {
        // Keep different mods with the same display name independently clickable.
        char label[192];
        char* out = label;
        char* const limit = label + sizeof(label);
        copy_text(out, limit, choices[i].name);
        copy_text(out, limit, "###");
        copy_text(out, limit, choices[i].id);
        *out = '\0';
        bool enabled = draft[i] != 0;
        if (checkbox(label, &enabled)) {
            draft[i] = enabled;
            status = "Changes take effect the next time you launch Dirt Town.";
        }
    }

    if (page > 0) {
        if (paper_button("Previous", 0, 0, 0.85f, nullptr))
            --page;
        same_line(0.0f, unit * 0.35f);
    }
    if (end < count) {
        if (paper_button("Next", 0, 0, 0.85f, nullptr))
            ++page;
        same_line(0.0f, unit * 0.35f);
    }
    if (paper_button("Apply", 0, 1, 0.9f, nullptr)) {
        switch (save_choices(draft, count)) {
        case DT_MOD_OK:
            status = "Saved. Restart Dirt Town to apply.";
            break;
        case DT_MOD_ERR_CONFLICT:
            status = "Two checked mods conflict. Uncheck one and try again.";
            break;
        case DT_MOD_ERR_MISSING_REQUIREMENT:
            status = "A checked mod requires another mod. Enable its dependency and try again.";
            break;
        case DT_MOD_ERR_STALE_CONFIGURATION:
            status = "The desktop selection changed. Restart Dirt Town.";
            break;
        default:
            status = "Could not save mod choices. Try again.";
            break;
        }
    }

    end_card(card);
    end_window();
}

void title_hook(float offset, float spacing) {
    same_line_chain(offset, spacing);
    if (!ready)
        return;
    if (paper_button("MODS", 0, 0, 1.1f, nullptr))
        open = !open;
    same_line(offset, spacing);
}

template<size_t Site>
void render_hook() {
    if (ready) {
        const bool down = ((*async_key_state)(0x75) & 0x8000) != 0; // F6
        if (down && !f6_down)
            open = !open;
        f6_down = down;

        if (open) {
            if (count == 0) {
                while (count < kMaxChoices && read_choice(count, &choices[count])) {
                    draft[count] = choices[count].enabled;
                    ++count;
                }
            }
            draw_menu();
        }
    }
    render_chain[Site]();
}

} // namespace

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || api->struct_size < sizeof(DtHostApi))
        return DT_MOD_ERR_INVALID_ARG;
    const MenuBuildTable* tbl = nullptr;
    if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27184849Sha)) {
        tbl = &kBuild27184849;
    } else if (api->exe_sha256 && str_eq(api->exe_sha256, kBuild27140130Sha)) {
        tbl = &kBuild27140130;
    } else {
        return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }
    read_choice = api->read_mod_choice;
    save_choices = api->save_mod_choices;
    async_key_state = resolve<decltype(async_key_state)>(api, tbl->async_key_state);
    same_line = resolve<decltype(same_line)>(api, tbl->stock_same_line);
    cursor = resolve<decltype(cursor)>(api, tbl->cursor);
    available = resolve<decltype(available)>(api, tbl->available);
    set_cursor = resolve<decltype(set_cursor)>(api, tbl->set_cursor);
    font_size = resolve<decltype(font_size)>(api, tbl->font_size);
    paper_button = resolve<decltype(paper_button)>(api, tbl->paper_button);
    modal_setup = resolve<decltype(modal_setup)>(api, tbl->modal_setup);
    begin_window = resolve<decltype(begin_window)>(api, tbl->begin_window);
    end_window = resolve<decltype(end_window)>(api, tbl->end_window);
    begin_card = resolve<decltype(begin_card)>(api, tbl->begin_card);
    end_card = resolve<decltype(end_card)>(api, tbl->end_card);
    header = resolve<decltype(header)>(api, tbl->header);
    close_icon = resolve<decltype(close_icon)>(api, tbl->close_icon);
    checkbox = resolve<decltype(checkbox)>(api, tbl->checkbox);
    set_size_constraints = resolve<decltype(set_size_constraints)>(api, tbl->set_size_constraints);

    constexpr void (*hooks[])() = {render_hook<0>, render_hook<1>, render_hook<2>, render_hook<3>};
    for (size_t i = 0; i < 4; ++i) {
        const uint32_t result = api->hook_call(tbl->render_sites[i], tbl->stock_render,
            reinterpret_cast<void*>(hooks[i]), reinterpret_cast<void**>(&render_chain[i]));
        if (result != DT_MOD_OK)
            return result;
    }
    const uint32_t result = api->hook_call(tbl->title_site, tbl->stock_same_line,
        reinterpret_cast<void*>(title_hook), reinterpret_cast<void**>(&same_line_chain));
    if (result == DT_MOD_OK) {
        ready = true;
        api->log(DT_LOG_INFO, kPluginId, "Mod checkboxes available from MODS or F6.");
    }
    return result;
}

extern "C" { int _fltused = 0; }

extern "C" int DllMain(void*, uint32_t, void*) { return 1; }
