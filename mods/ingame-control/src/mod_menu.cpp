// The optional mod menu uses the game's existing ImGui frame and widgets.
#include "dt_mod_api.h"

namespace {

struct Point { float x, y; };

constexpr char kPluginId[] = "ingame-control";
constexpr uint32_t kStockRender = 0x17A1FB0;
constexpr uint32_t kStockSameLine = 0x176E9C0;
constexpr uint32_t kTitleSite = 0x121D922;
constexpr uint32_t kRenderSites[] = {0x78E8F2, 0x798BDA, 0x7F7508, 0x8083B3};
constexpr size_t kMaxChoices = 32;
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

void copy_text(char*& dst, const char* src) {
    while (*src)
        *dst++ = *src++;
}

void draw_menu() {
    const uint32_t flags = modal_setup();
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
        char label[164];
        char* out = label;
        copy_text(out, choices[i].name);
        copy_text(out, "###");
        copy_text(out, choices[i].id);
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
    constexpr char build[] = "27140130";
    for (size_t i = 0; i < sizeof(build); ++i) {
        if (api->build_id[i] != build[i])
            return DT_MOD_ERR_UNSUPPORTED_BUILD;
    }
    read_choice = api->read_mod_choice;
    save_choices = api->save_mod_choices;
    async_key_state = resolve<decltype(async_key_state)>(api, 0x272D698);
    same_line = resolve<decltype(same_line)>(api, kStockSameLine);
    cursor = resolve<decltype(cursor)>(api, 0x176EA90);
    available = resolve<decltype(available)>(api, 0x176F5F0);
    set_cursor = resolve<decltype(set_cursor)>(api, 0x176EAB0);
    font_size = resolve<decltype(font_size)>(api, 0x17696B0);
    paper_button = resolve<decltype(paper_button)>(api, 0x1296150);
    modal_setup = resolve<decltype(modal_setup)>(api, 0x1266500);
    begin_window = resolve<decltype(begin_window)>(api, 0x1790410);
    end_window = resolve<decltype(end_window)>(api, 0x179CD30);
    begin_card = resolve<decltype(begin_card)>(api, 0x12941B0);
    end_card = resolve<decltype(end_card)>(api, 0x1295080);
    header = resolve<decltype(header)>(api, 0x126B890);
    close_icon = resolve<decltype(close_icon)>(api, 0x1296BA0);
    checkbox = resolve<decltype(checkbox)>(api, 0x180F220);

    constexpr void (*hooks[])() = {render_hook<0>, render_hook<1>, render_hook<2>, render_hook<3>};
    for (size_t i = 0; i < sizeof(kRenderSites) / sizeof(kRenderSites[0]); ++i) {
        const uint32_t result = api->hook_call(kRenderSites[i], kStockRender,
            reinterpret_cast<void*>(hooks[i]), reinterpret_cast<void**>(&render_chain[i]));
        if (result != DT_MOD_OK)
            return result;
    }
    const uint32_t result = api->hook_call(kTitleSite, kStockSameLine,
        reinterpret_cast<void*>(title_hook), reinterpret_cast<void**>(&same_line_chain));
    if (result == DT_MOD_OK) {
        ready = true;
        api->log(DT_LOG_INFO, kPluginId, "Mod checkboxes available from MODS or F6.");
    }
    return result;
}

extern "C" { int _fltused = 0; }

extern "C" int DllMain(void*, uint32_t, void*) { return 1; }
