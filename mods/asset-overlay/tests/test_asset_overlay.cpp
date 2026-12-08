/* ASan+UBSan deterministic C++20 unit tests + microbenchmark for mods/asset-overlay/src/overlay_core.h. */

#include "../src/overlay_core.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
    std::printf("[PASS] test_path_normalization_and_safety\n");
}

static void test_overlay_index_priority_and_virtual_dirs() {
    OverlayIndex idx{};
    idx.reset();

    const uint8_t low_buf[] = "low";
    const uint8_t high_buf[] = "high";
    assert(idx.register_memory_file("data/machines/custom_truck.toml", low_buf, 3, 10));
    assert(idx.register_memory_file("machines/custom_truck.toml", high_buf, 4, 80));
    // Lower priority after higher priority must NOT overwrite.
    assert(idx.register_memory_file("machines/custom_truck.toml", low_buf, 3, 20));
    assert(idx.file_count == 1u);

    const HashSlot* s = idx.find_path_slot("machines/custom_truck.toml", 26);
    assert(s && s->file_index == 0u);
    assert(idx.files[s->file_index].priority == 80);
    assert(idx.files[s->file_index].mem_size == 4u);

    // Virtual directories ("", "machines") must contain expected immediate children.
    const DirEntry* root = idx.find_dir("", 0);
    assert(root != nullptr);
    assert(root->first_child != kEmptySlot);
    assert(str_eq(idx.dir_children[root->first_child].name, "machines"));

    const DirEntry* mach = idx.find_dir("machines", 8);
    assert(mach != nullptr);
    assert(str_eq(idx.dir_children[mach->first_child].name, "custom_truck.toml"));

    // Negative lookup miss.
    assert(idx.find_path_slot("machines/nonexistent.toml", 25) == nullptr);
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

    static TomlMergeScratch scratch{};
    char mid[4096]{};
    size_t mid_len = 0;
    assert(merge_toml_text(base, std::strlen(base), patch_low, std::strlen(patch_low), mid, sizeof(mid), mid_len, &scratch));
    mid[mid_len] = '\0';

    char final_buf[4096]{};
    size_t final_len = 0;
    assert(merge_toml_text(mid, mid_len, patch_high, std::strlen(patch_high), final_buf, sizeof(final_buf), final_len, &scratch));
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
    OverlayIndex idx{};
    idx.reset();
    assert(idx.register_memory_toml_patch("shop.toml", patch_high, std::strlen(patch_high), 90));
    assert(idx.register_memory_toml_patch("shop.toml", patch_low, std::strlen(patch_low), 10));
    uint32_t order[4]{};
    const size_t n = idx.collect_patches_ordered("shop.toml", 9, order, 4);
    assert(n == 2u);
    assert(idx.patches[order[0]].priority == 10);
    assert(idx.patches[order[1]].priority == 90);
    std::printf("[PASS] test_key_level_toml_merge_and_array_append\n");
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
    OverlayIndex idx{};
    idx.reset();
    // Populate 64 realistic mod file overrides.
    static uint8_t dummy[16]{};
    char paths[64][64]{};
    for (int i = 0; i < 64; ++i) {
        std::snprintf(paths[i], sizeof(paths[i]), "machines/mod_vehicle_%02d/chassis.toml", i);
        idx.register_memory_file(paths[i], dummy, sizeof(dummy), 50);
    }
    const char* miss_key = "sites/valley/valley.toml";
    const size_t miss_len = std::strlen(miss_key);
    const char* hit_key = paths[37];
    const size_t hit_len = std::strlen(hit_key);

    constexpr int kIters = 1000000;
    volatile uint64_t sink = 0;

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        const HashSlot* s = idx.find_path_slot(miss_key, miss_len);
        sink += (s != nullptr);
    }
    auto t1 = std::chrono::steady_clock::now();
    const double miss_ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / kIters;

    auto t2 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        const HashSlot* s = idx.find_path_slot(hit_key, hit_len);
        sink += (s != nullptr);
    }
    auto t3 = std::chrono::steady_clock::now();
    const double hit_ns = std::chrono::duration<double, std::nano>(t3 - t2).count() / kIters;

    // Linear scan baseline for 64 overrides (comparison reference)
    auto t4 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        bool found = false;
        for (uint32_t j = 0; j < idx.file_count; ++j) {
            if (idx.files[j].pack_path_len == miss_len && mem_eq(idx.files[j].pack_path, miss_key, miss_len)) {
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
    static TomlMergeScratch bscratch{};
    static char merged_out[16384];
    size_t out_len = 0;
    constexpr int kMergeIters = 50000;
    auto t6 = std::chrono::steady_clock::now();
    for (int i = 0; i < kMergeIters; ++i) {
        merge_toml_text(base_toml, blen, patch, plen, merged_out, sizeof(merged_out), out_len, &bscratch);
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
    test_gcc_string_sso_and_vec_growth();
    run_microbenchmarks();
    std::printf("ALL ASSET OVERLAY TESTS PASSED!\n");
    return 0;
}
