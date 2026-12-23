/* ASan+UBSan deterministic C++20 unit tests + microbenchmark for mods/asset-overlay/src/overlay_core.h. */

#include "../src/overlay_core.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

using namespace dt_overlay;

static size_t g_alloc_count = 0;
static size_t g_free_count = 0;

static void* mock_op_new(size_t n) {
    ++g_alloc_count;
    return std::malloc(n ? n : 1u);
}

static void mock_op_delete(void* p, size_t) {
    if (p) {
        ++g_free_count;
        std::free(p);
    }
}

static void test_path_normalization_and_safety() {
    char out[kMaxPackPath];
    size_t n = 0;
    assert(normalize_pack_path("data/machines\\excavator.toml", 28, out, sizeof(out), &n));
    assert(str_eq(out, "machines/excavator.toml") && n == 23);

    assert(normalize_pack_path("./DATA//sites/valley//valley.toml", 34, out, sizeof(out), &n));
    assert(str_eq(out, "sites/valley/valley.toml"));

    // Reject path traversal, drive letters, and empty paths.
    assert(!normalize_pack_path("../evil.toml", 12, out, sizeof(out)));
    assert(!normalize_pack_path("machines/../shop.toml", 21, out, sizeof(out)));
    assert(!normalize_pack_path("C:/windows/win.ini", 18, out, sizeof(out)));
    assert(!normalize_pack_path("", 0, out, sizeof(out)));
    assert(!normalize_pack_path("///", 3, out, sizeof(out)));

    assert(normalize_pack_dir("", 0, out, sizeof(out), &n) && n == 0);
    assert(normalize_pack_dir("data/", 5, out, sizeof(out), &n) && n == 0);
    assert(normalize_pack_dir("data/sites/", 11, out, sizeof(out), &n) && str_eq(out, "sites"));

    // Relative filesystem subpath normalization for order.toml.
    char rel[kMaxDiskPath];
    assert(normalize_rel_subpath("dt_overlays/my-tweak", 20, rel, sizeof(rel), &n));
    assert(str_eq(rel, "dt_overlays/my-tweak") && n == 20);
    assert(normalize_rel_subpath("dt_overlays\\pack-a//sub/", 24, rel, sizeof(rel), &n));
    assert(str_eq(rel, "dt_overlays/pack-a/sub"));
    assert(normalize_rel_subpath("./dt_overlays/tweak", 19, rel, sizeof(rel), &n));
    assert(str_eq(rel, "dt_overlays/tweak"));

    // Strict rejection of traversal, absolute, UNC, drive, and empty escapes.
    assert(!normalize_rel_subpath("../outside", 10, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("dt_overlays/../../outside", 25, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("dt_overlays/..", 14, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("/etc/passwd", 11, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("\\Windows\\System32", 17, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("\\\\server\\share\\mod", 18, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("C:/Windows/System32", 19, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("D:relative", 10, rel, sizeof(rel)));
    assert(!normalize_rel_subpath(".", 1, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("./", 2, rel, sizeof(rel)));
    assert(!normalize_rel_subpath(".//etc", 6, rel, sizeof(rel)));
    assert(!normalize_rel_subpath("", 0, rel, sizeof(rel)));
    std::printf("[PASS] test_path_normalization_and_safety\n");
}

static void test_overlay_index_priority_and_virtual_dirs() {
    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();

    const uint8_t low_buf[] = "low";
    const uint8_t high_buf[] = "high";
    assert(idx->register_memory_file("data/machines/custom_truck.toml", low_buf, 3, 10));
    assert(idx->register_memory_file("machines/custom_truck.toml", high_buf, 4, 80));
    // Lower priority after higher priority must NOT overwrite.
    assert(idx->register_memory_file("machines/custom_truck.toml", low_buf, 3, 20));
    assert(idx->file_count == 1u);

    const HashSlot* s = idx->find_path_slot("machines/custom_truck.toml", 26);
    assert(s && s->file_index == 0u);
    assert(idx->files[s->file_index].priority == 80);
    assert(idx->files[s->file_index].mem_size == 4u);

    // Virtual directories ("", "machines") must contain expected immediate children.
    const DirEntry* root = idx->find_dir("", 0);
    assert(root != nullptr);
    assert(root->first_child != kEmptySlot);
    assert(str_eq(idx->dir_children[root->first_child].name, "machines"));

    const DirEntry* mach = idx->find_dir("machines", 8);
    assert(mach != nullptr);
    assert(str_eq(idx->dir_children[mach->first_child].name, "custom_truck.toml"));

    // Negative lookup miss.
    assert(idx->find_path_slot("machines/nonexistent.toml", 25) == nullptr);
    std::printf("[PASS] test_overlay_index_priority_and_virtual_dirs\n");
}

static void test_key_level_toml_merge_and_array_append() {
    const char* base =
        "# Stock Dirt Town shop.toml\n"
        "version = 1\n"
        "\n"
        "[prices]\n"
        "bucket = 2500 # keep comment lines around\n"
        "breaker = 8000\n"
        "\n"
        "[world]\n"
        "autosave_min = 5\n";

    const char* patch_low =
        "[prices]\n"
        "bucket = 1500\n"
        "custom_winch = 4200\n"
        "\n"
        "[[catalog]]\n"
        "id = \"kenworth_w900a\"\n"
        "price = 95000\n";

    const char* patch_high =
        "[prices]\n"
        "bucket = 999\n"
        "\n"
        "[mod_tweaks]\n"
        "enabled = true\n"
        "\n"
        "[[catalog]]\n"
        "id = \"water_tank\"\n"
        "price = 18000\n";

    auto scratch = std::make_unique<TomlMergeScratch>();
    char mid[4096]{};
    size_t mid_len = 0;
    assert(merge_toml_text(base, std::strlen(base), patch_low, std::strlen(patch_low), mid, sizeof(mid), mid_len, scratch.get()));
    mid[mid_len] = '\0';

    char final_buf[4096]{};
    size_t final_len = 0;
    assert(merge_toml_text(mid, mid_len, patch_high, std::strlen(patch_high), final_buf, sizeof(final_buf), final_len, scratch.get()));
    final_buf[final_len] = '\0';

    // Untouched comment & stock keys preserved; bucket updated twice (high wins); new keys & [[catalog]] composed!
    assert(std::strstr(final_buf, "# Stock Dirt Town shop.toml") != nullptr);
    assert(std::strstr(final_buf, "version = 1") != nullptr);
    assert(std::strstr(final_buf, "bucket = 999") != nullptr);
    assert(std::strstr(final_buf, "bucket = 2500") == nullptr);
    assert(std::strstr(final_buf, "bucket = 1500") == nullptr);
    assert(std::strstr(final_buf, "breaker = 8000") != nullptr);
    assert(std::strstr(final_buf, "custom_winch = 4200") != nullptr);
    assert(std::strstr(final_buf, "autosave_min = 5") != nullptr);
    assert(std::strstr(final_buf, "[mod_tweaks]\nenabled = true") != nullptr);
    assert(std::strstr(final_buf, "id = \"kenworth_w900a\"") != nullptr);
    assert(std::strstr(final_buf, "id = \"water_tank\"") != nullptr);

    // Verify ascending priority patch collection order.
    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();
    assert(idx->register_memory_toml_patch("shop.toml", patch_high, std::strlen(patch_high), 90));
    assert(idx->register_memory_toml_patch("shop.toml", patch_low, std::strlen(patch_low), 10));
    uint32_t order[4]{};
    const size_t n = idx->collect_patches_ordered("shop.toml", 9, order, 4);
    assert(n == 2u);
    assert(idx->patches[order[0]].priority == 10);
    assert(idx->patches[order[1]].priority == 90);
    std::printf("[PASS] test_key_level_toml_merge_and_array_append\n");
}

static void test_order_toml_parsing_and_escape_rejection() {
    const char* order_toml =
        "\xEF\xBB\xBF"
        "# Ordered overlay roots\n"
        "[[overlay]]\n"
        "id = \"tweak-b\"\n"
        "path = \"dt_overlays/tweak-b\"\n"
        "priority = 20\n"
        "merge_toml = true # merge keys\n"
        "notes = \"\"\"\n"
        "ignored multi-line metadata\n"
        "\"\"\"\n"
        "\n"
        "[[overlay]]\n"
        "id = \"escape-dotdot\"\n"
        "path = \"../outside\"\n"
        "priority = 5\n"
        "merge_toml = true\n"
        "\n"
        "[[overlay]]\n"
        "id = \"escape-nested-dotdot\"\n"
        "path = \"dt_overlays/../../secret\"\n"
        "priority = 6\n"
        "\n"
        "[[overlay]]\n"
        "id = \"escape-drive\"\n"
        "path = \"C:/Windows/System32\"\n"
        "priority = 7\n"
        "\n"
        "[[overlay]]\n"
        "id = \"escape-abs\"\n"
        "path = \"/etc/passwd\"\n"
        "priority = 8\n"
        "\n"
        "[[overlay]]\n"
        "id = \"escape-unc\"\n"
        "path = '\\\\server\\share\\overlay'\n"
        "priority = 9\n"
        "\n"
        "[[overlay]]\n"
        "id = \"disabled-mod\"\n"
        "path = \"dt_overlays/disabled\"\n"
        "priority = 1\n"
        "enabled = false\n"
        "\n"
        "[[overlay]]\n"
        "id = \"tweak-a\"\n"
        "path = \"dt_overlays\\\\tweak-a/\"\n"
        "priority = 10\n"
        "merge_toml = true\n"
        "\n"
        "[[overlay]]\n"
        "id = \"asset-pack\"\n"
        "path = \"dt_overlays/asset-pack\"\n"
        "priority = 10\n"
        "merge_toml = false\n"
        "\n"
        "[[overlay]]\n"
        "id = \"bad-priority\"\n"
        "path = \"dt_overlays/bad-prio\"\n"
        "priority = \"not-an-int\"\n";

    OverlayRootSpec roots[16]{};
    const size_t n = parse_order_toml(order_toml, std::strlen(order_toml), roots, 16);
    assert(n == 3u);

    // Ascending (priority, sequence) order:
    //   0: tweak-a (priority 10, earlier in file, merge_toml=true)
    //   1: asset-pack (priority 10, later in file, merge_toml=false)
    //   2: tweak-b (priority 20, merge_toml=true)
    assert(str_eq(roots[0].id, "tweak-a"));
    assert(str_eq(roots[0].rel_path, "dt_overlays/tweak-a"));
    assert(roots[0].priority == 10);
    assert(roots[0].merge_toml == true);

    assert(str_eq(roots[1].id, "asset-pack"));
    assert(str_eq(roots[1].rel_path, "dt_overlays/asset-pack"));
    assert(roots[1].priority == 10);
    assert(roots[1].merge_toml == false);

    assert(str_eq(roots[2].id, "tweak-b"));
    assert(str_eq(roots[2].rel_path, "dt_overlays/tweak-b"));
    assert(roots[2].priority == 20);
    assert(roots[2].merge_toml == true);

    std::printf("[PASS] test_order_toml_parsing_and_escape_rejection\n");
}

static void test_multi_mod_full_toml_key_level_merge() {
    const char* stock_rock =
        "# Stock rock.toml\n"
        "[hammer]\n"
        "damage = 100\n"
        "weight = 450\n"
        "impact_radius = 1.2\n"
        "\n"
        "[drill]\n"
        "speed = 1.0\n"
        "heat_rate = 0.35\n"
        "\n"
        "[economy]\n"
        "payout = 50\n";

    // Two independent merge_toml=true tweak mods editing different keys in rock.toml.
    const char* mod_hammer_tweak =
        "[hammer]\n"
        "damage = 320\n"
        "spark_scale = 1.5\n";

    const char* mod_drill_tweak =
        "[drill]\n"
        "speed = 2.4\n"
        "\n"
        "[custom_tweak]\n"
        "enabled = true\n";

    // Third higher-priority tweak overriding damage only (must keep mod_hammer_tweak's spark_scale!).
    const char* mod_balance_override =
        "[hammer]\n"
        "damage = 275\n";

    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();
    // Register intentionally out of priority order to verify ascending priority sorting.
    assert(idx->register_memory_toml_patch("rock.toml", mod_balance_override, std::strlen(mod_balance_override), 30, true));
    assert(idx->register_memory_toml_patch("rock.toml", mod_drill_tweak, std::strlen(mod_drill_tweak), 20, true));
    assert(idx->register_memory_toml_patch("rock.toml", mod_hammer_tweak, std::strlen(mod_hammer_tweak), 10, true));

    const HashSlot* rock_slot = idx->find_path_slot("rock.toml", 9);
    assert(rock_slot != nullptr);
    assert(rock_slot->file_index == kEmptySlot); // Does NOT clobber stock data.pack as direct file override!
    assert(rock_slot->patch_count == 3u);
    assert(rock_slot->has_fallback_file == 1u);

    uint32_t order[8]{};
    const size_t n = idx->collect_patches_ordered("rock.toml", 9, order, 8);
    assert(n == 3u);
    assert(idx->patches[order[0]].priority == 10);
    assert(idx->patches[order[1]].priority == 20);
    assert(idx->patches[order[2]].priority == 30);

    auto scratch = std::make_unique<TomlMergeScratch>();
    char buf_a[4096]{};
    char buf_b[4096]{};
    std::memcpy(buf_a, stock_rock, std::strlen(stock_rock) + 1u);
    size_t cur_len = std::strlen(stock_rock);
    for (size_t i = 0; i < n; ++i) {
        const auto& pe = idx->patches[order[i]];
        size_t next_len = 0;
        assert(merge_toml_text(buf_a, cur_len, pe.mem_data, pe.mem_size, buf_b, sizeof(buf_b) - 1u, next_len, scratch.get()));
        buf_b[next_len] = '\0';
        std::memcpy(buf_a, buf_b, next_len + 1u);
        cur_len = next_len;
    }

    // All untouched stock keys + comments survive, Mod 1 + Mod 2 edits both survive, Mod 3 wins on damage.
    assert(std::strstr(buf_a, "# Stock rock.toml") != nullptr);
    assert(std::strstr(buf_a, "damage = 275") != nullptr);
    assert(std::strstr(buf_a, "damage = 100") == nullptr);
    assert(std::strstr(buf_a, "damage = 320") == nullptr);
    assert(std::strstr(buf_a, "weight = 450") != nullptr);
    assert(std::strstr(buf_a, "impact_radius = 1.2") != nullptr);
    assert(std::strstr(buf_a, "spark_scale = 1.5") != nullptr);
    assert(std::strstr(buf_a, "speed = 2.4") != nullptr);
    assert(std::strstr(buf_a, "speed = 1.0") == nullptr);
    assert(std::strstr(buf_a, "heat_rate = 0.35") != nullptr);
    assert(std::strstr(buf_a, "payout = 50") != nullptr);
    assert(std::strstr(buf_a, "[custom_tweak]\nenabled = true") != nullptr);

    // Brand-new .toml file in merge_toml=true roots: verify virtual dir discovery and fallback base + merge!
    const char* new_base = "[machine]\nname = \"Baja\"\ntop_speed = 40\n";
    const char* new_tweak = "[machine]\ntop_speed = 55\n";
    assert(idx->register_memory_toml_patch("machines/brand_new.toml", new_base, std::strlen(new_base), 10, true));
    assert(idx->register_memory_toml_patch("machines/brand_new.toml", new_tweak, std::strlen(new_tweak), 20, true));

    const DirEntry* mach_dir = idx->find_dir("machines", 8);
    assert(mach_dir != nullptr && mach_dir->first_child != kEmptySlot);
    assert(str_eq(idx->dir_children[mach_dir->first_child].name, "brand_new.toml"));

    const size_t new_n = idx->collect_patches_ordered("machines/brand_new.toml", 23, order, 8);
    assert(new_n == 2u && idx->patches[order[0]].allow_as_base);
    size_t merged_new_len = 0;
    assert(merge_toml_text(
        idx->patches[order[0]].mem_data, idx->patches[order[0]].mem_size,
        idx->patches[order[1]].mem_data, idx->patches[order[1]].mem_size,
        buf_b, sizeof(buf_b) - 1u, merged_new_len, scratch.get()
    ));
    buf_b[merged_new_len] = '\0';
    assert(std::strstr(buf_b, "name = \"Baja\"") != nullptr);
    assert(std::strstr(buf_b, "top_speed = 55") != nullptr);
    assert(std::strstr(buf_b, "top_speed = 40") == nullptr);

    std::printf("[PASS] test_multi_mod_full_toml_key_level_merge\n");
}

static void test_site_edits_parsing_and_application() {
    const char* edits_toml =
        "# Optional in-memory site edits\n"
        "[[site_edit]]\n"
        "file = \"props.toml\"\n"
        "find = \"old text\"\n"
        "replace = \"new text\"\n"
        "\n"
        "[[site_edit]]\n"
        "file = \"props.toml\"\n"
        "find = \"dup\"\n"
        "replace = \"SHOULD_SKIP\"\n"
        "\n"
        "[[site_edit]]\n"
        "file = \"data/props.toml\"\n"
        "append = \"\"\"\n"
        "[[prop]]\n"
        "id = \"custom_cone\"\n"
        "\"\"\"\n"
        "\n"
        "[[site_edit]]\n"
        "file = \"../escape.toml\"\n"
        "find = \"a\"\n"
        "replace = \"b\"\n"
        "\n"
        "[[site_edit]]\n"
        "file = \"props.toml\"\n"
        "find = \"missing_replace_key\"\n"
        "\n"
        "[[site_edit]]\n"
        "file = \"sites/valley/valley.toml\"\n"
        "find = \"remove_me = true\\n\"\n"
        "replace = \"\"\n"
        "append = 'extra_flag = true'\n";

    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();
    const size_t added = parse_site_edits_toml(edits_toml, std::strlen(edits_toml), *idx);
    assert(added == 4u);
    assert(idx->site_edit_count == 4u);

    // Site-edit-only path must be reachable in hash table, but NOT claim to be a new virtual file.
    const HashSlot* pslot = idx->find_path_slot("props.toml", 10);
    assert(pslot != nullptr);
    assert(pslot->file_index == kEmptySlot);
    assert(pslot->has_fallback_file == 0u);
    assert(pslot->site_edit_count == 3u);

    uint32_t se_ids[8]{};
    const size_t pn = idx->collect_site_edits_ordered("props.toml", 10, se_ids, 8);
    assert(pn == 3u);

    // Start with a buffer that has no trailing '\n', 1 occurrence of "old text", and 2 occurrences of "dup".
    const char* orig = "title = \"old text\"\na = \"dup\"\nb = \"dup\"";
    char cur[2048]{};
    char tmp[2048]{};
    std::memcpy(cur, orig, std::strlen(orig) + 1u);
    size_t cur_len = std::strlen(orig);
    size_t tmp_len = 0;

    // Edit 0: exact single occurrence "old text" -> "new text" succeeds.
    assert(apply_site_edit(cur, cur_len, idx->site_edits[se_ids[0]], tmp, sizeof(tmp) - 1u, tmp_len));
    tmp[tmp_len] = '\0';
    assert(str_eq(tmp, "title = \"new text\"\na = \"dup\"\nb = \"dup\""));
    std::memcpy(cur, tmp, tmp_len + 1u);
    cur_len = tmp_len;

    // Edit 1: "dup" occurs TWICE -> fail-closed skip without mutating!
    assert(!apply_site_edit(cur, cur_len, idx->site_edits[se_ids[1]], tmp, sizeof(tmp) - 1u, tmp_len));
    assert(tmp_len == 0u);

    // Also test 0 occurrences and overlapping double occurrences ("aa" in "aaa") -> both fail closed!
    SiteEditEntry missing_edit{};
    str_copy(missing_edit.find, sizeof(missing_edit.find), "not_present");
    missing_edit.find_len = 11;
    str_copy(missing_edit.replace, sizeof(missing_edit.replace), "x");
    missing_edit.replace_len = 1;
    missing_edit.has_replace = 1;
    assert(!apply_site_edit(cur, cur_len, missing_edit, tmp, sizeof(tmp) - 1u, tmp_len));

    SiteEditEntry overlap_edit{};
    str_copy(overlap_edit.find, sizeof(overlap_edit.find), "aa");
    overlap_edit.find_len = 2;
    str_copy(overlap_edit.replace, sizeof(overlap_edit.replace), "bb");
    overlap_edit.replace_len = 2;
    overlap_edit.has_replace = 1;
    assert(!apply_site_edit("aaa", 3, overlap_edit, tmp, sizeof(tmp) - 1u, tmp_len));

    // Edit 2: append onto buffer without trailing '\n' -> inserts leading '\n' cleanly!
    assert(apply_site_edit(cur, cur_len, idx->site_edits[se_ids[2]], tmp, sizeof(tmp) - 1u, tmp_len));
    tmp[tmp_len] = '\0';
    assert(str_eq(tmp, "title = \"new text\"\na = \"dup\"\nb = \"dup\"\n[[prop]]\nid = \"custom_cone\"\n"));

    // Append onto buffer that ALREADY ends in '\n' -> does NOT insert duplicate '\n'.
    const char* ended_nl = "x = 1\n";
    assert(apply_site_edit(ended_nl, std::strlen(ended_nl), idx->site_edits[se_ids[2]], tmp, sizeof(tmp) - 1u, tmp_len));
    tmp[tmp_len] = '\0';
    assert(str_eq(tmp, "x = 1\n[[prop]]\nid = \"custom_cone\"\n"));

    // Valley edit: delete via empty replace + append.
    const size_t vn = idx->collect_site_edits_ordered("sites/valley/valley.toml", 24, se_ids, 8);
    assert(vn == 1u);
    const char* valley = "name = \"valley\"\nremove_me = true\nsize = 10";
    assert(apply_site_edit(valley, std::strlen(valley), idx->site_edits[se_ids[0]], tmp, sizeof(tmp) - 1u, tmp_len));
    tmp[tmp_len] = '\0';
    assert(str_eq(tmp, "name = \"valley\"\nsize = 10\nextra_flag = true"));

    std::printf("[PASS] test_site_edits_parsing_and_application\n");
}

static void test_find_unique_pattern_and_pe_section() {
    static constexpr uint8_t kSig[30] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u,
        0x48u, 0x81u, 0xECu, 0x28u, 0x04u, 0x00u, 0x00u,
        0x48u, 0x8Du, 0xBCu, 0x24u, 0x80u, 0x00u, 0x00u, 0x00u,
        0x49u, 0x89u, 0xCCu,
    };

    uint8_t buf[256];
    std::memset(buf, 0x90, sizeof(buf));

    // 0 matches -> kPatternNotFound.
    assert(find_unique_pattern(buf, sizeof(buf), kSig, sizeof(kSig)) == kPatternNotFound);

    // 1 match at exact offset 73 -> returns 73.
    std::memcpy(buf + 73, kSig, sizeof(kSig));
    assert(find_unique_pattern(buf, sizeof(buf), kSig, sizeof(kSig)) == 73u);

    // 1 match at offset 0 (start boundary) and exact tail boundary.
    std::memset(buf, 0xCC, sizeof(buf));
    std::memcpy(buf, kSig, sizeof(kSig));
    assert(find_unique_pattern(buf, sizeof(buf), kSig, sizeof(kSig)) == 0u);

    std::memset(buf, 0xCC, sizeof(buf));
    std::memcpy(buf + sizeof(buf) - sizeof(kSig), kSig, sizeof(kSig));
    assert(find_unique_pattern(buf, sizeof(buf), kSig, sizeof(kSig)) == sizeof(buf) - sizeof(kSig));

    // 2 matches -> ambiguous -> kPatternNotFound (fail-closed!).
    std::memcpy(buf + 16, kSig, sizeof(kSig));
    assert(find_unique_pattern(buf, sizeof(buf), kSig, sizeof(kSig)) == kPatternNotFound);

    // Overlapping double match -> kPatternNotFound.
    const uint8_t ov_buf[4] = {0xAAu, 0xAAu, 0xAAu, 0x00u};
    const uint8_t ov_pat[2] = {0xAAu, 0xAAu};
    assert(find_unique_pattern(ov_buf, sizeof(ov_buf), ov_pat, sizeof(ov_pat)) == kPatternNotFound);

    // Invalid inputs -> kPatternNotFound.
    assert(find_unique_pattern(nullptr, 10, kSig, sizeof(kSig)) == kPatternNotFound);
    assert(find_unique_pattern(buf, sizeof(buf), nullptr, 4) == kPatternNotFound);
    assert(find_unique_pattern(buf, sizeof(buf), kSig, 0) == kPatternNotFound);
    assert(find_unique_pattern(buf, 10, kSig, sizeof(kSig)) == kPatternNotFound);

    // Synthetic PE image .text section discovery + unique pattern scan.
    uint8_t pe[0x2000]{};
    pe[0] = 'M';
    pe[1] = 'Z';
    const uint32_t pe_off = 0x80u;
    pe[0x3C] = static_cast<uint8_t>(pe_off);
    pe[pe_off + 0] = 'P';
    pe[pe_off + 1] = 'E';
    pe[pe_off + 6] = 2u;     // NumberOfSections = 2
    pe[pe_off + 20] = 0xF0u; // SizeOfOptionalHeader = 0xF0
    const size_t sec0 = pe_off + 24u + 0xF0u;
    std::memcpy(pe + sec0, ".text\0\0\0", 8);
    // VirtualSize = 0x0800, VirtualAddress = 0x1000
    pe[sec0 + 9] = 0x08u;
    pe[sec0 + 13] = 0x10u;
    const size_t sec1 = sec0 + 40u;
    std::memcpy(pe + sec1, ".rdata\0\0", 8);
    pe[sec1 + 9] = 0x04u;
    pe[sec1 + 13] = 0x18u;

    std::memcpy(pe + 0x1000u + 0x120u, kSig, sizeof(kSig));
    uint32_t text_va = 0, text_sz = 0;
    assert(find_pe_section(pe, sizeof(pe), ".text", text_va, text_sz));
    assert(text_va == 0x1000u && text_sz == 0x0800u);
    assert(find_unique_pattern(pe + text_va, text_sz, kSig, sizeof(kSig)) == 0x120u);
    assert(!find_pe_section(pe, sizeof(pe), ".nonexist", text_va, text_sz));
    assert(!find_pe_section(pe, 0x100u, ".text", text_va, text_sz));

    std::printf("[PASS] test_find_unique_pattern_and_pe_section\n");
}

static void test_gcc_string_sso_and_vec_growth() {
    g_alloc_count = 0;
    g_free_count = 0;

    GccString s{};
    gcc_string_init_empty(&s);
    // Short SSO string (<= 15 bytes): zero heap allocs.
    assert(gcc_string_assign(&s, "short.toml", 10, mock_op_new, mock_op_delete));
    assert(gcc_string_is_sso(&s) && s.size == 10 && str_eq(s.ptr, "short.toml"));
    assert(g_alloc_count == 0u);

    // Heap string (> 15 bytes): allocates cleanly via game operator new.
    const char* long_str = "machines/kenworth_w900a_hooklift_custom.toml";
    assert(gcc_string_assign(&s, long_str, std::strlen(long_str), mock_op_new, mock_op_delete));
    assert(!gcc_string_is_sso(&s) && str_eq(s.ptr, long_str));
    assert(g_alloc_count == 1u);

    // Shrink back to SSO frees old heap buffer cleanly.
    assert(gcc_string_assign(&s, "tiny", 4, mock_op_new, mock_op_delete));
    assert(gcc_string_is_sso(&s) && str_eq(s.ptr, "tiny"));
    assert(g_free_count == 1u);

    // GccStringVec growth + dedup + SSO relocation across reallocations.
    GccStringVec vec{nullptr, nullptr, nullptr};
    for (int i = 0; i < 20; ++i) {
        char name[32];
        if (i % 2 == 0)
            std::snprintf(name, sizeof(name), "s%d.toml", i);
        else
            std::snprintf(name, sizeof(name), "long_custom_vehicle_%02d.toml", i);
        assert(gcc_string_vec_append_unique(&vec, name, std::strlen(name), mock_op_new, mock_op_delete));
        // Duplicate append must be ignored.
        assert(gcc_string_vec_append_unique(&vec, name, std::strlen(name), mock_op_new, mock_op_delete));
    }
    assert(static_cast<size_t>(vec.end - vec.begin) == 20u);
    for (int i = 0; i < 20; ++i) {
        char expected[32];
        if (i % 2 == 0)
            std::snprintf(expected, sizeof(expected), "s%d.toml", i);
        else
            std::snprintf(expected, sizeof(expected), "long_custom_vehicle_%02d.toml", i);
        assert(str_eq(vec.begin[i].ptr, expected));
        if (std::strlen(expected) <= 15u)
            assert(gcc_string_is_sso(&vec.begin[i]));
    }
    // Clean up mock allocations so ASan LeakSanitizer sees 0 leaks.
    for (GccString* it = vec.begin; it < vec.end; ++it) {
        if (!gcc_string_is_sso(it))
            mock_op_delete(it->ptr, it->capacity + 1u);
    }
    mock_op_delete(vec.begin, static_cast<size_t>(vec.cap_end - vec.begin) * sizeof(GccString));
    assert(g_alloc_count == g_free_count);

    // GccStringVecSize ({data, size, cap}) path for Staging 4 build 27601761+.
    GccStringVecSize svec{nullptr, 0u, 0u};
    for (int i = 0; i < 20; ++i) {
        char name[32];
        if (i % 2 == 0)
            std::snprintf(name, sizeof(name), "s%d.toml", i);
        else
            std::snprintf(name, sizeof(name), "long_custom_vehicle_%02d.toml", i);
        assert(gcc_string_vec_append_unique(reinterpret_cast<GccStringVec*>(&svec), name, std::strlen(name), mock_op_new, mock_op_delete, true));
        assert(gcc_string_vec_append_unique(reinterpret_cast<GccStringVec*>(&svec), name, std::strlen(name), mock_op_new, mock_op_delete, true));
    }
    assert(svec.size == 20u);
    assert(svec.cap >= 20u);
    for (size_t i = 0; i < svec.size; ++i) {
        char expected[32];
        if (i % 2 == 0)
            std::snprintf(expected, sizeof(expected), "s%zu.toml", i);
        else
            std::snprintf(expected, sizeof(expected), "long_custom_vehicle_%02zu.toml", i);
        assert(str_eq(svec.data[i].ptr, expected));
        if (std::strlen(expected) <= 15u)
            assert(gcc_string_is_sso(&svec.data[i]));
    }
    for (size_t i = 0; i < svec.size; ++i) {
        if (!gcc_string_is_sso(&svec.data[i]))
            mock_op_delete(svec.data[i].ptr, svec.data[i].capacity + 1u);
    }
    mock_op_delete(svec.data, svec.cap * sizeof(GccString));
    assert(g_alloc_count == g_free_count);
    std::printf("[PASS] test_gcc_string_sso_and_vec_growth\n");
}

static void test_multiline_toml_arrays_and_strings() {
    // Realistic machines/excavator.toml style multiline house_boxes array + multiline strings.
    const char* base =
        "# Stock excavator.toml\n"
        "[chassis]\n"
        "mass = 18500.0\n"
        "house_boxes = [\n"
        "    { center = [0.0, 1.25, -0.45], half = [1.05, 0.85, 1.40] }, # cab [keep]\n"
        "    { center = [0.0, 1.00, -2.15], half = [1.20, 0.70, 0.95] }, # counterweight {rear}\n"
        "]\n"
        "notes = \"\"\"\n"
        "Line one with [fake_section]\n"
        "mass = 999999\n"
        "\"\"\"\n"
        "literal_doc = '''\n"
        "[also_fake]\n"
        "top_speed = 0.0\n"
        "'''\n"
        "top_speed = 8.5\n";

    // Patch 1: replace multiline house_boxes with a new multiline array + update notes + top_speed.
    const char* patch =
        "[chassis]\n"
        "house_boxes = [\n"
        "    { center = [0.0, 1.40, -0.30], half = [1.15, 0.90, 1.50] },\n"
        "    { center = [0.0, 1.10, -2.30], half = [1.25, 0.75, 1.00] },\n"
        "    { center = [0.0, 0.95, 0.90], half = [0.60, 0.45, 0.55] },\n"
        "]\n"
        "notes = \"\"\"\n"
        "Patched multiline\n"
        "[not_a_header]\n"
        "\"\"\"\n"
        "top_speed = 12.0\n";

    auto scratch = std::make_unique<TomlMergeScratch>();
    char out[8192]{};
    size_t out_len = 0;
    assert(merge_toml_text(base, std::strlen(base), patch, std::strlen(patch), out, sizeof(out) - 1u, out_len, scratch.get()));
    out[out_len] = '\0';

    // Untouched keys & literal multiline doc survive.
    assert(std::strstr(out, "# Stock excavator.toml") != nullptr);
    assert(std::strstr(out, "mass = 18500.0") != nullptr);
    assert(std::strstr(out, "literal_doc = '''\n[also_fake]\ntop_speed = 0.0\n'''") != nullptr);
    // All old house_boxes continuation lines MUST be completely gone (zero orphans!).
    assert(std::strstr(out, "1.25, -0.45") == nullptr);
    assert(std::strstr(out, "1.00, -2.15") == nullptr);
    assert(std::strstr(out, "counterweight") == nullptr);
    // New multiline house_boxes present and NOT misparsed as "{ center" key!
    assert(std::strstr(out, "1.40, -0.30") != nullptr);
    assert(std::strstr(out, "0.95, 0.90") != nullptr);
    // Multiline notes replaced cleanly, top_speed updated, fake header inside """ never became a section.
    assert(std::strstr(out, "Patched multiline\n[not_a_header]") != nullptr);
    assert(std::strstr(out, "Line one with [fake_section]") == nullptr);
    assert(std::strstr(out, "top_speed = 12.0") != nullptr);
    assert(std::strstr(out, "top_speed = 8.5") == nullptr);

    // Patch 2: edit ONLY mass while leaving multiline house_boxes untouched -> preserved verbatim!
    const char* mass_only = "[chassis]\nmass = 21000.0\n";
    char out2[8192]{};
    size_t out2_len = 0;
    assert(merge_toml_text(base, std::strlen(base), mass_only, std::strlen(mass_only), out2, sizeof(out2) - 1u, out2_len, scratch.get()));
    out2[out2_len] = '\0';
    assert(std::strstr(out2, "mass = 21000.0") != nullptr);
    assert(std::strstr(out2, "mass = 18500.0") == nullptr);
    assert(std::strstr(out2, "1.25, -0.45") != nullptr);
    assert(std::strstr(out2, "1.00, -2.15") != nullptr);
    assert(std::strstr(out2, "mass = 999999") != nullptr); // Inside """...""" untouched!

    std::printf("[PASS] test_multiline_toml_arrays_and_strings\n");
}

static void test_array_table_subtables_normalized_keys_and_delete() {
    const char* base =
        "[a.b]\n"
        "alpha = 1\n"
        "remove_me = [\n"
        "    { x = 1, y = 2 },\n"
        "    { x = 3, y = 4 },\n"
        "]\n"
        "beta = 2\n"
        "\n"
        "[\"a.b\"]\n"
        "distinct = true\n"
        "\n"
        "[prices]\n"
        "bucket = 2500\n"
        "legacy_flag = true\n"
        "\n"
        "[[catalog]]\n"
        "id = \"stock_dump\"\n"
        "[catalog.engine]\n"
        "power = 300\n"
        "\n"
        "[world]\n"
        "gravity = 9.81\n";

    // Patch exercises:
    //  - normalized [ a . "b" ] matching [a.b] (and NOT colliding with ["a.b"]!)
    //  - quoted key "alpha" matching bare alpha
    //  - explicit deletion via __DT_DELETE__ for both single-line and multiline array values
    //  - deleting a non-existent key in a brand-new section (must not emit ghost header!)
    //  - [[catalog]] followed by [catalog.engine] and [catalog.engine.turbo] BEFORE [world]
    const char* patch =
        "[ a . \"b\" ]\n"
        "\"alpha\" = 42\n"
        "remove_me = __DT_DELETE__ # drop multiline array\n"
        "\n"
        "[\"prices\"]\n"
        "'bucket' = 1999\n"
        "legacy_flag = __DT_DELETE__\n"
        "nonexistent = __DT_DELETE__\n"
        "\n"
        "[ghost_only_delete]\n"
        "nope = __DT_DELETE__\n"
        "\n"
        "[[catalog]]\n"
        "id = \"custom_hauler\"\n"
        "price = 120000\n"
        "[catalog.engine]\n"
        "power = 540\n"
        "[catalog.engine.turbo]\n"
        "boost = 1.6\n"
        "\n"
        "[world]\n"
        "gravity = 9.50\n";

    auto scratch = std::make_unique<TomlMergeScratch>();
    char out[8192]{};
    size_t out_len = 0;
    assert(merge_toml_text(base, std::strlen(base), patch, std::strlen(patch), out, sizeof(out) - 1u, out_len, scratch.get()));
    out[out_len] = '\0';

    // Normalized matching worked and kept ["a.b"] distinct.
    assert(std::strstr(out, "\"alpha\" = 42") != nullptr);
    assert(std::strstr(out, "alpha = 1") == nullptr);
    assert(std::strstr(out, "beta = 2") != nullptr);
    assert(std::strstr(out, "[\"a.b\"]\ndistinct = true") != nullptr);
    // Multiline & single-line deletions completely removed values and never emitted __DT_DELETE__ or ghost sections.
    assert(std::strstr(out, "remove_me") == nullptr);
    assert(std::strstr(out, "{ x = 1, y = 2 }") == nullptr);
    assert(std::strstr(out, "legacy_flag") == nullptr);
    assert(std::strstr(out, "__DT_DELETE__") == nullptr);
    assert(std::strstr(out, "[ghost_only_delete]") == nullptr);
    assert(std::strstr(out, "'bucket' = 1999") != nullptr);
    assert(std::strstr(out, "bucket = 2500") == nullptr);
    // [world] after [[catalog]]+subtables merged cleanly into base [world].
    assert(std::strstr(out, "gravity = 9.50") != nullptr);
    assert(std::strstr(out, "gravity = 9.81") == nullptr);
    // Base [[catalog]] + [catalog.engine] untouched (power = 300).
    assert(std::strstr(out, "id = \"stock_dump\"\n[catalog.engine]\npower = 300") != nullptr);
    // Appended [[catalog]] MUST precede its nested [catalog.engine] and [catalog.engine.turbo]!
    const char* p_cat = std::strstr(out, "id = \"custom_hauler\"");
    const char* p_eng = std::strstr(out, "power = 540");
    const char* p_trb = std::strstr(out, "boost = 1.6");
    assert(p_cat != nullptr && p_eng != nullptr && p_trb != nullptr);
    assert(p_cat < p_eng && p_eng < p_trb);

    std::printf("[PASS] test_array_table_subtables_normalized_keys_and_delete\n");
}

static void test_toml_merge_cap_warnings() {
    auto scratch = std::make_unique<TomlMergeScratch>();
    // Generate kMaxTomlOps + 5 keys to trigger ops cap warning cleanly.
    std::string big_ops = "[many]\n";
    for (size_t i = 0; i < kMaxTomlOps + 5u; ++i) {
        char line[48];
        std::snprintf(line, sizeof(line), "k_%zu = %zu\n", i, i);
        big_ops += line;
    }
    int warn_calls = 0;
    auto warn_cb = [](const char*, void* ctx) {
        ++(*static_cast<int*>(ctx));
    };
    char out[4096]{};
    size_t out_len = 0;
    const bool ok_ops = merge_toml_text(
        "[many]\nk_0 = 0\n", 15,
        big_ops.c_str(), big_ops.size(),
        out, sizeof(out), out_len, scratch.get(), warn_cb, &warn_calls
    );
    assert(!ok_ops);
    assert(scratch->ops_truncated > 0u);
    assert(warn_calls == 1);

    // Generate kMaxTomlAppends + 3 [[item]] blocks to trigger appends cap warning.
    std::string big_appends;
    for (size_t i = 0; i < kMaxTomlAppends + 3u; ++i) {
        char blk[48];
        std::snprintf(blk, sizeof(blk), "[[item]]\nid = %zu\n", i);
        big_appends += blk;
    }
    warn_calls = 0;
    const bool ok_app = merge_toml_text(
        "x = 1\n", 6,
        big_appends.c_str(), big_appends.size(),
        out, sizeof(out), out_len, scratch.get(), warn_cb, &warn_calls
    );
    assert(!ok_app);
    assert(scratch->appends_truncated > 0u);
    assert(warn_calls == 1);

    // Verify collect_patches_ordered reports truncation when caller cap is smaller than patch count.
    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();
    for (int i = 0; i < 6; ++i)
        assert(idx->register_memory_toml_patch("shop.toml", "x = 1\n", 6, i));
    uint32_t small_ids[4]{};
    bool trunc = false;
    const size_t got = idx->collect_patches_ordered("shop.toml", 9, small_ids, 4, &trunc);
    assert(got == 4u && trunc);

    std::printf("[PASS] test_toml_merge_cap_warnings\n");
}

static void test_large_dir_listing_over_512_files() {
    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();
    static const uint8_t payload[4] = {'o', 'k', '\n', 0};
    constexpr size_t kTotalFiles = 1200;
    for (size_t i = 0; i < kTotalFiles; ++i) {
        char path[64];
        std::snprintf(path, sizeof(path), "machines/vehicle_%04zu.toml", i);
        assert(idx->register_memory_file(path, payload, 3, 50));
    }
    assert(idx->file_count == kTotalFiles);
    assert(idx->dir_children_dropped == 0u);
    assert(idx->dirs_dropped == 0u);

    const DirEntry* mach = idx->find_dir("machines", 8);
    assert(mach != nullptr);
    size_t child_count = 0;
    uint32_t cur = mach->first_child;
    while (cur != kEmptySlot) {
        ++child_count;
        cur = idx->dir_children[cur].next;
    }
    assert(child_count == kTotalFiles);
    std::printf("[PASS] test_large_dir_listing_over_512_files\n");
}

static void test_memory_override_priority_eviction_no_leak() {
    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();
    size_t allocs = 0;
    size_t frees = 0;
    auto alloc_buf = [&](const char* s) -> uint8_t* {
        const size_t n = std::strlen(s);
        auto* p = static_cast<uint8_t*>(std::malloc(n));
        assert(p != nullptr);
        std::memcpy(p, s, n);
        ++allocs;
        return p;
    };
    auto free_buf = [&](const uint8_t* p) {
        if (p) {
            std::free(const_cast<uint8_t*>(p));
            ++frees;
        }
    };

    // 1. Register initial buffer at prio 50 -> stored.
    uint8_t* b50 = alloc_buf("prio50");
    auto r1 = idx->register_memory_file_ex("shop.toml", b50, 6, 50);
    assert(r1.ok && r1.stored && !r1.replaced_existing && r1.evicted_mem_data == nullptr);

    // 2. Register lower-priority buffer at prio 20 -> rejected (stored == false), caller frees immediately.
    uint8_t* b20 = alloc_buf("prio20");
    auto r2 = idx->register_memory_file_ex("shop.toml", b20, 6, 20);
    assert(r2.ok && !r2.stored && r2.kept_existing && r2.evicted_mem_data == nullptr);
    free_buf(b20);

    // 3. Register higher-priority buffer at prio 80 -> replaces b50 and returns evicted_mem_data == b50!
    uint8_t* b80 = alloc_buf("prio80");
    auto r3 = idx->register_memory_file_ex("shop.toml", b80, 6, 80);
    assert(r3.ok && r3.stored && r3.replaced_existing && r3.evicted_mem_data == b50);
    free_buf(r3.evicted_mem_data);

    // 4. Register higher-priority disk file at prio 100 -> replaces b80 and returns evicted_mem_data == b80!
    char prev_src[64]{};
    auto r4 = idx->register_disk_file_ex("shop.toml", "C:\\overlay\\shop.toml", 100, prev_src, sizeof(prev_src));
    assert(r4.ok && r4.stored && r4.replaced_existing && r4.evicted_mem_data == b80);
    assert(str_eq(prev_src, "[memory]"));
    free_buf(r4.evicted_mem_data);

    assert(allocs == 3u && frees == 3u);
    std::printf("[PASS] test_memory_override_priority_eviction_no_leak\n");
}

static void test_utf8_wide_4byte_surrogate_pairs() {
    // Mix of ASCII, 2-byte (U+00E9 'é'), 3-byte (U+20AC '€'), and 4-byte (U+1F69C tractor, U+1D11E clef, U+20000 CJK Ext B).
    const char* u8 = "C:\\Mods\\caf\xC3\xA9_\xE2\x82\xAC_\xF0\x9F\x9A\x9C_\xF0\x9D\x84\x9E_\xF0\xA0\x80\x80\\shop.toml";
    char16_t wide[128]{};
    utf8_to_wide(u8, wide, 128);

    // Verify exact UTF-16 surrogate pairs for U+1F69C (D83D DE9C), U+1D11E (D834 DD1E), U+20000 (D840 DC00).
    bool found_tractor = false;
    bool found_clef = false;
    bool found_cjk = false;
    for (size_t i = 0; wide[i] != 0 && wide[i + 1] != 0; ++i) {
        if (wide[i] == 0xD83Du && wide[i + 1] == 0xDE9Cu) found_tractor = true;
        if (wide[i] == 0xD834u && wide[i + 1] == 0xDD1Eu) found_clef = true;
        if (wide[i] == 0xD840u && wide[i + 1] == 0xDC00u) found_cjk = true;
    }
    assert(found_tractor && found_clef && found_cjk);

    // Round-trip UTF-16 -> UTF-8 must match original byte-for-byte!
    char roundtrip[128]{};
    wide_to_utf8(wide, roundtrip, sizeof(roundtrip));
    assert(str_eq(roundtrip, u8));

    // Boundary check: buffer with room for only 1 char16_t + NUL must NOT emit a lone high surrogate!
    const char* only_tractor = "\xF0\x9F\x9A\x9C";
    char16_t tiny[2]{0x5555u, 0x5555u};
    utf8_to_wide(only_tractor, tiny, 2);
    assert(tiny[0] == 0);

    // Buffer of size 3 fits both surrogates + NUL cleanly.
    char16_t exact3[3]{};
    utf8_to_wide(only_tractor, exact3, 3);
    assert(exact3[0] == 0xD83Du && exact3[1] == 0xDE9Cu && exact3[2] == 0);

    std::printf("[PASS] test_utf8_wide_4byte_surrogate_pairs\n");
}

static void run_microbenchmarks() {
#ifdef DT_OVERLAY_BENCH
    auto idx = std::make_unique<OverlayIndex>();
    idx->reset();
    // Populate 64 realistic mod file overrides.
    static uint8_t dummy[16]{};
    char paths[64][64]{};
    for (int i = 0; i < 64; ++i) {
        std::snprintf(paths[i], sizeof(paths[i]), "machines/mod_vehicle_%02d/chassis.toml", i);
        idx->register_memory_file(paths[i], dummy, sizeof(dummy), 50);
    }
    const char* miss_key = "sites/valley/valley.toml";
    const size_t miss_len = std::strlen(miss_key);
    const char* hit_key = paths[37];
    const size_t hit_len = std::strlen(hit_key);

    constexpr int kIters = 1000000;
    volatile uint64_t sink = 0;

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        const HashSlot* s = idx->find_path_slot(miss_key, miss_len);
        sink += (s != nullptr);
    }
    auto t1 = std::chrono::steady_clock::now();
    const double miss_ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / kIters;

    auto t2 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        const HashSlot* s = idx->find_path_slot(hit_key, hit_len);
        sink += (s != nullptr);
    }
    auto t3 = std::chrono::steady_clock::now();
    const double hit_ns = std::chrono::duration<double, std::nano>(t3 - t2).count() / kIters;

    // Linear scan baseline for 64 overrides (comparison reference)
    auto t4 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        bool found = false;
        for (uint32_t j = 0; j < idx->file_count; ++j) {
            if (idx->files[j].pack_path_len == miss_len && mem_eq(idx->files[j].pack_path, miss_key, miss_len)) {
                found = true;
                break;
            }
        }
        sink += found;
    }
    auto t5 = std::chrono::steady_clock::now();
    const double linear_miss_ns = std::chrono::duration<double, std::nano>(t5 - t4).count() / kIters;

    // TOML key-level merge microbenchmark on a realistic 4 KiB shop/machine TOML.
    static char base_toml[8192];
    size_t blen = 0;
    for (int s = 0; s < 16; ++s) {
        blen += static_cast<size_t>(std::snprintf(
            base_toml + blen, sizeof(base_toml) - blen,
            "[section_%02d]\nprice = %d\nmass = %.1f\nmax_speed = %.1f\ngear_ratio = 3.5\n\n",
            s, 1000 + s * 250, 4500.0 + s * 100.0, 18.0 + s * 0.5));
    }
    const char* patch = "[section_07]\nprice = 4200\nnew_flag = true\n\n[[catalog]]\nid = \"custom_01\"\n";
    const size_t plen = std::strlen(patch);
    auto bscratch = std::make_unique<TomlMergeScratch>();
    static char merged_out[16384];
    size_t out_len = 0;
    constexpr int kMergeIters = 50000;
    auto t6 = std::chrono::steady_clock::now();
    for (int i = 0; i < kMergeIters; ++i) {
        merge_toml_text(base_toml, blen, patch, plen, merged_out, sizeof(merged_out), out_len, bscratch.get());
        sink += out_len;
    }
    auto t7 = std::chrono::steady_clock::now();
    const double merge_us = std::chrono::duration<double, std::micro>(t7 - t6).count() / kMergeIters;

    std::printf(
        "BENCH_JSON:{\"miss_ns\":%.2f,\"hit_ns\":%.2f,\"linear_miss_ns\":%.2f,\"merge_us\":%.2f,\"base_bytes\":%zu,\"sink\":%llu}\n",
        miss_ns, hit_ns, linear_miss_ns, merge_us, blen, static_cast<unsigned long long>(sink)
    );
#endif
}

static void test_extract_aob_pack_path() {
    char out[kMaxPackPath];
    size_t n = 0;
    const char* gdir = "C:\\Games\\Dirt Town";
    const char* gdir_slash = "C:\\Games\\Dirt Town\\";
    const char* gdir_fwd = "Z:/SteamLibrary/steamapps/common/Dirt Town///";

    // Relative paths without ':' delegate directly to normalize_pack_path().
    assert(extract_aob_pack_path("data/props.toml", 15, gdir, out, sizeof(out), &n));
    assert(str_eq(out, "props.toml") && n == 10u);
    assert(extract_aob_pack_path("./data/props.toml", 17, gdir, out, sizeof(out), &n));
    assert(str_eq(out, "props.toml") && n == 10u);
    assert(extract_aob_pack_path("data/props.toml", 15, nullptr, out, sizeof(out), &n));
    assert(str_eq(out, "props.toml") && n == 10u);
    assert(!extract_aob_pack_path("../data/props.toml", 18, gdir, out, sizeof(out)));

    // Absolute <game_dir>\data\... and <game_dir>/data/... paths (with or without trailing slash on game_dir).
    const char* abs_bs = "C:\\Games\\Dirt Town\\data\\props.toml";
    assert(extract_aob_pack_path(abs_bs, std::strlen(abs_bs), gdir, out, sizeof(out), &n));
    assert(str_eq(out, "props.toml") && n == 10u);
    assert(extract_aob_pack_path(abs_bs, std::strlen(abs_bs), gdir_slash, out, sizeof(out), &n));
    assert(str_eq(out, "props.toml") && n == 10u);

    const char* abs_fs = "C:/Games/Dirt Town/data/machines/excavator.toml";
    assert(extract_aob_pack_path(abs_fs, std::strlen(abs_fs), gdir, out, sizeof(out), &n));
    assert(str_eq(out, "machines/excavator.toml") && n == 23u);

    const char* abs_z = "z:\\steamlibrary/steamapps\\common\\dirt town//DATA\\props.toml";
    assert(extract_aob_pack_path(abs_z, std::strlen(abs_z), gdir_fwd, out, sizeof(out), &n));
    assert(str_eq(out, "props.toml") && n == 10u);

    // Case-insensitive drive and folder name differences must still match game_dir.
    const char* abs_ci = "c:\\GAMES\\dIrT tOwN\\Data\\sites\\valley\\valley.toml";
    assert(extract_aob_pack_path(abs_ci, std::strlen(abs_ci), gdir, out, sizeof(out), &n));
    assert(str_eq(out, "sites/valley/valley.toml") && n == 24u);

    // Mismatched drive, mismatched folder, or sibling prefix must reject cleanly.
    const char* wrong_drv = "D:\\Games\\Dirt Town\\data\\props.toml";
    assert(!extract_aob_pack_path(wrong_drv, std::strlen(wrong_drv), gdir, out, sizeof(out)));
    const char* wrong_dir = "C:\\Games\\Dirt Town Backup\\data\\props.toml";
    assert(!extract_aob_pack_path(wrong_dir, std::strlen(wrong_dir), gdir, out, sizeof(out)));
    assert(!extract_aob_pack_path(abs_bs, std::strlen(abs_bs), nullptr, out, sizeof(out)));
    assert(!extract_aob_pack_path(abs_bs, std::strlen(abs_bs), "", out, sizeof(out)));

    // Strict rejection of overlay, mods, external/AppData saves, and traversal paths (zero recursion risk).
    const char* overlay_p = "C:\\Games\\Dirt Town\\overlay\\props.toml";
    assert(!extract_aob_pack_path(overlay_p, std::strlen(overlay_p), gdir, out, sizeof(out)));

    const char* mod_data_p = "C:\\Games\\Dirt Town\\mods\\custom-mod\\data\\props.toml";
    assert(!extract_aob_pack_path(mod_data_p, std::strlen(mod_data_p), gdir, out, sizeof(out)));

    const char* appdata_p = "D:\\AppData\\Roaming\\Dirt Town\\data\\save.dat";
    assert(!extract_aob_pack_path(appdata_p, std::strlen(appdata_p), gdir, out, sizeof(out)));

    const char* data_sib_p = "C:\\Games\\Dirt Town\\data_backup\\props.toml";
    assert(!extract_aob_pack_path(data_sib_p, std::strlen(data_sib_p), gdir, out, sizeof(out)));

    const char* trav1 = "C:\\Games\\Dirt Town\\data\\..\\overlay\\props.toml";
    assert(!extract_aob_pack_path(trav1, std::strlen(trav1), gdir, out, sizeof(out)));

    const char* trav2 = "C:\\Games\\Dirt Town\\data\\machines\\..\\..\\secret.toml";
    assert(!extract_aob_pack_path(trav2, std::strlen(trav2), gdir, out, sizeof(out)));

    const char* colon_rem = "C:\\Games\\Dirt Town\\data\\props.toml:stream";
    assert(!extract_aob_pack_path(colon_rem, std::strlen(colon_rem), gdir, out, sizeof(out)));

    const char* data_only = "C:\\Games\\Dirt Town\\data\\";
    assert(!extract_aob_pack_path(data_only, std::strlen(data_only), gdir, out, sizeof(out)));

    std::printf("[PASS] test_extract_aob_pack_path\n");
}

static void test_aob_read_site_chaining() {
    static constexpr uint8_t kPristine[30] = {
        0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
        0x55u, 0x57u, 0x56u, 0x53u,
        0x48u, 0x81u, 0xECu, 0x28u, 0x04u, 0x00u, 0x00u,
        0x48u, 0x8Du, 0xBCu, 0x24u, 0x80u, 0x00u, 0x00u, 0x00u,
        0x49u, 0x89u, 0xCCu,
    };
    static constexpr uint8_t kTail[29] = {
        0x48u, 0x8Du, 0xBCu, 0x24u, 0x80u, 0x00u, 0x00u, 0x00u,
        0x49u, 0x89u, 0xCCu,
        0x48u, 0x8Du, 0x74u, 0x24u, 0x70u,
        0x48u, 0x89u, 0xD3u,
        0x48u, 0x89u, 0x7Cu, 0x24u, 0x70u,
        0xC6u, 0x84u, 0x24u, 0x80u, 0x00u,
    };

    // 1. Pristine site -> Pristine.
    uint8_t buf[256]{};
    std::memcpy(buf + 32, kPristine, 19);
    std::memcpy(buf + 32 + 19, kTail, sizeof(kTail));
    auto m1 = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m1.kind == AobReadSiteKind::Pristine && m1.offset == 32u);

    // 2. Padded FF 25 00 00 00 00 <abs64> 90*5 prefix -> ChainedFf25 with exact target.
    uint8_t ff25_pad[19] = {0xFFu, 0x25u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x90u, 0x90u, 0x90u, 0x90u, 0x90u};
    const uint64_t target_ptr = 0x00007FF812345678ull;
    std::memcpy(ff25_pad + 6, &target_ptr, 8);
    std::memcpy(buf + 32, ff25_pad, sizeof(ff25_pad));
    auto m2 = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m2.kind == AobReadSiteKind::ChainedFf25 && m2.offset == 32u && m2.existing_target == target_ptr);

    // 2b. Unpadded 14-byte FF 25 00 00 00 00 <abs64> leaving kPristine[14..18] intact -> ChainedFf25.
    uint8_t ff25_unpad[19]{};
    std::memcpy(ff25_unpad, kPristine, 19);
    ff25_unpad[0] = 0xFFu;
    ff25_unpad[1] = 0x25u;
    std::memset(ff25_unpad + 2, 0, 4);
    const uint64_t far_target_ptr = 0x00007FFA98765430ull;
    std::memcpy(ff25_unpad + 6, &far_target_ptr, 8);
    std::memcpy(buf + 32, ff25_unpad, sizeof(ff25_unpad));
    auto m2b = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m2b.kind == AobReadSiteKind::ChainedFf25 && m2b.offset == 32u && m2b.existing_target == far_target_ptr);

    // 2c. FF 25 with unrecognized garbage at [14..18] -> reject fail-closed (None).
    uint8_t ff25_garbage[19]{};
    std::memcpy(ff25_garbage, ff25_unpad, sizeof(ff25_garbage));
    ff25_garbage[14] = 0xDEu;
    ff25_garbage[15] = 0xADu;
    ff25_garbage[16] = 0xBEu;
    ff25_garbage[17] = 0xEFu;
    ff25_garbage[18] = 0xCCu;
    std::memcpy(buf + 32, ff25_garbage, sizeof(ff25_garbage));
    auto m2c = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m2c.kind == AobReadSiteKind::None);

    // 2d. FF 25 with null target pointer -> reject fail-closed (None).
    uint8_t ff25_zero[19]{};
    std::memcpy(ff25_zero, ff25_unpad, sizeof(ff25_zero));
    std::memset(ff25_zero + 6, 0, 8);
    std::memcpy(buf + 32, ff25_zero, sizeof(ff25_zero));
    auto m2d = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m2d.kind == AobReadSiteKind::None);

    // 3. E9 <rel32> detour prefix -> ChainedE9 with signed rel32.
    std::memcpy(buf + 32, kPristine, 19);
    buf[32] = 0xE9u;
    const int32_t rel = -0x12345;
    std::memcpy(buf + 33, &rel, 4);
    auto m3 = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m3.kind == AobReadSiteKind::ChainedE9 && m3.offset == 32u);
    assert(static_cast<int64_t>(m3.existing_target) == static_cast<int64_t>(rel));

    // 4. Duplicate tail -> fail closed (None).
    std::memcpy(buf + 140 + 19, kTail, sizeof(kTail));
    auto m4 = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m4.kind == AobReadSiteKind::None);

    // 5. Unknown corrupted prefix (single tail match) -> fail closed (None).
    std::memset(buf + 140, 0, 64);
    buf[32] = 0xCCu;
    auto m5 = find_unique_aob_read_site(buf, sizeof(buf), kPristine, sizeof(kPristine), kTail, sizeof(kTail), 19u);
    assert(m5.kind == AobReadSiteKind::None);

    std::printf("[PASS] test_aob_read_site_chaining\n");
}

struct MockPipeAllocState {
    size_t allocs = 0;
    size_t frees = 0;
    const char* disk_path_a = nullptr;
    const char* disk_body_a = nullptr;
    const char* disk_path_b = nullptr;
    const char* disk_body_b = nullptr;
    size_t warn_count = 0;
};

static void* mock_pipe_alloc(size_t bytes, void* ctx) {
    auto* st = static_cast<MockPipeAllocState*>(ctx);
    ++st->allocs;
    return std::malloc(bytes ? bytes : 1u);
}

static void mock_pipe_free(void* ptr, void* ctx) {
    if (!ptr)
        return;
    auto* st = static_cast<MockPipeAllocState*>(ctx);
    ++st->frees;
    std::free(ptr);
}

static uint8_t* mock_pipe_read_disk(const char* disk_path, size_t max_bytes, size_t& out_size, void* ctx) {
    out_size = 0;
    auto* st = static_cast<MockPipeAllocState*>(ctx);
    const char* body = nullptr;
    if (st->disk_path_a && str_eq(disk_path, st->disk_path_a))
        body = st->disk_body_a;
    else if (st->disk_path_b && str_eq(disk_path, st->disk_path_b))
        body = st->disk_body_b;
    if (!body)
        return nullptr;
    const size_t len = std::strlen(body);
    if (len > max_bytes)
        return nullptr;
    auto* buf = static_cast<uint8_t*>(mock_pipe_alloc(len ? len : 1u, ctx));
    if (!buf)
        return nullptr;
    if (len > 0)
        std::memcpy(buf, body, len);
    out_size = len;
    return buf;
}

static void mock_pipe_warn(const char*, void* ctx) {
    auto* st = static_cast<MockPipeAllocState*>(ctx);
    ++st->warn_count;
}

static void test_shared_merge_and_site_edit_pipeline() {
    auto idx = std::make_unique<OverlayIndex>();
    auto mscratch = std::make_unique<TomlMergeScratch>();

    const char* base =
        "# Stock shop\n"
        "[prices]\n"
        "bucket = 2500\n"
        "breaker = 8000\n"
        "dup = 1\n"
        "dup = 1\n";

    const char* disk_patch_low =
        "[prices]\n"
        "bucket = 1500\n"
        "winch = 3000\n";

    const char* mem_patch_high =
        "[prices]\n"
        "bucket = 999\n"
        "\n"
        "[[catalog]]\n"
        "id = \"survival_test_truck\"\n";

    MockPipeAllocState st{};
    st.disk_path_a = "C:\\Games\\Dirt Town\\dt_overlays\\low\\shop.toml";
    st.disk_body_a = disk_patch_low;
    st.disk_path_b = "C:\\Games\\Dirt Town\\dt_overlays\\missing\\shop.toml";
    st.disk_body_b = nullptr;

    OverlayPipelineOps ops{};
    ops.alloc_fn = &mock_pipe_alloc;
    ops.free_fn = &mock_pipe_free;
    ops.read_disk_fn = &mock_pipe_read_disk;
    ops.warn_fn = &mock_pipe_warn;
    ops.alloc_ctx = &st;
    ops.warn_ctx = &st;
    ops.max_merge_bytes = 256u * 1024u;

    // 1. Disk patch (prio 10) + Memory patch (prio 50) + chained [[site_edit]] (unique replace,
    //    skipped missing find, skipped ambiguous >1 find, and append).
    idx->reset();
    assert(idx->register_disk_toml_patch("shop.toml", st.disk_path_a, 10, true));
    assert(idx->register_memory_toml_patch("shop.toml", mem_patch_high, std::strlen(mem_patch_high), 50, false));
    assert(idx->register_site_edit("shop.toml", "bucket = 999", 12, "bucket = 777", 12, true, "", 0));
    assert(idx->register_site_edit("shop.toml", "not_present = 0", 15, "not_present = 1", 15, true, "", 0));
    assert(idx->register_site_edit("shop.toml", "dup = 1", 7, "dup = 2", 7, true, "", 0));
    assert(idx->register_site_edit("shop.toml", "", 0, "", 0, false, "[survival]\nactive = true\n", 25));

    uint32_t p_idx[8]{};
    const size_t p_cnt = idx->collect_patches_ordered("shop.toml", 9, p_idx, 8);
    assert(p_cnt == 2u);
    TomlPatchEntry patches[2] = {idx->patches[p_idx[0]], idx->patches[p_idx[1]]};
    const uint8_t* mem_copies[2] = {nullptr, reinterpret_cast<const uint8_t*>(mem_patch_high)};

    uint32_t se_idx[8]{};
    const size_t se_cnt = idx->collect_site_edits_ordered("shop.toml", 9, se_idx, 8);
    assert(se_cnt == 4u);
    SiteEditEntry edits[4] = {
        idx->site_edits[se_idx[0]],
        idx->site_edits[se_idx[1]],
        idx->site_edits[se_idx[2]],
        idx->site_edits[se_idx[3]],
    };

    OverlayPipelineResult res{};
    apply_overlay_merge_and_edits(
        base, std::strlen(base),
        patches, mem_copies, p_cnt, kPatternNotFound,
        edits, se_cnt,
        mscratch.get(), ops, res
    );
    assert(res.modified);
    assert(res.owned_buf != nullptr);
    assert(res.toml_merges_applied == 2u);
    assert(res.site_edits_applied == 2u);
    assert(res.cap_warnings == 0u);
    std::string out_s(res.owned_buf, res.len);
    assert(out_s.find("# Stock shop") != std::string::npos);
    assert(out_s.find("bucket = 777") != std::string::npos);
    assert(out_s.find("bucket = 999") == std::string::npos);
    assert(out_s.find("bucket = 2500") == std::string::npos);
    assert(out_s.find("winch = 3000") != std::string::npos);
    assert(out_s.find("breaker = 8000") != std::string::npos);
    assert(out_s.find("dup = 1") != std::string::npos);
    assert(out_s.find("dup = 2") == std::string::npos);
    assert(out_s.find("id = \"survival_test_truck\"") != std::string::npos);
    assert(out_s.find("[survival]\nactive = true") != std::string::npos);
    mock_pipe_free(res.owned_buf, &st);
    assert(st.allocs == st.frees);

    // 2. skip_up_to_patch = 0 (simulating allow_as_base fallback consuming patch 0 as base).
    OverlayPipelineResult res_fb{};
    apply_overlay_merge_and_edits(
        disk_patch_low, std::strlen(disk_patch_low),
        patches, mem_copies, p_cnt, 0u,
        nullptr, 0u,
        mscratch.get(), ops, res_fb
    );
    assert(res_fb.modified);
    assert(res_fb.owned_buf != nullptr);
    assert(res_fb.toml_merges_applied == 1u);
    assert(res_fb.site_edits_applied == 0u);
    std::string fb_s(res_fb.owned_buf, res_fb.len);
    assert(fb_s.find("bucket = 999") != std::string::npos);
    assert(fb_s.find("winch = 3000") != std::string::npos);
    assert(fb_s.find("id = \"survival_test_truck\"") != std::string::npos);
    mock_pipe_free(res_fb.owned_buf, &st);
    assert(st.allocs == st.frees);

    // 3. No-op pipeline (missing disk patch + non-matching site_edit) -> unmodified, zero leaks.
    TomlPatchEntry missing_patch{};
    missing_patch.kind = SourceKind::DiskFile;
    str_copy(missing_patch.disk_path, sizeof(missing_patch.disk_path), st.disk_path_b);
    OverlayPipelineResult res_noop{};
    apply_overlay_merge_and_edits(
        base, std::strlen(base),
        &missing_patch, nullptr, 1u, kPatternNotFound,
        &edits[1], 1u, // "not_present = 0"
        mscratch.get(), ops, res_noop
    );
    assert(!res_noop.modified);
    assert(res_noop.owned_buf == nullptr);
    assert(res_noop.toml_merges_applied == 0u);
    assert(res_noop.site_edits_applied == 0u);
    assert(st.allocs == st.frees);

    // 4. Empty output result (full replacement with empty string) -> modified=true, len=0, zero leaks.
    idx->reset();
    assert(idx->register_site_edit("tiny.toml", "only = 1", 8, "", 0, true, "", 0));
    OverlayPipelineResult res_empty{};
    apply_overlay_merge_and_edits(
        "only = 1", 8u,
        nullptr, nullptr, 0u, kPatternNotFound,
        &idx->site_edits[0], 1u,
        mscratch.get(), ops, res_empty
    );
    assert(res_empty.modified);
    assert(res_empty.owned_buf != nullptr);
    assert(res_empty.len == 0u);
    assert(res_empty.site_edits_applied == 1u);
    mock_pipe_free(res_empty.owned_buf, &st);
    assert(st.allocs == st.frees);

    // 5. Cap warning propagation when TOML patch exceeds kMaxTomlOps (zero leaks).
    std::string huge_patch = "[bulk]\n";
    for (size_t i = 0; i < kMaxTomlOps + 4u; ++i)
        huge_patch += "k" + std::to_string(i) + " = " + std::to_string(i) + "\n";
    TomlPatchEntry overflow_patch{};
    overflow_patch.kind = SourceKind::MemoryBuffer;
    overflow_patch.mem_data = huge_patch.c_str();
    overflow_patch.mem_size = huge_patch.size();
    OverlayPipelineResult res_cap{};
    apply_overlay_merge_and_edits(
        "[bulk]\nk0 = 0\n", 14u,
        &overflow_patch, nullptr, 1u, kPatternNotFound,
        nullptr, 0u,
        mscratch.get(), ops, res_cap
    );
    assert(!res_cap.modified);
    assert(res_cap.owned_buf == nullptr);
    assert(res_cap.cap_warnings == 1u);
    assert(st.warn_count == 1u);
    assert(st.allocs == st.frees);

    std::printf("[PASS] test_shared_merge_and_site_edit_pipeline\n");
}

static void test_survival_scratch_path_safety() {
    char dir_buf[kMaxDiskPath];
    size_t dir_len = 0;

    // Basic overlay/cache directory formatting & trailing slash normalization.
    assert(format_survival_overlay_dir("C:\\Games\\Dirt Town", dir_buf, sizeof(dir_buf), &dir_len));
    assert(str_eq(dir_buf, "C:\\Games\\Dirt Town\\dt_overlays"));
    assert(dir_len == std::strlen(dir_buf));

    assert(format_survival_cache_dir("C:\\Games\\Dirt Town\\\\", dir_buf, sizeof(dir_buf), &dir_len));
    assert(str_eq(dir_buf, "C:\\Games\\Dirt Town\\dt_overlays\\.cache"));
    assert(dir_len == std::strlen(dir_buf));

    // Reject empty/null, control chars, traversal segments, and undersized buffers.
    assert(!format_survival_cache_dir(nullptr, dir_buf, sizeof(dir_buf)));
    assert(!format_survival_cache_dir("", dir_buf, sizeof(dir_buf)));
    assert(!format_survival_cache_dir("\\\\\\", dir_buf, sizeof(dir_buf)));
    assert(!format_survival_cache_dir("C:\\Games\\..\\Evil", dir_buf, sizeof(dir_buf)));
    assert(!format_survival_cache_dir("C:\\Games\\Dirt\nTown", dir_buf, sizeof(dir_buf)));
    char tiny[24];
    assert(!format_survival_cache_dir("C:\\Games\\Dirt Town", tiny, sizeof(tiny)));

    // Scratch path formatting + filename parsing + PID round-trip + collision freedom.
    char p1[kMaxDiskPath];
    char p2[kMaxDiskPath];
    char p3[kMaxDiskPath];
    size_t p1_len = 0;
    assert(format_survival_scratch_path("C:\\Games\\Dirt Town\\", "shop.toml", 9u, 0x00001A2Bu, 1u, p1, sizeof(p1), &p1_len));
    assert(p1_len == std::strlen(p1));
    assert(format_survival_scratch_path("C:\\Games\\Dirt Town", "shop.toml", 9u, 0x00001A2Bu, 2u, p2, sizeof(p2)));
    assert(format_survival_scratch_path("C:\\Games\\Dirt Town", "machines/excavator.toml", 23u, 0x00001A2Bu, 1u, p3, sizeof(p3)));
    assert(!str_eq(p1, p2)); // Distinct seq -> distinct scratch file for concurrent reads.
    assert(!str_eq(p1, p3)); // Distinct pack path -> distinct FNV-1a hash prefix.

    const char* slash = std::strrchr(p1, '\\');
    assert(slash != nullptr);
    uint32_t parsed_pid = 0;
    assert(parse_survival_scratch_filename(slash + 1, &parsed_pid));
    assert(parsed_pid == 0x00001A2Bu);

    // Filename parser must reject anything outside our exact <16-hex>_<8-hex>_<8-hex>.tmp format.
    assert(!parse_survival_scratch_filename(nullptr));
    assert(!parse_survival_scratch_filename("user.tmp"));
    assert(!parse_survival_scratch_filename("0123456789abcdef_00001a2b_00000001.toml"));
    assert(!parse_survival_scratch_filename("0123456789abcdeg_00001a2b_00000001.tmp"));
    assert(!parse_survival_scratch_filename("0123456789abcdef-00001a2b_00000001.tmp"));
    assert(!parse_survival_scratch_filename("0123456789abcdef_00001a2b_00000001.tmp.bak"));
    assert(!parse_survival_scratch_filename("../0123456789abcdef_00001a2b_00000001.tmp"));

    // Reject invalid inputs / buffer overflow on scratch path builder (never silently truncate).
    assert(!format_survival_scratch_path("C:\\Games\\Dirt Town", "", 0u, 1u, 1u, p1, sizeof(p1)));
    assert(!format_survival_scratch_path("C:\\Games\\Dirt Town", "shop.toml", 9u, 1u, 1u, p1, 48u));

    // Recursion safety: extract_aob_pack_path MUST reject every generated scratch path across
    // drive-qualified, trailing-slash, forward-slash, UNC, and relative game_dir forms!
    const char* gdirs[] = {
        "C:\\Games\\Dirt Town",
        "C:\\Games\\Dirt Town\\",
        "Z:/SteamLibrary/steamapps/common/Dirt Town/",
        "\\\\fileserver\\games\\Dirt Town",
        "DirtTown",
    };
    char extracted[kMaxPackPath];
    for (const char* gd : gdirs) {
        char sp[kMaxDiskPath];
        size_t slen = 0;
        assert(format_survival_scratch_path(gd, "sites/valley/valley.toml", 24u, 4242u, 7u, sp, sizeof(sp), &slen));
        assert(!extract_aob_pack_path(sp, slen, gd, extracted, sizeof(extracted)));
    }
    // Also reject direct relative or data-prefixed cache paths, while still accepting UNC <game_dir>\data\...
    const char* rel_cache = "dt_overlays/.cache/0123456789abcdef_00001092_00000007.tmp";
    assert(!extract_aob_pack_path(rel_cache, std::strlen(rel_cache), "C:\\Games\\Dirt Town", extracted, sizeof(extracted)));
    const char* data_cache = "data/dt_overlays/.cache/0123456789abcdef_00001092_00000007.tmp";
    assert(!extract_aob_pack_path(data_cache, std::strlen(data_cache), "C:\\Games\\Dirt Town", extracted, sizeof(extracted)));
    const char* unc_data = "\\\\fileserver\\games\\Dirt Town\\data\\shop.toml";
    assert(extract_aob_pack_path(unc_data, std::strlen(unc_data), "\\\\fileserver\\games\\Dirt Town", extracted, sizeof(extracted)));
    assert(str_eq(extracted, "shop.toml"));
    const char* unc_other = "\\\\other\\share\\data\\shop.toml";
    assert(!extract_aob_pack_path(unc_other, std::strlen(unc_other), "C:\\Games\\Dirt Town", extracted, sizeof(extracted)));

    std::printf("[PASS] test_survival_scratch_path_safety\n");
}

int main() {
    test_path_normalization_and_safety();
    test_extract_aob_pack_path();
    test_survival_scratch_path_safety();
    test_overlay_index_priority_and_virtual_dirs();
    test_key_level_toml_merge_and_array_append();
    test_order_toml_parsing_and_escape_rejection();
    test_multi_mod_full_toml_key_level_merge();
    test_site_edits_parsing_and_application();
    test_shared_merge_and_site_edit_pipeline();
    test_find_unique_pattern_and_pe_section();
    test_aob_read_site_chaining();
    test_gcc_string_sso_and_vec_growth();
    test_multiline_toml_arrays_and_strings();
    test_array_table_subtables_normalized_keys_and_delete();
    test_toml_merge_cap_warnings();
    test_large_dir_listing_over_512_files();
    test_memory_override_priority_eviction_no_leak();
    test_utf8_wide_4byte_surrogate_pairs();
    run_microbenchmarks();
    std::printf("ALL ASSET OVERLAY TESTS PASSED!\n");
    return 0;
}
