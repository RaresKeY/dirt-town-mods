/* ASan+UBSan deterministic C++20 unit tests + microbenchmark for mods/asset-overlay/src/overlay_core.h. */

#include "../src/overlay_core.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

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
    std::printf("[PASS] test_gcc_string_sso_and_vec_growth\n");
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

int main() {
    test_path_normalization_and_safety();
    test_overlay_index_priority_and_virtual_dirs();
    test_key_level_toml_merge_and_array_append();
    test_order_toml_parsing_and_escape_rejection();
    test_multi_mod_full_toml_key_level_merge();
    test_site_edits_parsing_and_application();
    test_find_unique_pattern_and_pe_section();
    test_gcc_string_sso_and_vec_growth();
    run_microbenchmarks();
    std::printf("ALL ASSET OVERLAY TESTS PASSED!\n");
    return 0;
}
