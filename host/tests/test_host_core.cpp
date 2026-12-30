/* ASan+UBSan deterministic C++20 unit test suite for host/host_core.h. */

#include "../host_core.h"
#include "../host_mods_menu.h"
#include "../sha256.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace dt_host;

static void test_json_scoped_manifest_parsing() {
    // Nested objects & escaped strings with decoy keys MUST NOT shadow top-level or plugin fields!
    const char* json = R"({
      "schema": 2,
      "id": "dlss",
      "name": "Dirt Town DLSS & DLAA",
      "summary": "Decoy \"priority\": 999 and \"dll\": \"evil.dll\" inside string",
      "providers": [
        { "id": "ngx", "name": "Decoy Provider Name", "priority": 1 }
      ],
      "steam_build_id": "27184849",
      "stock_exe_sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
      "supported_exe_sha256": ["aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"],
      "allow_unknown_build": false,
      "conflicts": ["fsr"],
      "requires": ["core-optimizations"],
      "plugin": {
        "dll": "dlss.dll",
        "abi_version": 1,
        "priority": 42
      }
    })";

    DiscoveredPlugin p{};
    assert(parse_plugin_manifest(json, "dlss", p));
    assert(cstr_eq(p.id, "dlss"));
    assert(cstr_eq(p.name, "Dirt Town DLSS & DLAA"));
    assert(cstr_eq(p.dll_rel, "dlss.dll"));
    assert(p.priority == 42);
    assert(!p.allow_unknown_build);
    assert(conflicts_with(p, "fsr"));
    assert(!conflicts_with(p, "outlines"));
    assert(plugin_supports_exe(p, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    assert(plugin_supports_exe(p, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));
    assert(!plugin_supports_exe(p, "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"));

    // Shader pack (no "plugin" object) must be skipped cleanly even if it has shader_pack.priority.
    const char* pack_json = R"({
      "schema": 2,
      "id": "materials-combined",
      "name": "1K Combined PBR",
      "shader_pack": { "priority": 100, "patches_dir": "patches" }
    })";
    DiscoveredPlugin sp{};
    assert(!parse_plugin_manifest(pack_json, "materials-combined", sp));

    // Boolean token boundary check ("trueXYZ" must NOT parse as true).
    bool b = true;
    assert(!extract_json_bool_in(R"({"allow_unknown_build": trueXYZ})", "allow_unknown_build", b));
    assert(extract_json_bool_in(R"({"allow_unknown_build": true})", "allow_unknown_build", b) && b == true);

    std::printf("[PASS] test_json_scoped_manifest_parsing\n");
}

static bool parse_version_test_mod(const char* id, const std::string& fields, DiscoveredPlugin& out) {
    const std::string manifest = R"({"schema":2,"plugin":{"dll":"plugin.dll"},)" + fields + "}";
    return parse_plugin_manifest(manifest.c_str(), id, out);
}

static void test_build_requirements() {
    DiscoveredPlugin mod{};
    std::string entries;
    const std::string hash(64, 'a'), last(64, 'b');
    for (int i = 0; i < 16; ++i)
        entries += '"' + hash + R"(", )";
    const std::string prefix = R"("supported_exe_sha256":[)";
    assert(parse_version_test_mod("test", prefix + entries + '"' + last + R"("])", mod));
    assert(plugin_supports_exe(mod, last.c_str()));
    assert(!plugin_supports_exe(mod, std::string(64, 'c').c_str()));
    assert(parse_version_test_mod("test", R"("allow_unknown_build":true,"supported_exe_sha256":[])", mod));
    assert(!parse_version_test_mod("test", prefix + '"' + hash + R"(",])", mod));
    assert(!parse_version_test_mod("test", prefix + '"' + hash + R"("],"supported_exe_sha256":[])", mod));
    assert(!parse_version_test_mod("test", R"("conflicts":[")" + std::string(2305, 'a') + R"("])", mod));
    assert(!parse_version_test_mod("test", R"("requires":[")" + std::string(1025, 'a') + R"("])", mod));
    assert(!parse_plugin_manifest(R"({"plugin":{"dll":"a.dll","dll":"b.dll"}})", "test", mod));
    for (auto invalid : {R"("plugin":{"dll":"b.dll"})", R"("conflicts":{})", R"("requires":{})",
                         R"("requires":[],"requires":[])", R"("conflicts":[],"conflicts":[])",
                         R"("supported_exe_sha256":{})", R"("supported_exe_sha256":[])",
                         R"("stock_exe_sha256":"bad")", R"("allow_unknown_build":"false")",
                         R"("allow_unknown_build":true,"allow_unknown_build":false)"})
        assert(!parse_version_test_mod("test", invalid, mod));
    assert(!parse_version_test_mod("test", prefix + entries + entries + entries + entries + '"' + last + R"("])", mod));
}

static void test_versioned_requires_manifest() {
    DiscoveredPlugin mod{};
    assert(parse_version_test_mod("vehicle", R"(
        "summary":"requires_versions",
        "ignored":{"requires_versions":{"unknown":"not a floor"}},
        "vers\u0069on":"0.\u0031.0",
        "requires":["co\u0072e","overlay"],
        "requires\u005fversions":{"co\u0072e":"65535.65535.\u0030"}
    )", mod));
    assert(mod.package_version == parse_mod_package_version("0.1.0"));
    assert(cstr_eq(mod.requires_csv, "core,overlay"));
    assert(mod.requires_version_count == 1);
    assert(required_package_version(mod, "core") == parse_mod_package_version("65535.65535.0"));
    assert(required_package_version(mod, "overlay") == 0);
    assert(parse_version_test_mod("vehicle", R"("requires":[],"requires_versions":{})", mod));
    assert(mod.requires_version_count == 0);

    assert(parse_mod_package_version("0.0.0") == 1);
    assert(parse_mod_package_version("0.10.0") > parse_mod_package_version("0.9.65535"));
    assert(parse_mod_package_version("65535.65535.65535") != 0);
    for (const char* version : {"", "00.0.0", "1.01.0", "1.0.01", "1.0", "1.0.0.0", "1.0.0-rc1", " 1.0.0",
                                "65536.1.1", "1.65536.1", "1.1.65536", "1.1.9999999999999999999999"}) {
        assert(parse_mod_package_version(version) == 0);
    }

    const char* invalid_fields[] = {
        R"("requires":["core"],"requires_versions":null)",
        R"("requires":["core"],"requires_versions":["1.2.3"])",
        R"("requires":["core"],"requires_versions":{"core":1})",
        R"("requires":["core"],"requires_versions":{"core":"1.02.3"})",
        R"("requires":["core"],"requires_versions":{"core":"1.65536.3"})",
        R"("requires":["core"],"requires_versions":{"core":"\u00001.2.3"})",
        R"("requires":["core"],"requires_versions":{"Core":"1.2.3"})",
        R"("requires":["core"],"requires_versions":{"core":"1.2.3","co\u0072e":"1.2.3"})",
        R"("requires":["core"],"requires_versions":{"core":"1.2.3",})",
        R"("requires":[] "requires_versions":{})",
        R"("requires":[],"requires_versions":{},)",
        R"("requires":["core"],"requires_versions":{},"requires\u005fversions":{"core":"1.2.3"})",
        R"("requires":["core"],"require\u0073":["core"],"requires_versions":{"core":"1.2.3"})",
        R"("requires":["core"],"require\u0073":["core"],"requires_versions":{})",
        R"("requires":[["core"]],"requires_versions":{"core":"1.2.3"})",
        R"("requires":["vehicle"],"requires_versions":{"vehicle":"1.2.3"})",
        R"("requires":["overlay"],"requires_versions":{"core":"1.2.3"})",
        R"("version":"0.0.0","vers\u0069on":"9.9.9")",
    };
    for (const char* fields : invalid_fields)
        assert(!parse_version_test_mod("vehicle", fields, mod));

    std::string required_ids;
    std::string floors;
    for (size_t i = 0; i <= kMaxVersionedRequires; ++i) {
        if (i) {
            required_ids += ",";
            floors += ",";
        }
        std::string escaped_id;
        for (unsigned j = 0; j < 46; ++j)
            escaped_id += "\\u0061";
        escaped_id += i < 10 ? "0" : "";
        escaped_id += std::to_string(i);
        required_ids += "\"" + escaped_id + "\"";
        floors += "\"" + escaped_id + "\":\"1.2.3\"";
        if (i + 1 >= kMaxVersionedRequires) {
            const bool parsed = parse_version_test_mod(
                "vehicle", "\"requires\":[" + required_ids + "],\"requires_versions\":{" + floors + "}", mod
            );
            assert(parsed == (i + 1 == kMaxVersionedRequires));
        }
    }
    std::printf("[PASS] test_versioned_requires_manifest\n");
}

static void test_versioned_dependency_planning_and_choices() {
    DiscoveredPlugin mods[3]{};
    assert(parse_version_test_mod("a", R"("requires":["b"])", mods[0]));
    assert(parse_version_test_mod("b", R"("requires":["c"],"requires_versions":{"c":"0.10.0"})", mods[1]));
    assert(parse_version_test_mod("c", R"("version":"0.9.0")", mods[2]));
    for (auto& mod : mods)
        mod.enabled = true;
    size_t order[3]{};
    assert(plan_plugin_load_order(mods, 3, "known", order, 3) == 1);
    assert(cstr_eq(mods[order[0]].id, "c"));
    assert(mods[0].skip_reason == SkipReason::MissingRequirement && cstr_eq(mods[0].skip_detail, "b"));
    assert(mods[1].skip_reason == SkipReason::MissingRequirement);
    assert(cstr_eq(mods[1].skip_detail, "c >= 0.10.0 (installed: 0.9.0)"));

    char detail[192]{};
    uint8_t enabled[3]{1, 1, 1};
    assert(validate_mod_choices(mods, 3, enabled, detail, sizeof(detail)) == DT_MOD_ERR_MISSING_REQUIREMENT);
    assert(cstr_eq(detail, "c"));
    assert(validate_mod_choices_ex(mods, 3, enabled, detail, sizeof(detail)) == DT_MOD_ERR_MISSING_REQUIREMENT);
    assert(cstr_contains_ci(detail, "c >= 0.10.0 (installed: 0.9.0)"));
    assert(analyze_mod_draft_issue(mods, 3, enabled, 1, detail, sizeof(detail)) == 2u);
    assert(cstr_contains_ci(detail, "c >= 0.10.0 (installed: 0.9.0)"));

    uint8_t draft[3]{0, 1, 0};
    assert(!has_missing_installed_dependency(mods, 3, draft));
    assert(resolve_missing_dependencies(mods, 3, draft, detail, sizeof(detail)).status == FixDepsStatus::MissingUninstalled);
    assert(draft[0] == 0 && draft[1] == 1 && draft[2] == 0);
    assert(cstr_contains_ci(detail, "c >= 0.10.0 (installed: 0.9.0)"));

    assert(parse_version_test_mod("c", R"("version":null)", mods[2]));
    assert(mods[2].package_version == 0);
    assert(!requires_satisfied_against(mods[1], mods, 3, enabled, detail, sizeof(detail)));
    assert(requires_satisfied_against(mods[0], mods, 3, enabled, detail, sizeof(detail)));
    assert(analyze_mod_draft_issue(mods, 3, enabled, 1, detail, sizeof(detail)) == 2u);
    assert(cstr_contains_ci(detail, "unknown version"));

    assert(parse_version_test_mod("c", R"("version":"0.10.0")", mods[2]));
    mods[2].enabled = true;
    assert(has_missing_installed_dependency(mods, 3, draft));
    assert(resolve_missing_dependencies(mods, 3, draft, detail, sizeof(detail)).status == FixDepsStatus::Resolved);
    assert(draft[2] == 1);
    assert(plan_plugin_load_order(mods, 3, "known", order, 3) == 3);
    assert(cstr_eq(mods[order[0]].id, "c") && cstr_eq(mods[order[1]].id, "b") && cstr_eq(mods[order[2]].id, "a"));

    const uint8_t initialized[3]{0, 0, 0};
    assert(!requires_satisfied_against(mods[1], mods, 3, initialized, detail, sizeof(detail)));
    assert(cstr_eq(detail, "c"));
    mods[2].package_version = parse_mod_package_version("0.10.1");
    assert(requires_satisfied_against(mods[1], mods, 3, enabled, detail, sizeof(detail)));
    std::printf("[PASS] test_versioned_dependency_planning_and_choices\n");
}

static void test_declared_service_manifest() {
    DiscoveredPlugin mod{};
    assert(parse_version_test_mod("vehicle", R"(
        "requires":["co\u0072e","overlay"],
        "provides\u005fservices":{"dt.a_1-z":4294967295},
        "requires_services":{"co\u0072e":{"dt.api\u002dv1":2},"overlay":{"dt.overlay":1}}
    )", mod));
    assert(mod.provided_service_count == 1 && provided_service_version(&mod, "dt.a_1-z") == UINT32_MAX);
    assert(mod.required_service_count == 2);
    assert(cstr_eq(mod.required_services[0].provider, "core"));
    assert(cstr_eq(mod.required_services[0].name, "dt.api-v1") && mod.required_services[0].minimum == 2);
    assert(parse_version_test_mod("vehicle", R"("provides_services":{},"requires_services":{})", mod));
    assert(mod.provided_service_count == 0 && mod.required_service_count == 0);

    const char* invalid_fields[] = {
        R"("provides_services":null)",
        R"("provides_services":[],"requires_services":{})",
        R"("provides_services":{"dt.api":0})",
        R"("provides_services":{"dt.api":-1})",
        R"("provides_services":{"dt.api":01})",
        R"("provides_services":{"dt.api":4294967296})",
        R"("provides_services":{"dt.api":1.0})",
        R"("provides_services":{"dt.api":1e0})",
        R"("provides_services":{"dt.api":"1"})",
        R"("provides_services":{"dt.api":true})",
        R"("provides_services":{"Dt.api":1})",
        R"("provides_services":{".api":1})",
        R"("provides_services":{"dt/api":1})",
        R"("provides_services":{"dt.api":1,"dt.a\u0070i":2})",
        R"("provides_services":{},"provides\u005fservices":{"dt.api":1})",
        R"("requires_services":null)",
        R"("requires":["core"],"requires_services":{"core":{}})",
        R"("requires":["core"],"requires_services":{"core":{"dt.x":0}})",
        R"("requires":["core"],"requires_services":{"core":{"dt.x":1,"dt.\u0078":2}})",
        R"("requires":["core"],"requires_services":{"core":{"dt.x":1},"co\u0072e":{"dt.y":1}})",
        R"("requires":["core","other"],"requires_services":{"core":{"dt.x":1},"other":{"dt.x":1}})",
        R"("requires":["vehicle"],"requires_services":{"vehicle":{"dt.self":1}})",
        R"("requires":["core"],"requires_services":{"other":{"dt.x":1}})",
        R"("requires":[["core"]],"provides_services":{})",
    };
    for (const char* fields : invalid_fields)
        assert(!parse_version_test_mod("vehicle", fields, mod));

    const std::string max_name(63, 'a');
    assert(parse_version_test_mod("vehicle", "\"provides_services\":{\"" + max_name + "\":1}", mod));
    assert(!parse_version_test_mod("vehicle", "\"provides_services\":{\"" + max_name + "a\":1}", mod));
    std::string services;
    for (size_t i = 0; i <= kMaxDeclaredServices; ++i) {
        if (i)
            services += ",";
        services += "\"dt.s" + std::to_string(i) + "\":1";
        if (i + 1 >= kMaxDeclaredServices) {
            const bool within_limit = i + 1 == kMaxDeclaredServices;
            assert(parse_version_test_mod("vehicle", "\"provides_services\":{" + services + "}", mod) == within_limit);
            assert(parse_version_test_mod(
                "vehicle", "\"requires\":[\"core\"],\"requires_services\":{\"core\":{" + services + "}}", mod
            ) == within_limit);
            assert(!parse_version_test_mod(
                "vehicle", "\"requires\":[\"core\",\"other\"],\"requires_services\":{\"core\":{" + services
                    + "},\"other\":{\"dt.more\":1}}", mod
            ));
        }
    }
    std::printf("[PASS] test_declared_service_manifest\n");
}

static void test_declared_service_planning_and_runtime() {
    DiscoveredPlugin mods[4]{};
    assert(parse_version_test_mod("a", R"(
        "requires":["b"],"requires_versions":{"b":"0.2.0"},"requires_services":{"b":{"dt.fleet":2}}
    )", mods[0]));
    assert(parse_version_test_mod("b", R"("version":"0.2.0","provides_services":{"dt.fleet":1})", mods[1]));
    assert(parse_version_test_mod("c", R"("version":"0.2.0")", mods[2]));
    assert(parse_version_test_mod("d", R"("requires":["a"])", mods[3]));
    for (auto& mod : mods)
        mod.enabled = true;

    size_t order[4]{};
    assert(plan_plugin_load_order(mods, 4, "known", order, 4) == 2u);
    assert(mods[0].skip_reason == SkipReason::MissingRequirement);
    assert(cstr_contains_ci(mods[0].skip_detail, "b >= 0.2.0 service dt.fleet >= 2 (advertised: 1)"));
    assert(mods[3].skip_reason == SkipReason::MissingRequirement && cstr_eq(mods[3].skip_detail, "a"));

    char detail[256]{};
    uint8_t draft[4]{1, 0, 0, 0};
    assert(!has_missing_installed_dependency(mods, 4, draft));
    assert(resolve_missing_dependencies(mods, 4, draft, detail, sizeof(detail)).status == FixDepsStatus::MissingUninstalled);
    assert(draft[0] == 1 && draft[1] == 0);
    assert(cstr_contains_ci(detail, "dt.fleet >= 2 (advertised: 1)"));

    assert(parse_version_test_mod("b", R"("version":"0.2.0")", mods[1]));
    uint8_t enabled[4]{1, 1, 1, 1};
    assert(analyze_mod_draft_issue(mods, 4, enabled, 0, detail, sizeof(detail)) == 2u);
    assert(cstr_contains_ci(detail, "dt.fleet >= 2 (not advertised)"));
    assert(parse_version_test_mod("b", R"("version":"0.2.0","provides_services":{"dt.fleet":2})", mods[1]));
    mods[1].enabled = true;
    assert(has_missing_installed_dependency(mods, 4, draft));
    assert(resolve_missing_dependencies(mods, 4, draft, detail, sizeof(detail)).status == FixDepsStatus::Resolved);
    assert(draft[1] == 1 && draft[2] == 0);
    assert(plan_plugin_load_order(mods, 4, "known", order, 4) == 4u);
    assert(cstr_eq(mods[order[0]].id, "b") && cstr_eq(mods[order[1]].id, "a"));

    ServiceRegistry registry{};
    int service_object = 0;
    const uint8_t initialized[4]{0, 1, 1, 0};
    assert(registry.register_service("dt.unrelated", 5, &service_object, 3u) == DT_MOD_OK);
    const size_t saved_count = registry.count;
    const uint64_t init_context = service_registration_context(24, 1);
    assert(service_registration_owner(init_context, 24) == 2u);
    assert(service_registration_owner(init_context, 25) == 0u);
    assert(service_registration_owner(0, 24) == 0u);
    const auto satisfies = [&](size_t committed) {
        return runtime_services_satisfied(mods[0], mods, 4, initialized, registry, committed, detail, sizeof(detail));
    };
    assert(!satisfies(saved_count));
    assert(cstr_eq(detail, "b service dt.fleet >= 2 (not registered)"));

    assert(registry.register_service("dt.fleet", 2, &service_object, service_registration_owner(init_context, 24)) == DT_MOD_OK);
    uint32_t queried_version = 99;
    assert(registry.query_service("dt.fleet", 2, &queried_version, saved_count) == nullptr && queried_version == 0);
    assert(registry.query_service("dt.fleet", 2, &queried_version) == &service_object && queried_version == 2);
    assert(registry.query_service("dt.unrelated", 5, nullptr, saved_count) == &service_object);
    assert(!satisfies(saved_count));
    assert(satisfies(registry.count));
    registry.rollback_to(saved_count);
    assert(registry.records[saved_count].owner_slot == 0u && !satisfies(registry.count));
    assert(registry.query_service("dt.unrelated", 5, nullptr) == &service_object);

    assert(registry.register_service("dt.fleet", 1, &service_object, 2u) == DT_MOD_OK);
    assert(!satisfies(registry.count));
    assert(cstr_eq(detail, "b service dt.fleet >= 2 (registered: 1 by b)"));
    registry.rollback_to(saved_count);
    assert(registry.register_service("dt.fleet", 3, &service_object, 3u) == DT_MOD_OK);
    assert(!satisfies(registry.count));
    assert(cstr_eq(detail, "b service dt.fleet >= 2 (registered: 3 by c)"));
    assert(registry.register_service("dt.fleet", 3, &service_object, 2u) == DT_MOD_ERR_CONFLICT);
    registry.rollback_to(saved_count);
    assert(registry.register_service("dt.fleet", 3, &service_object, 2u) == DT_MOD_OK);
    const uint8_t failed_provider[4]{0, 0, 1, 0};
    assert(!runtime_services_satisfied(
        mods[0], mods, 4, failed_provider, registry, registry.count, detail, sizeof(detail)
    ));
    assert(cstr_contains_ci(detail, "provider failed to initialize"));
    assert(satisfies(registry.count));
    assert(runtime_services_satisfied(mods[2], mods, 4, failed_provider, registry, saved_count, detail, sizeof(detail)));
    std::printf("[PASS] test_declared_service_planning_and_runtime\n");
}

static void test_toml_and_int_overflow_safety() {
    DiscoveredPlugin mods[2]{};
    cstr_copy(mods[0].id, sizeof(mods[0].id), "alpha");
    mods[0].priority = 60;
    mods[0].enabled = true;
    cstr_copy(mods[1].id, sizeof(mods[1].id), "beta");
    mods[1].priority = 20;
    mods[1].enabled = true;

    const char* toml =
        "[enabled]\n"
        "\"alpha\" = false # comment\n"
        "\"beta\" = true\n"
        "[priority]\n"
        "\"alpha\" = 99999999999999\n" // overflow must be ignored safely
        "\"beta\" = -15\n";
    parse_dt_mods_toml(toml, mods, 2);
    assert(!mods[0].enabled);
    assert(mods[0].priority == 60); // preserved on overflow
    assert(mods[1].enabled);
    assert(mods[1].priority == -15);
    std::printf("[PASS] test_toml_and_int_overflow_safety\n");
}

static DiscoveredPlugin make_plugin(const char* id, int32_t prio, const char* reqs = "", const char* confs = "", const char* sha = "sha1") {
    DiscoveredPlugin p{};
    cstr_copy(p.id, sizeof(p.id), id);
    cstr_copy(p.name, sizeof(p.name), id);
    cstr_copy(p.dll_rel, sizeof(p.dll_rel), "p.dll");
    cstr_copy(p.req_sha, sizeof(p.req_sha), sha);
    cstr_copy(p.requires_list, sizeof(p.requires_list), reqs);
    cstr_copy(p.conflicts, sizeof(p.conflicts), confs);
    p.priority = prio;
    p.enabled = true;
    return p;
}

static void test_conflicts_toposort_and_cycles() {
    // Case 1: Higher-priority mod `app` requires lower-priority `base` -> `base` MUST load before `app`.
    // Also `dlss` (prio 50) conflicts with `fsr` (prio 50) -> lexicographically earlier `dlss` wins,
    // `fsr` is skipped (Conflict), and `fsr_addon` requiring `fsr` is transitively pruned (MissingRequirement).
    DiscoveredPlugin mods[5] = {
        make_plugin("app", 90, "\"base\"", ""),
        make_plugin("base", 10, "", ""),
        make_plugin("fsr", 50, "", "\"dlss\""),
        make_plugin("dlss", 50, "", "\"fsr\""),
        make_plugin("fsr-addon", 80, "\"fsr\"", ""),
    };
    size_t order[kMaxMods]{};
    const size_t n = plan_plugin_load_order(mods, 5, "sha1", order, kMaxMods);
    assert(n == 3);
    // Find positions of base and app in planned load order.
    size_t pos_base = 99, pos_app = 99, pos_dlss = 99;
    for (size_t k = 0; k < n; ++k) {
        const char* id = mods[order[k]].id;
        if (cstr_eq(id, "base")) pos_base = k;
        if (cstr_eq(id, "app")) pos_app = k;
        if (cstr_eq(id, "dlss")) pos_dlss = k;
        assert(!cstr_eq(id, "fsr"));
        assert(!cstr_eq(id, "fsr-addon"));
    }
    assert(pos_base < pos_app);
    assert(pos_dlss < 3);

    for (size_t i = 0; i < 5; ++i) {
        if (cstr_eq(mods[i].id, "fsr")) {
            assert(mods[i].skip_reason == SkipReason::Conflict);
            assert(cstr_eq(mods[i].skip_detail, "dlss"));
            assert(mods[i].enabled); // configured choice preserved
        }
        if (cstr_eq(mods[i].id, "fsr-addon")) {
            assert(mods[i].skip_reason == SkipReason::MissingRequirement);
            assert(cstr_eq(mods[i].skip_detail, "fsr"));
        }
    }

    // Case 2: Mutual requires cycle must be rejected cleanly.
    DiscoveredPlugin cyc[3] = {
        make_plugin("a", 60, "\"b\"", ""),
        make_plugin("b", 50, "\"a\"", ""),
        make_plugin("ok", 40, "", ""),
    };
    const size_t cn = plan_plugin_load_order(cyc, 3, "sha1", order, kMaxMods);
    assert(cn == 1);
    assert(cstr_eq(cyc[order[0]].id, "ok"));
    for (size_t i = 0; i < 3; ++i) {
        if (cstr_eq(cyc[i].id, "a") || cstr_eq(cyc[i].id, "b"))
            assert(cyc[i].skip_reason == SkipReason::Cycle);
    }

    std::printf("[PASS] test_conflicts_toposort_and_cycles\n");
}

static void test_integrated_tow_conflict_and_fallback() {
    DiscoveredPlugin mods[3] = {
        make_plugin("tow-optimization", 30),
        make_plugin("multiplayer-optimizations", 55, "\"core-optimizations\""),
        make_plugin("core-optimizations", 65, "", "\"tow-optimization\""),
    };
    size_t order[3]{};
    assert(plan_plugin_load_order(mods, 3, "sha1", order, 3) == 2u);
    assert(cstr_eq(mods[order[0]].id, "core-optimizations"));
    assert(cstr_eq(mods[order[1]].id, "multiplayer-optimizations"));
    assert(mods[2].skip_reason == SkipReason::Conflict);
    assert(cstr_eq(mods[2].skip_detail, "core-optimizations"));

    cstr_copy(mods[0].req_sha, sizeof(mods[0].req_sha), "other");
    assert(plan_plugin_load_order(mods, 3, "sha1", order, 3) == 1u);
    assert(cstr_eq(mods[order[0]].id, "tow-optimization"));
    assert(mods[1].skip_reason == SkipReason::MissingRequirement);
    std::printf("[PASS] test_integrated_tow_conflict_and_fallback\n");
}

static void test_distinct_choice_validation_codes() {
    DiscoveredPlugin mods[3] = {
        make_plugin("core", 60, "", ""),
        make_plugin("mp", 55, "\"core\"", ""),
        make_plugin("fsr", 50, "", "\"core\""),
    };
    uint8_t sel_missing_req[3] = {0, 1, 0};
    char detail[64]{};
    assert(validate_mod_choices(mods, 3, sel_missing_req, detail, sizeof(detail)) == DT_MOD_ERR_MISSING_REQUIREMENT);
    assert(cstr_eq(detail, "core"));

    uint8_t sel_conflict[3] = {1, 0, 1};
    assert(validate_mod_choices(mods, 3, sel_conflict, detail, sizeof(detail)) == DT_MOD_ERR_CONFLICT);

    uint8_t sel_ok[3] = {1, 1, 0};
    assert(validate_mod_choices(mods, 3, sel_ok, detail, sizeof(detail)) == DT_MOD_OK);
    std::printf("[PASS] test_distinct_choice_validation_codes\n");
}

static void test_hook_overlap_and_transaction_rollback() {
    CallHookRecord calls[4] = {{0x1000u, 0x2000u, 0xE8u, reinterpret_cast<void*>(0x1111)}};
    SdlHookRecord sdls[4] = {{0x3000u, 0x9000u, reinterpret_cast<void*>(0x2222)}};
    JumpHookRecord jumps[4] = {{0x5000u, 12u}};

    // Exact chainable call site allowed when allow_call_rva == 0x1000.
    assert(!has_hook_overlap(0x1000u, 5u, calls, 1, sdls, 1, jumps, 1, 0x1000u));
    // Partial overlap into call site [0x1000..0x1005) rejected.
    assert(has_hook_overlap(0x1002u, 5u, calls, 1, sdls, 1, jumps, 1));
    // Overlap inside jump hook NOP tail [0x5000..0x500C) rejected!
    assert(has_hook_overlap(0x5006u, 5u, calls, 1, sdls, 1, jumps, 1));
    // Adjacent non-overlapping range [0x500C..0x5011) allowed.
    assert(!has_hook_overlap(0x500Cu, 5u, calls, 1, sdls, 1, jumps, 1));
    // Integer wrap-around check.
    assert(!rva_range_valid(0xFFFFFFFEu, 5u, 0x2000000u));
    assert(rva_range_valid(0x1000u, 5u, 0x2000000u));

    // Transactional rollback test on a mock code buffer.
    uint8_t code[32];
    for (uint8_t i = 0; i < 32; ++i) code[i] = static_cast<uint8_t>(0xA0u + i);
    uint8_t snapshot[32];
    std::memcpy(snapshot, code, 32);

    HookTransaction tx{};
    tx.begin(1, 1, 1, 0, 2, 64, true, reinterpret_cast<void*>(0x9999));
    // Simulate 2 writes + 1 chain update during failed plugin init.
    tx.record_write(code + 4, code + 4, 5);
    std::memset(code + 4, 0xE9, 5);
    tx.record_write(code + 4, code + 4, 5); // second write to same site
    std::memset(code + 4, 0xCC, 5);
    tx.record_chain(1u, 0, calls[0].current_target);
    calls[0].current_target = reinterpret_cast<void*>(0xDEAD);

    // Reverse unwind must restore exact snapshot and prior chain target.
    for (size_t i = tx.write_count; i > 0; --i) {
        const auto& w = tx.writes[i - 1];
        std::memcpy(w.dst, w.orig_bytes, w.len);
    }
    for (size_t i = tx.chain_count; i > 0; --i) {
        if (tx.chains[i - 1].kind == 1u)
            calls[tx.chains[i - 1].index].current_target = tx.chains[i - 1].prev_target;
    }
    assert(std::memcmp(code, snapshot, 32) == 0);
    assert(calls[0].current_target == reinterpret_cast<void*>(0x1111));
    std::printf("[PASS] test_hook_overlap_and_transaction_rollback\n");
}

static void test_service_registry_and_rollback() {
    ServiceRegistry reg{};
    int svc_a = 10;
    int svc_b = 20;
    int svc_c = 30;

    // Invalid args rejected
    assert(reg.register_service(nullptr, 1u, &svc_a) == DT_MOD_ERR_INVALID_ARG);
    assert(reg.register_service("", 1u, &svc_a) == DT_MOD_ERR_INVALID_ARG);
    assert(reg.register_service("dt.audio", 0u, &svc_a) == DT_MOD_ERR_INVALID_ARG);
    assert(reg.register_service("dt.audio", 1u, nullptr) == DT_MOD_ERR_INVALID_ARG);

    // Register & query versioned services
    assert(reg.register_service("dt.engine_sounds", 2u, &svc_a) == DT_MOD_OK);
    assert(reg.register_service("dt.engine_sounds", 3u, &svc_b) == DT_MOD_ERR_CONFLICT);
    uint32_t got_ver = 0u;
    assert(reg.query_service("dt.engine_sounds", 1u, &got_ver) == &svc_a && got_ver == 2u);
    assert(reg.query_service("dt.engine_sounds", 3u, &got_ver) == nullptr && got_ver == 0u);
    assert(reg.query_service("dt.missing", 1u, &got_ver) == nullptr);

    // Transactional rollback on failed plugin init leaves zero leaked services
    HookTransaction tx{};
    tx.begin(0, 0, 0, 0, 0, 0, false, nullptr, 0, false, reg.count);
    assert(reg.register_service("dt.vehicle_framework", 1u, &svc_b) == DT_MOD_OK);
    assert(reg.register_service("dt.temp_helper", 1u, &svc_c) == DT_MOD_OK);
    assert(reg.count == 3u);
    reg.rollback_to(tx.saved_service_count);
    assert(reg.count == 1u);
    assert(reg.query_service("dt.vehicle_framework", 1u, nullptr) == nullptr);
    assert(reg.query_service("dt.temp_helper", 1u, nullptr) == nullptr);
    assert(reg.query_service("dt.engine_sounds", 1u, nullptr) == &svc_a);
    // Re-registering after rollback succeeds cleanly
    assert(reg.register_service("dt.vehicle_framework", 1u, &svc_b) == DT_MOD_OK);
    assert(reg.query_service("dt.vehicle_framework", 1u, &got_ver) == &svc_b && got_ver == 1u);

    // PostInitRegistry rollback & invocation order
    PostInitRegistry post{};
    int calls = 0;
    auto cb = [](void* u) { *static_cast<int*>(u) += 1; };
    assert(post.register_callback(nullptr, &calls) == DT_MOD_ERR_INVALID_ARG);
    assert(post.register_callback(cb, &calls) == DT_MOD_OK);
    HookTransaction ptx{};
    ptx.begin(0, 0, 0, 0, 0, 0, false, nullptr, 0, false, reg.count, post.count);
    assert(post.register_callback(cb, &calls) == DT_MOD_OK);
    assert(post.count == 2u);
    post.rollback_to(ptx.saved_post_init_count);
    assert(post.count == 1u);
    for (size_t i = 0; i < post.count; ++i)
        post.records[i].fn(post.records[i].user_data);
    assert(calls == 1);
    std::printf("[PASS] test_service_registry_and_rollback\n");
}

static void test_soft_recommended_ordering() {
    DiscoveredPlugin mods[3]{};
    // Consumer has HIGHER priority (90) than provider (10), but lists provider in "recommended"
    assert(parse_plugin_manifest(
        R"({"name":"VF","recommended":["engine-sounds","missing-opt"],"plugin":{"dll":"vf.dll","priority":90}})",
        "vehicle-framework", mods[0]));
    assert(parse_plugin_manifest(
        R"({"name":"ES","plugin":{"dll":"es.dll","priority":10}})",
        "engine-sounds", mods[1]));
    // Mutual soft-recommended cycle between two mods must NOT deadlock or drop either mod
    assert(parse_plugin_manifest(
        R"({"name":"CycleA","recommended":["vehicle-framework"],"plugin":{"dll":"a.dll","priority":95}})",
        "cycle-a", mods[2]));
    size_t order[3]{};
    const size_t n = plan_plugin_load_order(mods, 3, "deadbeef", order, 3);
    assert(n == 3u);
    // engine-sounds MUST load before vehicle-framework despite lower priority!
    size_t pos_es = 99, pos_vf = 99;
    for (size_t i = 0; i < n; ++i) {
        if (cstr_eq(mods[order[i]].id, "engine-sounds")) pos_es = i;
        if (cstr_eq(mods[order[i]].id, "vehicle-framework")) pos_vf = i;
    }
    assert(pos_es < pos_vf);

    // Self-edge + soft-edge to a hard-cycle member + merged recommended+after must NOT demote priority!
    DiscoveredPlugin m2[5]{};
    assert(parse_plugin_manifest(
        R"({"name":"High","recommended":["high","cyc1"],"after":["base"],"plugin":{"dll":"h.dll","priority":90}})",
        "high", m2[0]));
    assert(parse_plugin_manifest(
        R"({"name":"Low","plugin":{"dll":"l.dll","priority":10}})",
        "low", m2[1]));
    assert(parse_plugin_manifest(
        R"({"name":"Base","plugin":{"dll":"b.dll","priority":95}})",
        "base", m2[2]));
    assert(parse_plugin_manifest(
        R"({"name":"Cyc1","requires":["cyc2"],"plugin":{"dll":"c1.dll","priority":50}})",
        "cyc1", m2[3]));
    assert(parse_plugin_manifest(
        R"({"name":"Cyc2","requires":["cyc1"],"plugin":{"dll":"c2.dll","priority":50}})",
        "cyc2", m2[4]));
    size_t ord2[5]{};
    const size_t n2 = plan_plugin_load_order(m2, 5, "deadbeef", ord2, 5);
    assert(n2 == 3u);
    // "base" (prio 95, from merged "after") loads first, then "high" (prio 90) loads BEFORE "low" (prio 10)
    // despite self-edge "high" and soft-edge to hard-cycle member "cyc1"!
    size_t p_base = 99, p_high = 99, p_low = 99;
    for (size_t i = 0; i < n2; ++i) {
        if (cstr_eq(m2[ord2[i]].id, "base")) p_base = i;
        if (cstr_eq(m2[ord2[i]].id, "high")) p_high = i;
        if (cstr_eq(m2[ord2[i]].id, "low")) p_low = i;
    }
    assert(p_base < p_high);
    assert(p_high < p_low);
    // Verify merged "after" also pulls a lower-priority provider ahead of its higher-priority consumer
    DiscoveredPlugin m3[2]{};
    assert(parse_plugin_manifest(
        R"({"name":"Consumer","recommended":["nonexistent"],"after":["provider"],"plugin":{"dll":"c.dll","priority":80}})",
        "consumer", m3[0]));
    assert(parse_plugin_manifest(
        R"({"name":"Provider","plugin":{"dll":"p.dll","priority":5}})",
        "provider", m3[1]));
    size_t ord3[2]{};
    assert(plan_plugin_load_order(m3, 2, "deadbeef", ord3, 2) == 2u);
    assert(cstr_eq(m3[ord3[0]].id, "provider"));
    assert(cstr_eq(m3[ord3[1]].id, "consumer"));
    std::printf("[PASS] test_soft_recommended_ordering\n");
}

static void test_chainload_toml_parsing_and_safety() {
    DiscoveredPlugin mods[1]{};
    cstr_copy(mods[0].id, sizeof(mods[0].id), "alpha");
    mods[0].enabled = true;
    mods[0].priority = 50;

    ChainloadList chain{};
    const char* toml =
        "[enabled]\n"
        "\"alpha\" = true\n"
        "[chainload]\n"
        "\"dt_chainload_version.dll\" = true\n"
        "\"trainer_hook.DLL\" = true # case-insensitive ext\n"
        "\"version.dll\" = true # self-chain must be rejected\n"
        "\"VERSION.DLL\" = true\n"
        "\"../escape.dll\" = true # traversal rejected\n"
        "\"sub/dir.dll\" = true # subdir rejected\n"
        "\"not_a_dll.exe\" = true # non-dll rejected\n"
        "\"dt_chainload_version.dll\" = true # dedup\n"
        "\"trainer_hook.dll\" = false # disabled later\n"
        "\"extra_proxy.dll\" = true\n";
    parse_dt_mods_toml(toml, mods, 1, &chain);
    assert(chain.count == 2u);
    assert(cstr_eq(chain.names[0], "dt_chainload_version.dll"));
    assert(cstr_eq(chain.names[1], "extra_proxy.dll"));

    // Reject too-short ".dll", hidden leading dot, and oversized names
    assert(!is_safe_chainload_dll(".dll"));
    assert(!is_safe_chainload_dll(".hidden.dll"));
    char too_long[kMaxChainloadName + 16];
    std::memset(too_long, 'a', sizeof(too_long) - 5);
    std::memcpy(too_long + sizeof(too_long) - 5, ".dll", 5);
    assert(!is_safe_chainload_dll(too_long));
    assert(is_safe_chainload_dll("a.dll"));

    // Capacity bound (kMaxChainloads = 16)
    for (int i = 0; i < 24; ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "dll_%d.dll", i);
        chain.add(buf);
    }
    assert(chain.count == kMaxChainloads);
    std::printf("[PASS] test_chainload_toml_parsing_and_safety\n");
}

static void test_dual_root_discovery_and_paths() {
    static DiscoveredPlugin mods[kMaxMods]{};
    std::memset(mods, 0, sizeof(mods));
    size_t count = 0;

    // 1. Scan dt_mods/ first: asset-overlay (prio 90) and dlss (prio 50)
    DiscoveredPlugin dt_overlay{};
    assert(parse_plugin_manifest(
        R"json({"name":"Asset Overlay (dt_mods)","allow_unknown_build":true,"plugin":{"dll":"asset_overlay.dll","priority":90}})json",
        "asset-overlay", dt_overlay, PluginRoot::DtMods));
    assert(dt_overlay.root == PluginRoot::DtMods);
    assert(add_discovered_plugin(mods, count, dt_overlay) == PluginAddResult::Added);

    DiscoveredPlugin dt_dlss{};
    assert(parse_plugin_manifest(
        R"json({"name":"DLSS (dt_mods)","plugin":{"dll":"dlss.dll","priority":50}})json",
        "dlss", dt_dlss, PluginRoot::DtMods));
    assert(add_discovered_plugin(mods, count, dt_dlss) == PluginAddResult::Added);

    // 2. Scan legacy mods/ second: duplicate id (exact and case-variant) MUST lose to dt_mods/
    DiscoveredPlugin legacy_overlay{};
    assert(parse_plugin_manifest(
        R"json({"name":"Asset Overlay (legacy)","plugin":{"dll":"old_overlay.dll","priority":10}})json",
        "asset-overlay", legacy_overlay, PluginRoot::Mods));
    assert(legacy_overlay.root == PluginRoot::Mods);
    assert(add_discovered_plugin(mods, count, legacy_overlay) == PluginAddResult::SkippedDuplicate);

    DiscoveredPlugin legacy_dlss_case{};
    assert(parse_plugin_manifest(
        R"json({"name":"DLSS (legacy upper)","plugin":{"dll":"old_dlss.dll","priority":10}})json",
        "DLSS", legacy_dlss_case, PluginRoot::Mods));
    assert(add_discovered_plugin(mods, count, legacy_dlss_case) == PluginAddResult::SkippedDuplicate);

    // 3. Unique manual-install plugin in mods/ MUST still load cleanly
    DiscoveredPlugin legacy_manual{};
    assert(parse_plugin_manifest(
        R"({"name":"Manual Outlines","plugin":{"dll":"outlines.dll","priority":70}})",
        "outlines", legacy_manual, PluginRoot::Mods));
    assert(add_discovered_plugin(mods, count, legacy_manual) == PluginAddResult::Added);
    assert(count == 3u);

    // 4. Reverse-order addition: if mods/ was added first, dt_mods/ still replaces it (even at capacity)
    DiscoveredPlugin small_buf[2]{};
    size_t small_n = 0;
    DiscoveredPlugin m_first{};
    assert(parse_plugin_manifest(R"({"name":"Old","plugin":{"dll":"old.dll","priority":10}})", "foo", m_first, PluginRoot::Mods));
    DiscoveredPlugin m_other{};
    assert(parse_plugin_manifest(R"({"name":"Bar","plugin":{"dll":"bar.dll","priority":20}})", "bar", m_other, PluginRoot::Mods));
    DiscoveredPlugin m_dt{};
    assert(parse_plugin_manifest(R"({"name":"New","plugin":{"dll":"new.dll","priority":80}})", "foo", m_dt, PluginRoot::DtMods));
    DiscoveredPlugin m_third{};
    assert(parse_plugin_manifest(R"({"name":"Baz","plugin":{"dll":"baz.dll","priority":30}})", "baz", m_third, PluginRoot::DtMods));
    assert(add_discovered_plugin(small_buf, small_n, m_first, 2u) == PluginAddResult::Added);
    assert(add_discovered_plugin(small_buf, small_n, m_other, 2u) == PluginAddResult::Added);
    assert(add_discovered_plugin(small_buf, small_n, m_dt, 2u) == PluginAddResult::ReplacedByHigherPrecedence);
    assert(small_n == 2u && small_buf[0].root == PluginRoot::DtMods && cstr_eq(small_buf[0].dll_rel, "new.dll"));
    assert(add_discovered_plugin(small_buf, small_n, m_third, 2u) == PluginAddResult::CapacityReached);

    // 5. After priority sorting in plan_plugin_load_order, each plugin retains its exact root & resolved paths
    size_t order[kMaxMods]{};
    const size_t planned = plan_plugin_load_order(mods, count, kStockBuild27184849Sha, order, kMaxMods);
    assert(planned == 3u);
    assert(cstr_eq(mods[order[0]].id, "asset-overlay") && mods[order[0]].root == PluginRoot::DtMods);
    assert(cstr_eq(mods[order[1]].id, "outlines") && mods[order[1]].root == PluginRoot::Mods);
    assert(cstr_eq(mods[order[2]].id, "dlss") && mods[order[2]].root == PluginRoot::DtMods);

    char mod_dir[kMaxPath]{};
    char dll_path[kMaxPath]{};
    assert(format_plugin_mod_dir("C:\\Games\\Dirt Town", mods[order[0]], mod_dir, sizeof(mod_dir)));
    assert(cstr_eq(mod_dir, "C:\\Games\\Dirt Town\\dt_mods\\asset-overlay"));
    assert(format_plugin_dll_path(mod_dir, mods[order[0]], dll_path, sizeof(dll_path)));
    assert(cstr_eq(dll_path, "C:\\Games\\Dirt Town\\dt_mods\\asset-overlay\\asset_overlay.dll"));

    assert(format_plugin_mod_dir("C:\\Games\\Dirt Town", mods[order[1]], mod_dir, sizeof(mod_dir)));
    assert(cstr_eq(mod_dir, "C:\\Games\\Dirt Town\\mods\\outlines"));
    assert(format_plugin_dll_path(mod_dir, mods[order[1]], dll_path, sizeof(dll_path)));
    assert(cstr_eq(dll_path, "C:\\Games\\Dirt Town\\mods\\outlines\\outlines.dll"));

    // Buffer overflow fail-closed check
    char tiny[12]{};
    assert(!format_plugin_mod_dir("C:\\Games\\Dirt Town", mods[order[0]], tiny, sizeof(tiny)));
    assert(!format_plugin_dll_path(mod_dir, mods[order[0]], tiny, sizeof(tiny)));

    std::printf("[PASS] test_dual_root_discovery_and_paths\n");
}

static void test_avatar_crash_filter() {
    assert(uses_expanded_avatar(kStockBuild27700264Sha));
    assert(uses_expanded_avatar(kStockBuild27634278Sha));
    assert(uses_expanded_avatar(kStockBuild27601761Sha));
    assert(uses_expanded_avatar(kStockBuild27535554Sha));
    assert(uses_expanded_avatar(kStockBuild27489676Sha));
    assert(uses_expanded_avatar(kStockBuild27427751Sha));
    assert(uses_expanded_avatar(kStockBuild27397682Sha));
    assert(uses_expanded_avatar(kStockBuild27366926Sha));
    assert(uses_expanded_avatar(kStockBuild27314317Sha));
    assert(uses_expanded_avatar(kStockBuild27290801Sha));
    assert(uses_expanded_avatar(kStockBuild27267753Sha));
    assert(!uses_expanded_avatar(kStockBuild27184849Sha));
    assert(!uses_expanded_avatar(kStockBuild27140130Sha));
    assert(!uses_expanded_avatar(nullptr));
    assert(!avatar_crash_digest(0));
    for (const auto& dll : kAvatarCrashDlls) {
        assert(cstr_eq(avatar_crash_digest(dll.size), dll.sha256));
        assert(!avatar_crash_digest(dll.size + 1));
    }
}

static void test_unknown_build_survival() {
    // Known build IDs retain their own profiles across Staging updates.
    assert(cstr_eq(resolve_known_build_id(kStockBuild27700264Sha), "27700264"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27634278Sha), "27634278"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27601761Sha), "27601761"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27535554Sha), "27535554"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27489676Sha), "27489676"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27427751Sha), "27427751"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27397682Sha), "27397682"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27366926Sha), "27366926"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27314317Sha), "27314317"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27290801Sha), "27290801"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27267753Sha), "27267753"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27184849Sha), "27184849"));
    assert(cstr_eq(resolve_known_build_id(kStockBuild27140130Sha), "27140130"));
    assert(is_known_build_id("27700264"));
    assert(is_known_build_id("27634278"));
    assert(is_known_build_id("27601761"));
    assert(is_known_build_id("27535554"));
    assert(is_known_build_id("27489676"));
    assert(is_known_build_id("27427751"));
    assert(is_known_build_id("27397682"));
    assert(is_known_build_id("27366926"));
    assert(is_known_build_id("27314317"));
    assert(is_known_build_id("27290801"));
    assert(is_known_build_id("27267753"));
    assert(is_known_build_id("27184849"));
    assert(is_known_build_id("27140130"));
    assert(!is_known_build_id("unknown"));
    assert(!is_known_build_id(nullptr));
    assert(cstr_eq(title_mods_button_label("27700264"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27634278"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27601761"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27535554"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27489676"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27427751"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27397682"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27366926"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27314317"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27290801"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27267753"), "UNIVERSAL MODS"));
    assert(cstr_eq(title_mods_button_label("27184849"), "MODS"));
    assert(cstr_eq(title_mods_button_label("27140130"), "MODS"));
    {
        bool use_rbx = false;
        const uint8_t rsi_mov[3] = {0x89u, 0x46u, 0x2Cu};
        const uint8_t rbx_mov[3] = {0x89u, 0x43u, 0x2Cu};
        const uint8_t rdi_mov[3] = {0x89u, 0x47u, 0x2Cu};
        const uint8_t bad_op[3] = {0x90u, 0x43u, 0x2Cu};
        assert(detect_graphics_settings_reg(rsi_mov, use_rbx) && !use_rbx);
        assert(detect_graphics_settings_reg(rbx_mov, use_rbx) && use_rbx);
        assert(!detect_graphics_settings_reg(rdi_mov, use_rbx));
        assert(!detect_graphics_settings_reg(bad_op, use_rbx));
    }
    constexpr char kFutureUnknownSha[] = "6567e33bb70c0000000000000000000000000000000000000000000000000000";
    assert(cstr_eq(resolve_known_build_id(kFutureUnknownSha), "unknown"));
    assert(cstr_eq(resolve_known_build_id(""), "unknown"));
    assert(cstr_eq(resolve_known_build_id(nullptr), "unknown"));

    DiscoveredPlugin mods[5]{};
    // Pinned plugin (allow_unknown_build = false): must skip cleanly with UnsupportedBuild
    assert(parse_plugin_manifest(
        R"({"name":"Pinned","steam_build_id":"27184849","stock_exe_sha256":"7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140","allow_unknown_build":false,"plugin":{"dll":"pinned.dll","priority":95}})",
        "pinned", mods[0], PluginRoot::DtMods));
    // Build-tolerant overlay plugin (has pinned hashes + allow_unknown_build = true): must survive!
    assert(parse_plugin_manifest(
        R"({"name":"Overlay","steam_build_id":"27184849","stock_exe_sha256":"7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140","supported_exe_sha256":["7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140","2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee"],"allow_unknown_build":true,"plugin":{"dll":"overlay.dll","priority":80}})",
        "asset-overlay", mods[1], PluginRoot::DtMods));
    // Dependent allow_unknown_build plugin requiring asset-overlay: must survive AFTER asset-overlay
    assert(parse_plugin_manifest(
        R"({"name":"Overlay Consumer","allow_unknown_build":true,"requires":["asset-overlay"],"conflicts":["pinned"],"plugin":{"dll":"consumer.dll","priority":90}})",
        "overlay-consumer", mods[2], PluginRoot::Mods));
    // allow_unknown_build plugin requiring skipped pinned plugin: must be pruned as MissingRequirement
    assert(parse_plugin_manifest(
        R"({"name":"Pinned Addon","allow_unknown_build":true,"requires":["pinned"],"plugin":{"dll":"addon.dll","priority":60}})",
        "pinned-addon", mods[3], PluginRoot::Mods));
    // Disabled allow_unknown_build plugin: stays skipped as Disabled
    assert(parse_plugin_manifest(
        R"({"name":"Disabled Opt","allow_unknown_build":true,"plugin":{"dll":"dis.dll","priority":40}})",
        "disabled-opt", mods[4], PluginRoot::Mods));

    ChainloadList chain{};
    const char* cfg =
        "[enabled]\n"
        "\"disabled-opt\" = false\n"
        "[chainload]\n"
        "\"dt_chainload_version.dll\" = true\n";
    parse_dt_mods_toml(cfg, mods, 5, &chain);
    assert(chain.count == 1u && cstr_eq(chain.names[0], "dt_chainload_version.dll"));

    size_t order[kMaxMods]{};
    const size_t planned = plan_plugin_load_order(mods, 5, kFutureUnknownSha, order, kMaxMods);
    assert(planned == 2u);
    // asset-overlay MUST load before overlay-consumer despite lower priority (80 < 90)
    assert(cstr_eq(mods[order[0]].id, "asset-overlay"));
    assert(cstr_eq(mods[order[1]].id, "overlay-consumer"));

    for (size_t i = 0; i < 5; ++i) {
        if (cstr_eq(mods[i].id, "pinned")) {
            assert(mods[i].skip_reason == SkipReason::UnsupportedBuild);
            assert(mods[i].enabled);
        } else if (cstr_eq(mods[i].id, "pinned-addon")) {
            assert(mods[i].skip_reason == SkipReason::MissingRequirement);
            assert(cstr_eq(mods[i].skip_detail, "pinned"));
        } else if (cstr_eq(mods[i].id, "disabled-opt")) {
            assert(mods[i].skip_reason == SkipReason::Disabled);
        } else {
            assert(mods[i].skip_reason == SkipReason::None);
        }
    }

    // Empty hash (if disk read failed) must ALSO load allow_unknown_build plugins and skip pinned ones
    const size_t planned_empty = plan_plugin_load_order(mods, 5, "", order, kMaxMods);
    assert(planned_empty == 2u);
    assert(cstr_eq(mods[order[0]].id, "asset-overlay"));
    assert(cstr_eq(mods[order[1]].id, "overlay-consumer"));

    // Post-init callback registered by surviving plugin executes cleanly
    PostInitRegistry post{};
    int post_fired = 0;
    assert(post.register_callback([](void* u) { *static_cast<int*>(u) += 1; }, &post_fired) == DT_MOD_OK);
    for (size_t i = 0; i < post.count; ++i)
        post.records[i].fn(post.records[i].user_data);
    assert(post_fired == 1);

    std::printf("[PASS] test_unknown_build_survival\n");
}

static void test_chainload_forwarding_resolution() {
    ChainloadList list{};
    assert(list.add("helper_no_api.dll"));
    assert(list.add("dt_chainload_version.dll"));
    assert(list.add("failed_sibling.dll"));

    int self_mod_tag = 0;
    int helper_mod_tag = 1;
    int third_party_mod_tag = 2;
    int self_fn_tag = 10;
    int api_fn_tag = 11;
    int notice_fn_tag = 12;
    int ver_fn_tag = 13;

    ChainloadState states[kMaxChainloads]{
        ChainloadState::Pending,
        ChainloadState::Pending,
        ChainloadState::Pending,
    };
    void* handles[kMaxChainloads]{};
    int fallback_calls = 0;

    auto resolve = [&](size_t ready_count, const char* sym, void* fallback_ret) -> void* {
        return resolve_chainload_symbol(
            list,
            ready_count,
            &self_mod_tag,
            sym,
            &self_fn_tag,
            [&](size_t i) { return states[i]; },
            [&](size_t i) { return handles[i]; },
            [&](const char* name) -> void* {
                ++fallback_calls;
                return cstr_eq(name, "dt_chainload_version.dll") ? fallback_ret : nullptr;
            },
            [&](void* mod, const char* s) -> void* {
                if (mod == &third_party_mod_tag) {
                    if (cstr_eq(s, "ModLoaderApi")) return &api_fn_tag;
                    if (cstr_eq(s, "ModLoaderNoticeBottom")) return &notice_fn_tag;
                    if (cstr_eq(s, "ModLoaderVersion")) return &ver_fn_tag;
                }
                if (mod == &helper_mod_tag && cstr_eq(s, "ModLoaderApi"))
                    return &self_fn_tag; // simulate accidental self-pointer -> must be rejected
                return nullptr;
            }
        );
    };

    // Before ready_count is published, returns nullptr without touching fallback
    assert(resolve(0u, "ModLoaderApi", &third_party_mod_tag) == nullptr);
    assert(fallback_calls == 0);

    // Race-free fallback during LoadLibraryExW: handle[1] still null & Pending -> fallback resolves it
    assert(resolve(3u, "ModLoaderApi", &third_party_mod_tag) == &api_fn_tag);
    assert(resolve(3u, "ModLoaderNoticeBottom", &third_party_mod_tag) == &notice_fn_tag);
    assert(resolve(3u, "ModLoaderVersion", &third_party_mod_tag) == &ver_fn_tag);
    assert(fallback_calls > 0);

    // Self-module returned by fallback must be ignored (no infinite recursion)
    assert(resolve(3u, "ModLoaderApi", &self_mod_tag) == nullptr);

    // Once loaded handles and failed state are recorded, zero fallback calls occur
    handles[0] = &helper_mod_tag;
    states[0] = ChainloadState::Loaded;
    handles[1] = &third_party_mod_tag;
    states[1] = ChainloadState::Loaded;
    handles[2] = nullptr;
    states[2] = ChainloadState::Failed;
    fallback_calls = 0;

    // helper_mod_tag's self_fn_tag is rejected, scan continues to index 1 and finds api_fn_tag
    assert(resolve(3u, "ModLoaderApi", &third_party_mod_tag) == &api_fn_tag);
    assert(resolve(3u, "ModLoaderNoticeBottom", &third_party_mod_tag) == &notice_fn_tag);
    assert(resolve(3u, "ModLoaderVersion", &third_party_mod_tag) == &ver_fn_tag);
    assert(resolve(3u, "NonExistentExport", &third_party_mod_tag) == nullptr);
    assert(fallback_calls == 0);

    std::printf("[PASS] test_chainload_forwarding_resolution\n");
}

static void test_mod_status_provider_checks_and_large_manifest() {
    static_assert(kMaxJsonBytes == 65536u, "kMaxJsonBytes must be 64 KiB for large asset manifests");

    const char* json = R"({
      "schema": 2,
      "id": "dlss",
      "name": "Dirt Town DLSS & DLAA",
      "steam_build_id": "27184849",
      "stock_exe_sha256": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
      "conflicts": ["fsr", "xess"],
      "requires": ["core-optimizations", "vehicle-framework"],
      "providers": [
        { "id": "opt", "filename": "optional_helper.dll", "required": false },
        { "id": "ngx", "filename": "nvngx_dlss.dll", "required": true },
        { "id": "implicit_req", "filename": "extra_runtime.dll" }
      ],
      "plugin": { "dll": "dlss.dll", "abi_version": 1, "priority": 50 }
    })";
    DiscoveredPlugin p{};
    assert(parse_plugin_manifest(json, "dlss", p));
    assert(cstr_eq(p.requires_csv, "core-optimizations,vehicle-framework"));
    assert(cstr_eq(p.conflicts_csv, "fsr,xess"));
    assert(cstr_eq(p.required_providers_csv, "nvngx_dlss.dll,extra_runtime.dll"));

    // Missing first required provider
    char missing[96]{};
    assert(find_missing_provider(p, [](const char*) { return false; }, missing, sizeof(missing)));
    assert(cstr_eq(missing, "nvngx_dlss.dll"));

    // First present, second missing
    assert(find_missing_provider(
        p,
        [](const char* f) { return cstr_eq(f, "nvngx_dlss.dll"); },
        missing, sizeof(missing)));
    assert(cstr_eq(missing, "extra_runtime.dll"));

    // Both required providers present (optional_helper.dll still absent -> allowed)
    assert(!find_missing_provider(
        p,
        [](const char* f) { return cstr_eq(f, "nvngx_dlss.dll") || cstr_eq(f, "extra_runtime.dll"); },
        missing, sizeof(missing)));
    assert(missing[0] == '\0');

    // Populate DtModStatus for MissingProvider
    p.skip_reason = SkipReason::MissingProvider;
    cstr_copy(p.skip_detail, sizeof(p.skip_detail), "nvngx_dlss.dll");
    p.runtime_active = false;
    DtModStatus st{};
    populate_mod_status(p, st);
    assert(cstr_eq(st.id, "dlss"));
    assert(cstr_eq(st.name, "Dirt Town DLSS & DLAA"));
    assert(st.enabled == 1u);
    assert(st.loaded == 0u);
    assert(st.skip_reason == DT_MOD_SKIP_MISSING_PROVIDER);
    assert(cstr_eq(st.detail, "nvngx_dlss.dll"));
    assert(cstr_eq(st.requires_csv, "core-optimizations,vehicle-framework"));
    assert(cstr_eq(st.conflicts_csv, "fsr,xess"));

    // Large >20 KiB asset manifest parses cleanly within kMaxJsonBytes = 65536
    static char big_json[kMaxJsonBytes];
    cstr_copy(big_json, sizeof(big_json),
              "{\"schema\":2,\"id\":\"engine-sounds\",\"name\":\"Engine Sounds\",\"assets\":[");
    for (int i = 0; i < 600; ++i) {
        if (i > 0)
            cstr_append(big_json, sizeof(big_json), ",");
        char item[64];
        std::snprintf(item, sizeof(item), "\"assets/audio/bank_%02d/sample_%03d.wav\"", i / 20, i);
        assert(cstr_append(big_json, sizeof(big_json), item));
    }
    assert(cstr_append(big_json, sizeof(big_json),
                       "],\"plugin\":{\"dll\":\"engine_sounds.dll\",\"abi_version\":1,\"priority\":45}}"));
    const size_t big_len = cstr_len(big_json);
    assert(big_len > 16384u && big_len < kMaxJsonBytes);
    DiscoveredPlugin big_mod{};
    assert(parse_plugin_manifest(big_json, "engine-sounds", big_mod));
    assert(cstr_eq(big_mod.dll_rel, "engine_sounds.dll"));
    assert(big_mod.priority == 45);

    std::printf("[PASS] test_mod_status_provider_checks_and_large_manifest\n");
}

static void test_validate_mod_choices_ex_and_patch_overlap() {
    DiscoveredPlugin mods[3]{};
    assert(parse_plugin_manifest(
        R"({"name":"Core Opt","plugin":{"dll":"core.dll","priority":60}})",
        "core", mods[0]));
    assert(parse_plugin_manifest(
        R"({"name":"Multiplayer Opt","requires":["core"],"plugin":{"dll":"mp.dll","priority":55}})",
        "mp", mods[1]));
    assert(parse_plugin_manifest(
        R"({"name":"AMD FSR","conflicts":["core"],"plugin":{"dll":"fsr.dll","priority":50}})",
        "fsr", mods[2]));

    char msg[256]{};
    uint8_t sel_conflict[3] = {1, 0, 1};
    assert(validate_mod_choices_ex(mods, 3, sel_conflict, msg, sizeof(msg)) == DT_MOD_ERR_CONFLICT);
    assert(std::strstr(msg, "AMD FSR") != nullptr);
    assert(std::strstr(msg, "Core Opt") != nullptr);
    assert(std::strstr(msg, "conflicts with") != nullptr);

    uint8_t sel_missing[3] = {0, 1, 0};
    assert(validate_mod_choices_ex(mods, 3, sel_missing, msg, sizeof(msg)) == DT_MOD_ERR_MISSING_REQUIREMENT);
    assert(std::strstr(msg, "Multiplayer Opt") != nullptr);
    assert(std::strstr(msg, "Core Opt") != nullptr);
    assert(std::strstr(msg, "requires") != nullptr);

    uint8_t sel_ok[3] = {1, 1, 0};
    assert(validate_mod_choices_ex(mods, 3, sel_ok, msg, sizeof(msg)) == DT_MOD_OK);
    assert(msg[0] == '\0');

    // PatchRecord cross-table overlap detection
    CallHookRecord calls[1] = {{0x1000u, 0x2000u, 0xE8u, reinterpret_cast<void*>(0x1111)}};
    SdlHookRecord sdls[1] = {{0x3000u, 0x9000u, reinterpret_cast<void*>(0x2222)}};
    JumpHookRecord jumps[1] = {{0x5000u, 12u}};
    PatchRecord patches[2] = {{0x7000u, 6u}, {0x8000u, 4u}};

    // Call/jump/SDL hook overlapping a byte patch MUST be rejected
    assert(has_hook_overlap(0x7002u, 5u, calls, 1, sdls, 1, jumps, 1, 0xFFFFFFFFu, 0xFFFFFFFFu, patches, 2, false));
    assert(has_hook_overlap(0x7000u, 6u, calls, 1, sdls, 1, jumps, 1, 0xFFFFFFFFu, 0xFFFFFFFFu, patches, 2, false));
    // Partial overlap of a patch with another patch MUST be rejected even with allow_exact_patch=true
    assert(has_hook_overlap(0x7003u, 6u, calls, 1, sdls, 1, jumps, 1, 0xFFFFFFFFu, 0xFFFFFFFFu, patches, 2, true));
    assert(has_hook_overlap(0x7000u, 4u, calls, 1, sdls, 1, jumps, 1, 0xFFFFFFFFu, 0xFFFFFFFFu, patches, 2, true));
    // Exact (rva, len) patch allowed ONLY when allow_exact_patch=true (for idempotency check)
    assert(!has_hook_overlap(0x7000u, 6u, calls, 1, sdls, 1, jumps, 1, 0xFFFFFFFFu, 0xFFFFFFFFu, patches, 2, true));
    // Adjacent non-overlapping patch [0x7006..0x700A) allowed
    assert(!has_hook_overlap(0x7006u, 4u, calls, 1, sdls, 1, jumps, 1, 0xFFFFFFFFu, 0xFFFFFFFFu, patches, 2, false));

    std::printf("[PASS] test_validate_mod_choices_ex_and_patch_overlap\n");
}

static bool __attribute__((ms_abi)) capture_staging_button(
    const char* label, uint32_t style, uint8_t active, float padding, const char* help, float extra_width
) {
    assert(cstr_eq(label, "Close"));
    assert(style == 3u);
    assert(active == 1u);
    assert(padding == 0.75f);
    assert(cstr_eq(help, "Close the menu"));
    assert(extra_width == 0.0f);
    return true;
}

static void test_paper_button_call_contract() {
    const DtPaperButton staging = DtPaperButton::resolve(reinterpret_cast<void*>(&capture_staging_button), true);
    assert(staging);
    assert(staging("Close", 3u, 1u, 0.75f, "Close the menu"));

    const DtPaperButton legacy{+[](const char* label, uint32_t, uint8_t, float, const char*)
        __attribute__((ms_abi)) { return cstr_eq(label, "Close"); }};
    assert(legacy);
    assert(legacy("Close", 0u, 1u, 0.75f, nullptr));
    assert(!DtPaperButton{});
    std::printf("[PASS] test_paper_button_call_contract\n");
}

static void test_mod_hover_keeps_pager_position() {
    using namespace dt_host_ui;
    static UiPoint cursor{};
    static UiPoint rows[2]{};
    static size_t checkbox_index;
    static float pager_y;
    UiFuncs ui{};
    ui.cursor = [] { return cursor; };
    ui.set_cursor = [](const UiPoint& p) { cursor = p; };
    ui.checkbox = [](const char*, bool*) {
        assert(checkbox_index < 2u);
        rows[checkbox_index++] = cursor;
        return false;
    };
    ui.dummy = [](const UiPoint& size) { cursor.y += size.y; };
    ui.add_rect_filled = [](void*, const UiPoint&, const UiPoint&, uint32_t, float, int) {};
    ui.add_rect = [](void*, const UiPoint&, const UiPoint&, uint32_t, float, float, int) {};
    ui.add_text = [](void*, const UiPoint& p, uint32_t, const char* text, const char*) {
        if (std::strncmp(text, "Page ", 5) == 0) pager_y = p.y;
    };
    ModsMenuState state{};
    DiscoveredPlugin mods[2]{};
    cstr_copy(mods[0].id, sizeof(mods[0].id), "short");
    cstr_copy(mods[1].id, sizeof(mods[1].id), "long");
    cstr_copy(mods[1].mp_note, sizeof(mods[1].mp_note),
        "Install this package on every peer to use the additional co-op features together.");
    cstr_copy(mods[1].requires_csv, sizeof(mods[1].requires_csv), "one-long-dependency,two");
    state.draft[1] = 1u;

    const auto draw_pager = [&](float hover_y) {
        cursor = {};
        checkbox_index = 0;
        pager_y = -1.0f;
        draw_mods_tab_content(state, ui, &state, 220.0f, 16.0f, 12.0f, hover_y, mods, 2);
        assert(checkbox_index == 2u);
        assert(pager_y > 0.0f);
        return pager_y;
    };
    draw_pager(-1.0f);
    const float short_y = draw_pager(rows[0].y);
    const float long_y = draw_pager(rows[1].y);
    assert(short_y == long_y);
    std::printf("[PASS] test_mod_hover_keeps_pager_position\n");
}

static void test_pause_panel_lifetime() {
    using namespace dt_host_ui;
    constexpr size_t gameplay = 1u, title = 3u;
    static PausePanelLifetime panel{};
    for (size_t next_site = 0; next_site < 4; ++next_site) {
        panel.footer_seen = true;
        panel.panel_opened();
        assert(!panel.begin_render(gameplay));
        panel.end_render();
        panel.footer_seen = true;
        assert(!panel.begin_render(gameplay));
        panel.end_render();
        // The stock game consumed a short Escape tap. No key edge reaches the host.
        assert(panel.begin_render(next_site));
        panel.end_render();
        assert(!panel.begin_render(next_site));
        panel.end_render();
    }

    // Title and gameplay API opens work without a Pause footer.
    for (size_t site : {title, gameplay}) {
        panel.panel_opened();
        assert(!panel.begin_render(site));
        panel.end_render();
        assert(!panel.begin_render(site));
        panel.end_render();
    }
    // A plugin may request Settings before the pause button row is drawn.
    panel.panel_opened();
    panel.footer_seen = true;
    assert(!panel.begin_render(gameplay));
    panel.end_render();
    assert(panel.begin_render(gameplay));
    panel.end_render();

    ModsMenuCallbacks callbacks{};
    callbacks.on_mods_open = [] { panel.panel_opened(); };
    ModsMenuState menu{};
    DiscoveredPlugin mod{};
    mod.enabled = true;
    init_mods_menu(menu, kVkF6, &mod, 1, nullptr, 0);
    panel.footer_seen = true;
    assert(!panel.begin_render(gameplay));
    open_mods_menu(menu, callbacks, &mod, 1, nullptr, 0);
    menu.draft[0] = 0u;
    panel.end_render();
    if (panel.begin_render(gameplay))
        close_mods_menu_discard(menu, &mod, 1, nullptr, 0);
    assert(!menu.open && menu.draft[0] == 1u && mod.enabled);
    panel.end_render();
    open_mods_menu(menu, callbacks, &mod, 1, nullptr, 0);
    assert(!panel.begin_render(gameplay) && menu.open);
    panel.end_render();
    std::printf("[PASS] test_pause_panel_lifetime\n");
}

static void test_mod_settings_pagination() {
    // 0 sections -> 0 pages
    const ModSettingsPagination empty = pack_mod_settings_pages(nullptr, 0, 30.0f);
    assert(empty.page_count == 0u);

    // 3 small sections fit on 1 page
    float small_h[3] = {5.0f, 5.0f, 5.0f};
    const ModSettingsPagination one = pack_mod_settings_pages(small_h, 3, 30.0f);
    assert(one.page_count == 1u);
    assert(one.pages[0].start == 0u && one.pages[0].end == 3u);

    // 10 sections (default 6.5u each with 0.45u gap inside 31.5u budget) -> 3 deterministic pages
    // 4 sections = 4*6.5 + 3*0.45 = 27.35 <= 31.5; 5 sections = 34.3 > 31.5 => [0,4), [4,8), [8,10)
    float unmeasured[10]{};
    const ModSettingsPagination ten = pack_mod_settings_pages(unmeasured, 10, 31.5f);
    assert(ten.page_count == 3u && ten.estimated);
    assert(pack_mod_settings_pages(nullptr, 10, 31.5f).estimated);
    float visiting[9] = {6, 9, 8, 6, 0, 0, 0, 0, 0};
    const auto first_visit = pack_mod_settings_pages(visiting, 9, 31.5f);
    assert(first_visit.page_count == 3 && first_visit.estimated);
    visiting[4] = 23;
    visiting[5] = 20;
    visiting[6] = 23;
    visiting[7] = 15;
    assert(pack_mod_settings_pages(visiting, 9, 31.5f).estimated);
    visiting[8] = 13;
    const auto measured = pack_mod_settings_pages(visiting, 9, 31.5f);
    assert(measured.page_count == 5 && !measured.estimated);
    assert(ten.pages[0].start == 0u && ten.pages[0].end == 4u);
    assert(ten.pages[1].start == 4u && ten.pages[1].end == 8u);
    assert(ten.pages[2].start == 8u && ten.pages[2].end == 10u);

    // Tall section (36u > 31.5u budget) gets its own page and never drops subsequent sections
    float mixed[5] = {8.0f, 36.0f, 10.0f, 10.0f, 15.0f};
    const ModSettingsPagination m_pag = pack_mod_settings_pages(mixed, 5, 31.5f);
    assert(m_pag.page_count == 4u);
    assert(m_pag.pages[0].start == 0u && m_pag.pages[0].end == 1u);
    assert(m_pag.pages[1].start == 1u && m_pag.pages[1].end == 2u);
    assert(m_pag.pages[2].start == 2u && m_pag.pages[2].end == 4u); // 10 + 0.45 + 10 = 20.45 <= 31.5
    assert(m_pag.pages[3].start == 4u && m_pag.pages[3].end == 5u); // +15 = 35.9 > 31.5 -> next page

    // Verify full contiguous partition covering [0..count)
    size_t cursor = 0;
    for (size_t p = 0; p < m_pag.page_count; ++p) {
        assert(m_pag.pages[p].start == cursor);
        assert(m_pag.pages[p].end > m_pag.pages[p].start);
        cursor = m_pag.pages[p].end;
    }
    assert(cursor == 5u);

    std::printf("[PASS] test_mod_settings_pagination\n");
}

static void test_exe_hash_cache_and_pe_invalidation() {
    // 1. Verify FIPS 180-4 SHA-256 hash_bytes + digest_to_hex helpers.
    uint8_t empty_dig[32]{};
    char hex[65]{};
    dt_sha256::hash_bytes(nullptr, 0u, empty_dig);
    dt_sha256::digest_to_hex(empty_dig, hex);
    assert(cstr_eq(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));

    uint8_t abc_dig[32]{};
    const uint8_t abc[3] = {'a', 'b', 'c'};
    dt_sha256::hash_bytes(abc, 3u, abc_dig);
    dt_sha256::digest_to_hex(abc_dig, hex);
    assert(cstr_eq(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

    // 2. Verify PE TimeDateStamp + CheckSum extraction (valid + malformed inputs).
    uint8_t pe[512]{};
    pe[0] = 'M'; pe[1] = 'Z';
    const uint32_t pe_off = 0x80u;
    write_le32(pe + 0x3Cu, pe_off);
    pe[pe_off + 0] = 'P'; pe[pe_off + 1] = 'E'; pe[pe_off + 2] = 0; pe[pe_off + 3] = 0;
    write_le32(pe + pe_off + 8u, 0x6789ABCDu);   // COFF TimeDateStamp
    pe[pe_off + 20u] = 0xF0u; pe[pe_off + 21u] = 0x00u; // SizeOfOptionalHeader = 0xF0
    pe[pe_off + 24u] = 0x0Bu; pe[pe_off + 25u] = 0x02u; // PE32+ magic 0x020B
    write_le32(pe + pe_off + 24u + 64u, 0xCAFEBABEu);   // OptionalHeader CheckSum

    uint32_t ts = 0u, cs = 0u;
    assert(extract_pe_timestamp_and_checksum(pe, sizeof(pe), ts, cs));
    assert(ts == 0x6789ABCDu && cs == 0xCAFEBABEu);

    // Reject non-MZ, truncated, OOB e_lfanew, bad PE sig, bad optional magic
    uint8_t bad[512];
    std::memcpy(bad, pe, sizeof(pe));
    bad[0] = 'X';
    assert(!extract_pe_timestamp_and_checksum(bad, sizeof(bad), ts, cs));
    assert(!extract_pe_timestamp_and_checksum(pe, 0x30u, ts, cs));
    std::memcpy(bad, pe, sizeof(pe));
    write_le32(bad + 0x3Cu, 0x1F0u);
    assert(!extract_pe_timestamp_and_checksum(bad, sizeof(bad), ts, cs));
    std::memcpy(bad, pe, sizeof(pe));
    bad[pe_off + 24u] = 0x99u;
    assert(!extract_pe_timestamp_and_checksum(bad, sizeof(bad), ts, cs));

    // 3. Cache serialize/deserialize round-trip and exact match.
    ExeHashCacheRecord probe{};
    for (size_t i = 0; i < 8u; ++i)
        probe.magic[i] = kExeHashCacheMagic[i];
    probe.file_size = 32428544ull;
    probe.last_write_time = 0x01DB123456789ABCull;
    probe.pe_timestamp = ts;
    probe.pe_checksum = cs;
    std::memcpy(probe.head64k_sha256, abc_dig, 32u);
    std::memcpy(probe.tail64k_sha256, empty_dig, 32u);
    for (uint8_t i = 0; i < 32u; ++i)
        probe.full_exe_sha256[i] = static_cast<uint8_t>(0xA0u + i);

    uint8_t disk_bytes[kExeHashCacheBytes]{};
    serialize_exe_hash_cache(probe, disk_bytes);
    assert(bytes_equal(reinterpret_cast<const char*>(disk_bytes), "DTHC0001", 8u));

    ExeHashCacheRecord loaded{};
    assert(deserialize_exe_hash_cache(disk_bytes, sizeof(disk_bytes), loaded));
    assert(exe_hash_cache_matches(loaded, probe));
    assert(std::memcmp(loaded.full_exe_sha256, probe.full_exe_sha256, 32u) == 0);

    // 4. Every individual field mutation MUST invalidate the cache!
    {
        ExeHashCacheRecord mod = probe;
        mod.file_size += 1ull;
        assert(!exe_hash_cache_matches(loaded, mod));
    }
    {
        ExeHashCacheRecord mod = probe;
        mod.last_write_time ^= 1ull;
        assert(!exe_hash_cache_matches(loaded, mod));
    }
    {
        ExeHashCacheRecord mod = probe;
        mod.pe_timestamp ^= 0x10u;
        assert(!exe_hash_cache_matches(loaded, mod));
    }
    {
        ExeHashCacheRecord mod = probe;
        mod.pe_checksum ^= 0x20u;
        assert(!exe_hash_cache_matches(loaded, mod));
    }
    {
        ExeHashCacheRecord mod = probe;
        mod.head64k_sha256[17] ^= 0x01u;
        assert(!exe_hash_cache_matches(loaded, mod));
    }
    {
        ExeHashCacheRecord mod = probe;
        mod.tail64k_sha256[31] ^= 0x80u;
        assert(!exe_hash_cache_matches(loaded, mod));
    }

    // 5. Corrupt cache files MUST fail deserialization cleanly.
    assert(!deserialize_exe_hash_cache(disk_bytes, kExeHashCacheBytes - 1u, loaded));
    assert(!deserialize_exe_hash_cache(disk_bytes, kExeHashCacheBytes + 1u, loaded));
    uint8_t corrupt[kExeHashCacheBytes]{};
    std::memcpy(corrupt, disk_bytes, sizeof(corrupt));
    corrupt[7] = '2'; // bad magic version
    assert(!deserialize_exe_hash_cache(corrupt, sizeof(corrupt), loaded));
    std::memcpy(corrupt, disk_bytes, sizeof(corrupt));
    write_le64(corrupt + 8u, 0ull); // zero file_size invalid
    assert(!deserialize_exe_hash_cache(corrupt, sizeof(corrupt), loaded));

    std::printf("[PASS] test_exe_hash_cache_and_pe_invalidation\n");
}

void test_own_host_signature_and_instance_event_name() {
    // Exact signature in a single buffer.
    {
        OwnHostSignatureMatcher m{};
        const auto* bytes = reinterpret_cast<const uint8_t*>(kOwnHostSignature);
        m.feed(bytes, kOwnHostSignatureLen);
        assert(m.matched);
    }

    // Embedded inside binary payload with repeated leading byte 'D' right before match,
    // streamed 1 byte at a time across every possible chunk boundary.
    {
        const char payload[] = "MZ\x90\x00ModLoaderApi\0DD" "Dirt Town Native Mod Loader runtime host v0.5.1";
        OwnHostSignatureMatcher m{};
        for (size_t i = 0; i < sizeof(payload) - 1u; ++i)
            m.feed(reinterpret_cast<const uint8_t*>(payload + i), 1u);
        assert(m.matched);
    }

    // Split mid-signature across 2 chunks.
    {
        const char payload[] = "prefix Dirt Town Native Mod Loader runtime host suffix";
        OwnHostSignatureMatcher m{};
        m.feed(reinterpret_cast<const uint8_t*>(payload), 21u);
        assert(!m.matched);
        m.feed(reinterpret_cast<const uint8_t*>(payload + 21u), sizeof(payload) - 1u - 21u);
        assert(m.matched);
    }

    // Third-party ModLoaderApi DLL and truncated prefixes must NOT match.
    {
        const char third_party[] = "MZ\x90\x00ModLoaderApi\0DT-MOD-LOADER-VERSION=2.3.0\0Dirt Town Native Mod Loader runtime hos";
        OwnHostSignatureMatcher m{};
        m.feed(reinterpret_cast<const uint8_t*>(third_party), sizeof(third_party) - 1u);
        assert(!m.matched);
    }

    // Per-PID instance event name formatting and truncation guard.
    char16_t ev[64]{};
    assert(format_host_instance_event_name(0x1234ABCDu, ev, 64u));
    const char expected[] = "Local\\DirtTownNativeModLoaderHost_1234abcd";
    for (size_t i = 0; i < sizeof(expected); ++i)
        assert(ev[i] == static_cast<char16_t>(static_cast<uint8_t>(expected[i])));

    char16_t tiny[16]{};
    assert(!format_host_instance_event_name(42u, tiny, 16u));
    assert(tiny[0] == 0);

    std::printf("[PASS] test_own_host_signature_and_instance_event_name\n");
}

static void test_chainload_autodiscover_dual_abi_and_external_call_gate() {
    // 1. Auto-discovery filename validation + explicit `= false` veto + `auto_discover = false`.
    assert(is_auto_chainload_filename("dt_chainload_keem.dll"));
    assert(is_auto_chainload_filename("DT_CHAINLOAD_CP.DLL"));
    assert(!is_auto_chainload_filename("dt_chainload_.dll"));
    assert(!is_auto_chainload_filename("version.dll"));
    assert(!is_auto_chainload_filename("other.dll"));
    assert(!is_auto_chainload_filename("../dt_chainload_x.dll"));

    ChainloadList list{};
    list.reset();
    const char* cfg =
        "[chainload]\n"
        "\"dt_chainload_keem.dll\" = true\n"
        "\"dt_chainload_blocked.dll\" = false\n";
    parse_dt_mods_toml(cfg, nullptr, 0u, &list);
    assert(list.count == 1u && cstr_eq(list.names[0], "dt_chainload_keem.dll"));
    assert(list.is_disabled("dt_chainload_blocked.dll"));
    assert(!list.add_auto_discovered("dt_chainload_blocked.dll"));
    assert(list.add_auto_discovered("dt_chainload_jewaldt.dll"));
    assert(list.count == 2u && cstr_eq(list.names[1], "dt_chainload_jewaldt.dll"));

    ChainloadList no_auto{};
    no_auto.reset();
    parse_dt_mods_toml("[chainload]\nauto_discover = false\n", nullptr, 0u, &no_auto);
    assert(!no_auto.auto_discover);
    assert(!no_auto.add_auto_discovered("dt_chainload_keem.dll"));

    // 2. Dual-ABI ModLoaderApi suppression only on active native-load TID.
    assert(should_forward_mod_loader_api(0u, 100u));
    assert(!should_forward_mod_loader_api(100u, 100u));
    assert(should_forward_mod_loader_api(100u, 200u));

    // 3. Executable memory protection predicate rejects non-exec and PAGE_GUARD.
    assert(is_exec_mem_protect(0x10u));
    assert(is_exec_mem_protect(0x20u));
    assert(is_exec_mem_protect(0x40u));
    assert(is_exec_mem_protect(0x80u));
    assert(!is_exec_mem_protect(0x04u));
    assert(!is_exec_mem_protect(0x120u)); // PAGE_EXECUTE_READ | PAGE_GUARD

    // 4. RVA -> PE file offset + on-disk E8/E9 stock call target verification.
    uint8_t pe[0x3000]{};
    pe[0] = 'M';
    pe[1] = 'Z';
    const uint32_t pe_off = 0x80u;
    std::memcpy(pe + 0x3C, &pe_off, 4);
    pe[pe_off] = 'P';
    pe[pe_off + 1] = 'E';
    const uint16_t nsec = 1u;
    const uint16_t opt_sz = 0xF0u;
    std::memcpy(pe + pe_off + 6, &nsec, 2);
    std::memcpy(pe + pe_off + 20, &opt_sz, 2);
    const size_t sh = pe_off + 24u + opt_sz;
    const uint32_t vsize = 0x2000u, vaddr = 0x1000u, rsize = 0x1800u, rptr = 0x400u;
    std::memcpy(pe + sh + 8, &vsize, 4);
    std::memcpy(pe + sh + 12, &vaddr, 4);
    std::memcpy(pe + sh + 16, &rsize, 4);
    std::memcpy(pe + sh + 20, &rptr, 4);

    uint32_t foff = 0u;
    assert(rva_to_pe_file_offset(pe, sizeof(pe), 0x1234u, foff));
    assert(foff == 0x634u);
    assert(!rva_to_pe_file_offset(pe, sizeof(pe), 0x3000u, foff));

    // E8 from 0x7C9336 -> 0x7A1160: rel = 0x7A1160 - (0x7C9336 + 5) = -0x281DB.
    uint8_t call_bytes[5] = {0xE8u, 0, 0, 0, 0};
    const int32_t rel = static_cast<int32_t>(static_cast<int64_t>(0x7A1160u) - static_cast<int64_t>(0x7C9336u + 5u));
    std::memcpy(call_bytes + 1, &rel, 4);
    assert(pe_disk_bytes_match_call_target(call_bytes, 0x7C9336u, 0xE8u, 0x7A1160u));
    assert(!pe_disk_bytes_match_call_target(call_bytes, 0x7C9336u, 0xE8u, 0x7A1164u));
    assert(!pe_disk_bytes_match_call_target(call_bytes, 0x7C9336u, 0xE9u, 0x7A1160u));

    // 5. Fail-closed external E8/E9 hook_call decision gate.
    assert(decide_external_call_hook(true, false, false, false, false, true) == ExternalCallDecision::HookStock);
    assert(decide_external_call_hook(false, true, true, true, true, false) == ExternalCallDecision::HookChainExternal);
    assert(decide_external_call_hook(false, false, true, true, true, false) == ExternalCallDecision::Reject);
    assert(decide_external_call_hook(false, true, false, true, true, false) == ExternalCallDecision::Reject);
    assert(decide_external_call_hook(false, true, true, false, true, false) == ExternalCallDecision::Reject);
    assert(decide_external_call_hook(false, true, true, true, false, false) == ExternalCallDecision::Reject);
    assert(decide_external_call_hook(false, true, true, true, true, true) == ExternalCallDecision::Reject);

    // 6. ecke101 dirttown-vr.dll site-1 preservation.
    assert(should_hook_mod_settings_render_site(false, 1u));
    assert(!should_hook_mod_settings_render_site(true, 1u));
    assert(should_hook_mod_settings_render_site(true, 0u));
    assert(should_hook_mod_settings_render_site(true, 2u));
    assert(should_hook_mod_settings_render_site(true, 3u));

    // 7. ModLoaderMachineDisplay symbol forwarding resolution.
    int disp_tag = 7;
    int mod_tag = 9;
    void* resolved = resolve_chainload_symbol(
        list,
        list.count,
        nullptr,
        "ModLoaderMachineDisplay",
        nullptr,
        [](size_t) { return ChainloadState::Loaded; },
        [&](size_t i) -> void* { return i == 0u ? &mod_tag : nullptr; },
        [](const char*) -> void* { return nullptr; },
        [&](void* m, const char* s) -> void* {
            return (m == &mod_tag && cstr_eq(s, "ModLoaderMachineDisplay")) ? &disp_tag : nullptr;
        }
    );
    assert(resolved == &disp_tag);

    std::printf("[PASS] test_chainload_autodiscover_dual_abi_and_external_call_gate\n");
}

static void test_ui_config_hotkeys_and_ingame_control_supersession() {
    HostUiConfig ui{};
    assert(ui.mods_menu);
    assert(ui.hotkey == UiHotkeyMode::Auto);
    assert(!ui.suppress_trust_warning);

    const char* cfg1 =
        "[ui]\n"
        "mods_menu = false # use legacy ingame-control\n"
        "hotkey = \"f8\" # custom key\n"
        "suppress_trust_warning = true\n";
    parse_dt_mods_toml(cfg1, nullptr, 0u, nullptr, &ui);
    assert(!ui.mods_menu);
    assert(ui.hotkey == UiHotkeyMode::F8);
    assert(ui.suppress_trust_warning);

    const char* cfg2 =
        "[ui]\n"
        "mods_menu = true\n"
        "hotkey = F7\n"
        "suppress_trust_warning = false\n";
    parse_dt_mods_toml(cfg2, nullptr, 0u, nullptr, &ui);
    assert(ui.mods_menu);
    assert(ui.hotkey == UiHotkeyMode::F7);
    assert(!ui.suppress_trust_warning);

    // Invalid values must be ignored safely, preserving prior config; single-quoted 'none' accepted.
    const char* cfg3 =
        "[ui]\n"
        "mods_menu = maybe\n"
        "hotkey = \"f99\"\n"
        "suppress_trust_warning = invalid\n";
    parse_dt_mods_toml(cfg3, nullptr, 0u, nullptr, &ui);
    assert(ui.mods_menu);
    assert(ui.hotkey == UiHotkeyMode::F7);
    assert(!ui.suppress_trust_warning);

    parse_dt_mods_toml("[ui]\nhotkey = 'none'\n", nullptr, 0u, nullptr, &ui);
    assert(ui.hotkey == UiHotkeyMode::None);
    parse_dt_mods_toml("[ui]\nhotkey = \"auto\"\n", nullptr, 0u, nullptr, &ui);
    assert(ui.hotkey == UiHotkeyMode::Auto);

    // Auto hotkey avoidance: F6 standalone, F8 when third-party chainload DLL loaded.
    assert(resolve_mods_menu_hotkey_vk(UiHotkeyMode::Auto, false) == kVkF6);
    assert(resolve_mods_menu_hotkey_vk(UiHotkeyMode::Auto, true) == kVkF8);
    assert(resolve_mods_menu_hotkey_vk(UiHotkeyMode::F6, true) == kVkF6);
    assert(resolve_mods_menu_hotkey_vk(UiHotkeyMode::F7, false) == kVkF7);
    assert(resolve_mods_menu_hotkey_vk(UiHotkeyMode::F8, false) == kVkF8);
    assert(resolve_mods_menu_hotkey_vk(UiHotkeyMode::None, false) == 0);
    assert(resolve_mods_menu_hotkey_vk(UiHotkeyMode::None, true) == 0);

    assert(cstr_eq(hotkey_vk_label(kVkF6), "F6"));
    assert(cstr_eq(hotkey_vk_label(kVkF7), "F7"));
    assert(cstr_eq(hotkey_vk_label(kVkF8), "F8"));
    assert(cstr_eq(hotkey_vk_label(0), "None"));

    // Legacy ingame-control supersession gate.
    assert(should_skip_superseded_plugin("ingame-control", true));
    assert(should_skip_superseded_plugin("INGAME-CONTROL", true));
    assert(!should_skip_superseded_plugin("ingame-control", false));
    assert(!should_skip_superseded_plugin("dlss", true));
    assert(!should_skip_superseded_plugin(nullptr, true));

    std::printf("[PASS] test_ui_config_hotkeys_and_ingame_control_supersession\n");
}

static void test_multiplayer_scope_coop_summary_and_filtering() {
    DiscoveredPlugin mods[7]{};
    // 0: client_only object with short note
    assert(parse_plugin_manifest(
        R"({"name":"DLSS","multiplayer":{"scope":"client_only","note":"Local upscaling only."},"plugin":{"dll":"dlss.dll"}})",
        "dlss", mods[0]));
    assert(mods[0].mp_scope == MultiplayerScope::ClientOnly);
    assert(cstr_eq(mods[0].mp_note, "Local upscaling only."));

    // 1: string shorthand all_players
    assert(parse_plugin_manifest(
        R"({"name":"Vehicle Framework","multiplayer":"all_players","plugin":{"dll":"vf.dll"}})",
        "vehicle-framework", mods[1]));
    assert(mods[1].mp_scope == MultiplayerScope::AllPlayers);

    // 2: legacy host_or_all + long UTF-8 note (>127 bytes with en-dash) -> normalized AllPlayers + clean UTF-8 truncation
    assert(parse_plugin_manifest(
        "{\"name\":\"MP Opt\",\"multiplayer\":{\"scope\":\"HOST_OR_ALL\",\"note\":\"Works host-only or client-side in standard 2\xE2\x80\x93"
        "4 player lobbies (stock-safe wire format); all players must install it for 5\xE2\x80\x93"
        "16 player co-op sessions.\"},\"plugin\":{\"dll\":\"mp.dll\"}}",
        "mp-opt", mods[2]));
    assert(mods[2].mp_scope == MultiplayerScope::AllPlayers);
    assert(cstr_len(mods[2].mp_note) > 100u && cstr_len(mods[2].mp_note) < sizeof(mods[2].mp_note));
    assert(std::strstr(mods[2].mp_note, "...") != nullptr);

    // 3: legacy may_desync -> AllPlayers
    assert(parse_plugin_manifest(
        R"({"name":"Tow Opt","multiplayer":{"scope":"May_Desync"},"plugin":{"dll":"tow.dll"}})",
        "tow-opt", mods[3]));
    assert(mods[3].mp_scope == MultiplayerScope::AllPlayers);

    // 4: legacy host_only -> AllPlayers
    assert(parse_plugin_manifest(
        R"({"name":"Host Mod","multiplayer":"host_only","plugin":{"dll":"h.dll"}})",
        "host-mod", mods[4]));
    assert(mods[4].mp_scope == MultiplayerScope::AllPlayers);

    // 5: legacy unsynced -> SoloOnly
    assert(parse_plugin_manifest(
        R"({"name":"Glider","multiplayer":{"scope":"UNSYNCED","note":"Local flight only."},"plugin":{"dll":"g.dll"}})",
        "glider", mods[5]));
    assert(mods[5].mp_scope == MultiplayerScope::SoloOnly);

    // 6: missing multiplayer metadata -> Unknown
    assert(parse_plugin_manifest(
        R"({"name":"Mystery","plugin":{"dll":"m.dll"}})",
        "mystery", mods[6]));
    assert(mods[6].mp_scope == MultiplayerScope::Unknown);
    assert(parse_multiplayer_scope("solo_only") == MultiplayerScope::SoloOnly);
    assert(parse_multiplayer_scope("depends") == MultiplayerScope::Unknown);

    // Co-op loadout summary precedence: AllPlayers > SoloOnly > ClientOnly > Unknown.
    uint8_t none_on[7] = {0, 0, 0, 0, 0, 0, 0};
    CoopLoadoutSummary s0 = summarize_coop_loadout(mods, 7, none_on);
    assert(s0.total_enabled == 0u && s0.worst_scope == MultiplayerScope::Unknown);

    uint8_t unk_only[7] = {0, 0, 0, 0, 0, 0, 1};
    CoopLoadoutSummary s_unk = summarize_coop_loadout(mods, 7, unk_only);
    assert(s_unk.total_enabled == 1u && s_unk.unknown == 1u && s_unk.worst_scope == MultiplayerScope::Unknown);

    uint8_t client_plus_unk[7] = {1, 0, 0, 0, 0, 0, 1};
    CoopLoadoutSummary s_cli = summarize_coop_loadout(mods, 7, client_plus_unk);
    assert(s_cli.total_enabled == 2u && s_cli.client_only == 1u && s_cli.unknown == 1u);
    assert(s_cli.worst_scope == MultiplayerScope::ClientOnly);

    uint8_t solo_plus_client[7] = {1, 0, 0, 0, 0, 1, 0};
    CoopLoadoutSummary s_solo = summarize_coop_loadout(mods, 7, solo_plus_client);
    assert(s_solo.total_enabled == 2u && s_solo.solo_only == 1u && s_solo.client_only == 1u);
    assert(s_solo.worst_scope == MultiplayerScope::SoloOnly);

    uint8_t all_plus_solo[7] = {1, 1, 1, 0, 0, 1, 1};
    CoopLoadoutSummary s_all = summarize_coop_loadout(mods, 7, all_plus_solo);
    assert(s_all.total_enabled == 5u && s_all.all_players == 2u && s_all.solo_only == 1u
           && s_all.client_only == 1u && s_all.unknown == 1u);
    assert(s_all.worst_scope == MultiplayerScope::AllPlayers);

    char sum_buf[192]{};
    format_coop_loadout_summary(s0, sum_buf, sizeof(sum_buf));
    assert(std::strstr(sum_buf, "Vanilla") != nullptr);
    format_coop_loadout_summary(s_cli, sum_buf, sizeof(sum_buf));
    assert(std::strstr(sum_buf, "Client-safe") != nullptr);
    format_coop_loadout_summary(s_all, sum_buf, sizeof(sum_buf));
    assert(std::strstr(sum_buf, "All Players") != nullptr);

    // Filter cycle and issue matching without mutating hidden rows.
    assert(next_mod_list_filter(ModListFilter::All) == ModListFilter::ClientOnly);
    assert(next_mod_list_filter(ModListFilter::ClientOnly) == ModListFilter::AllPlayers);
    assert(next_mod_list_filter(ModListFilter::AllPlayers) == ModListFilter::SoloOnly);
    assert(next_mod_list_filter(ModListFilter::SoloOnly) == ModListFilter::Issues);
    assert(next_mod_list_filter(ModListFilter::Issues) == ModListFilter::All);

    mods[0].skip_reason = SkipReason::MissingProvider;
    mods[1].skip_reason = SkipReason::None;
    mods[6].skip_reason = SkipReason::Disabled;
    assert(mod_matches_filter(mods[0], ModListFilter::ClientOnly, false));
    assert(!mod_matches_filter(mods[1], ModListFilter::ClientOnly, false));
    assert(mod_matches_filter(mods[0], ModListFilter::Issues, false));
    assert(!mod_matches_filter(mods[1], ModListFilter::Issues, false));
    assert(mod_matches_filter(mods[1], ModListFilter::Issues, true));
    assert(!mod_matches_filter(mods[6], ModListFilter::Issues, false));

    std::printf("[PASS] test_multiplayer_scope_coop_summary_and_filtering\n");
}

static void test_resolve_missing_dependencies_atomic() {
    // Multi-hop closure: buggy -> vf -> core; also fsr conflicts with core; orphan -> missing-mod.
    DiscoveredPlugin mods[5] = {
        make_plugin("core", 90, "", ""),
        make_plugin("vf", 80, "\"core\"", ""),
        make_plugin("buggy", 70, "\"vf\"", ""),
        make_plugin("fsr", 60, "", "\"core\""),
        make_plugin("orphan", 50, "\"vf\",\"not-installed\"", ""),
    };

    char msg[256]{};

    // 1. Multi-hop resolve: buggy checked, vf & core unchecked -> enables BOTH vf and core.
    uint8_t d1[5] = {0, 0, 1, 0, 0};
    assert(has_missing_installed_dependency(mods, 5, d1));
    FixDepsResult r1 = resolve_missing_dependencies(mods, 5, d1, msg, sizeof(msg));
    assert(r1.status == FixDepsStatus::Resolved && r1.added_count == 2u);
    assert(d1[0] == 1u && d1[1] == 1u && d1[2] == 1u && d1[3] == 0u && d1[4] == 0u);
    assert(!has_missing_installed_dependency(mods, 5, d1));
    assert(std::strstr(msg, "core") != nullptr && std::strstr(msg, "vf") != nullptr);

    // 2. Re-running on already-satisfied selection is NoOp.
    FixDepsResult r2 = resolve_missing_dependencies(mods, 5, d1, msg, sizeof(msg));
    assert(r2.status == FixDepsStatus::NoOp && r2.added_count == 0u);

    // 3. Conflict refusal MUST be atomic (draft[] completely unchanged!).
    uint8_t d3[5] = {0, 0, 1, 1, 0}; // buggy -> vf -> core, but fsr conflicts with core!
    FixDepsResult r3 = resolve_missing_dependencies(mods, 5, d3, msg, sizeof(msg));
    assert(r3.status == FixDepsStatus::Conflict && r3.added_count == 0u);
    assert(d3[0] == 0u && d3[1] == 0u && d3[2] == 1u && d3[3] == 1u && d3[4] == 0u);
    assert(std::strstr(msg, "conflicts with") != nullptr);

    // 4. Uninstalled dependency refusal MUST be atomic (vf must NOT be left toggled on!).
    uint8_t d4[5] = {0, 0, 0, 0, 1}; // orphan requires vf (installed) AND not-installed
    FixDepsResult r4 = resolve_missing_dependencies(mods, 5, d4, msg, sizeof(msg));
    assert(r4.status == FixDepsStatus::MissingUninstalled && r4.added_count == 0u);
    assert(d4[0] == 0u && d4[1] == 0u && d4[4] == 1u);
    assert(std::strstr(msg, "not-installed") != nullptr);

    // 5. Mutual requires cycle terminates cleanly without hanging.
    DiscoveredPlugin cyc[2] = {
        make_plugin("x", 60, "\"y\"", ""),
        make_plugin("y", 50, "\"x\"", ""),
    };
    uint8_t dc[2] = {1, 0};
    FixDepsResult rc = resolve_missing_dependencies(cyc, 2, dc, msg, sizeof(msg));
    assert(rc.status == FixDepsStatus::Resolved && rc.added_count == 1u && dc[0] == 1u && dc[1] == 1u);

    // 6. analyze_mod_draft_issue matches conflict and missing requirement cleanly.
    uint8_t d_bad[5] = {0, 0, 1, 0, 0};
    assert(analyze_mod_draft_issue(mods, 5, d_bad, 2, msg, sizeof(msg)) == 2u);
    assert(std::strstr(msg, "Requires: vf") != nullptr);
    uint8_t d_conf[5] = {1, 0, 0, 1, 0};
    assert(analyze_mod_draft_issue(mods, 5, d_conf, 3, msg, sizeof(msg)) == 2u);
    assert(std::strstr(msg, "Conflicts with: core") != nullptr);

    std::printf("[PASS] test_resolve_missing_dependencies_atomic\n");
}

static void test_ingame_toml_roundtrip_chainload_and_stale_hash() {
    constexpr char kHashA[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    constexpr char kHashB[] = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";

    DiscoveredPlugin mods[2] = {
        make_plugin("alpha", 60),
        make_plugin("beta", 50),
    };
    uint8_t mod_sel[2] = {1u, 0u};

    ChainloadEntry entries[kMaxChainloadInventory]{};
    size_t entry_count = 0u;
    assert(upsert_chainload_entry(entries, entry_count, "foo.dll", true, false, ChainloadEntryStatus::Loaded, "Loaded") == 0u);
    assert(upsert_chainload_entry(entries, entry_count, "bar.dll", false, false, ChainloadEntryStatus::Disabled) == 1u);
    assert(upsert_chainload_entry(entries, entry_count, "dt_chainload_keem.dll", true, true, ChainloadEntryStatus::Loaded) == 2u);
    // Case-insensitive dedup + unsafe rejection.
    assert(upsert_chainload_entry(entries, entry_count, "FOO.DLL", true, false, ChainloadEntryStatus::Loaded) == 0u);
    assert(upsert_chainload_entry(entries, entry_count, "version.dll", true, false, ChainloadEntryStatus::Failed) == kMaxChainloadInventory);
    assert(entry_count == 3u);

    // User disables foo.dll and dt_chainload_keem.dll, enables bar.dll, and suppresses trust warning.
    uint8_t chain_sel[3] = {0u, 1u, 0u};
    char toml_buf[1024]{};
    assert(serialize_ingame_toml(kHashA, mods, 2, mod_sel, entries, entry_count, chain_sel, toml_buf, sizeof(toml_buf), true));
    assert(std::strstr(toml_buf, "[ui]\nsuppress_trust_warning = true") != nullptr);
    assert(match_ingame_toml_base_hash(toml_buf, kHashA) != nullptr);
    assert(match_ingame_toml_base_hash(toml_buf, kHashB) == nullptr);

    // Simulate next launch Phase 1: base dt_mods.toml has foo=true, bar=false; ingame overrides flip them
    // AND veto dt_chainload_keem.dll BEFORE auto_discover runs, and apply [ui] suppress_trust_warning!
    ChainloadList chain{};
    chain.reset();
    HostUiConfig ui_cfg{};
    ui_cfg.reset();
    parse_dt_mods_toml("[chainload]\n\"foo.dll\" = true\n\"bar.dll\" = false\n", nullptr, 0u, &chain, &ui_cfg);
    assert(chain.count == 1u && cstr_eq(chain.names[0], "foo.dll"));
    assert(chain.is_disabled("bar.dll"));
    assert(!ui_cfg.suppress_trust_warning);

    // Stale base hash MUST be rejected without mutating chain or ui_cfg!
    assert(!parse_ingame_toml_chainload(toml_buf, kHashB, chain, &ui_cfg));
    assert(chain.count == 1u && cstr_eq(chain.names[0], "foo.dll"));
    assert(!ui_cfg.suppress_trust_warning);

    // Matching base hash applies overrides cleanly!
    assert(parse_ingame_toml_chainload(toml_buf, kHashA, chain, &ui_cfg));
    assert(chain.count == 1u && cstr_eq(chain.names[0], "bar.dll"));
    assert(chain.is_disabled("foo.dll"));
    assert(chain.is_disabled("dt_chainload_keem.dll"));
    assert(ui_cfg.suppress_trust_warning);
    // Auto-discovery MUST respect the persisted in-game veto for dt_chainload_keem.dll!
    assert(!chain.add_auto_discovered("dt_chainload_keem.dll"));
    assert(chain.add_auto_discovered("dt_chainload_other.dll"));
    assert(chain.count == 2u && cstr_eq(chain.names[1], "dt_chainload_other.dll"));

    // Phase 2 [enabled] parsing from the same serialized file works cleanly.
    const char* body = match_ingame_toml_base_hash(toml_buf, kHashA);
    assert(body != nullptr);
    mods[0].enabled = false;
    mods[1].enabled = true;
    parse_dt_mods_toml(body, mods, 2, nullptr, nullptr);
    assert(mods[0].enabled && !mods[1].enabled);

    // Standalone 0-mods + chainload serialization succeeds; tiny buffer fails closed.
    char zero_mods_buf[512]{};
    assert(serialize_ingame_toml(kHashA, nullptr, 0u, nullptr, entries, entry_count, chain_sel, zero_mods_buf, sizeof(zero_mods_buf)));
    assert(std::strstr(zero_mods_buf, "[chainload]") != nullptr);
    char tiny[32]{};
    assert(!serialize_ingame_toml(kHashA, mods, 2, mod_sel, entries, entry_count, chain_sel, tiny, sizeof(tiny)));
    assert(tiny[0] == '\0');

    std::printf("[PASS] test_ingame_toml_roundtrip_chainload_and_stale_hash\n");
}

static void test_diagnostics_report_completeness_and_privacy() {
    assert(is_zip_filename("mod_pack.zip"));
    assert(is_zip_filename("MOD.ZIP"));
    assert(!is_zip_filename(".zip"));
    assert(!is_zip_filename("mod.zip.bak"));
    assert(!is_zip_filename("plugin.dll"));
    assert(!is_zip_filename(""));

    DiscoveredPlugin mods[3]{};
    assert(parse_plugin_manifest(
        R"({"name":"Core Opt","multiplayer":"client_only","plugin":{"dll":"core.dll","priority":80}})",
        "core-optimizations", mods[0], PluginRoot::DtMods));
    mods[0].runtime_active = true;
    mods[0].skip_reason = SkipReason::None;

    assert(parse_plugin_manifest(
        R"({"name":"DLSS","multiplayer":"client_only","conflicts":["fsr"],"requires":["core-optimizations"],"plugin":{"dll":"dlss.dll","priority":50}})",
        "dlss", mods[1], PluginRoot::Mods));
    mods[1].runtime_active = false;
    mods[1].skip_reason = SkipReason::MissingProvider;
    cstr_copy(mods[1].skip_detail, sizeof(mods[1].skip_detail), "nvngx_dlss.dll");

    // Deliberately inject path/username and Steam64 ID into skip_detail to verify privacy scrubber strips them!
    assert(parse_plugin_manifest(
        R"({"name":"Broken","multiplayer":"all_players","plugin":{"dll":"broken.dll","priority":40}})",
        "broken-mod", mods[2], PluginRoot::Mods));
    mods[2].runtime_active = false;
    mods[2].skip_reason = SkipReason::InitFailed;
    cstr_copy(mods[2].skip_detail, sizeof(mods[2].skip_detail), "C:\\Users\\Alice\\76561198012345678\\fail.dll");

    ChainloadEntry chains[2]{};
    size_t chain_n = 0u;
    upsert_chainload_entry(chains, chain_n, "dt_chainload_community.dll", true, true, ChainloadEntryStatus::Loaded, "ModLoaderApi");
    upsert_chainload_entry(chains, chain_n, "disabled_helper.dll", false, false, ChainloadEntryStatus::Disabled, "/opt/private/secret");

    DiagnosticsSnapshot snap{};
    snap.host_version = kHostVersion;
    snap.build_id = "27267753";
    snap.exe_sha256 = kStockBuild27267753Sha;
    snap.exe_commit_id = "48a77946f76f";
    snap.active_hotkey_vk = kVkF8;
    snap.builtin_mods_menu_enabled = true;
    snap.ui_hooks_installed = true;
    snap.ep_bounced = true;
    snap.unextracted_zip_count = 2u;
    snap.call_hook_count = 129u;
    snap.jump_hook_count = 49u;
    snap.sdl_hook_count = 17u;
    snap.patch_count = 4u;
    snap.graphics_row_count = 4u;
    snap.mod_settings_count = 3u;
    snap.service_count = 2u;
    snap.post_init_count = 5u;
    snap.mods = mods;
    snap.mod_count = 3u;
    snap.chainloads = chains;
    snap.chainload_count = chain_n;

    char report[4096]{};
    const size_t n = format_diagnostics_report(snap, report, sizeof(report));
    assert(n > 200u && n < sizeof(report));

    // Completeness assertions.
    char expected_version[64]{};
    std::snprintf(expected_version, sizeof(expected_version), "host_version: %s\n", kHostVersion);
    assert(std::strstr(report, expected_version) != nullptr);
    assert(std::strstr(report, "build_id: 27267753") != nullptr);
    assert(std::strstr(report, kStockBuild27267753Sha) != nullptr);
    assert(std::strstr(report, "exe_commit_id: 48a77946f76f") != nullptr);
    assert(std::strstr(report, "active_hotkey: F8") != nullptr);
    assert(std::strstr(report, "unextracted_zips_in_mod_roots: 2") != nullptr);
    assert(std::strstr(report, "call=129 jump=49 sdl=17 patch=4") != nullptr);
    assert(std::strstr(report, "services=2 post_init=5") != nullptr);
    assert(std::strstr(report, "dt_chainload_community.dll | source=auto | enabled=true | state=Loaded | detail=ModLoaderApi") != nullptr);
    assert(std::strstr(report, "core-optimizations | root=dt_mods | mp=client_only | enabled=true | loaded=true | skip=none") != nullptr);
    assert(std::strstr(report, "dlss | root=mods | mp=client_only | enabled=true | loaded=false | skip=missing_provider") != nullptr);
    assert(std::strstr(report, "requires=core-optimizations") != nullptr);
    assert(std::strstr(report, "conflicts=fsr") != nullptr);
    assert(std::strstr(report, "missing_provider=nvngx_dlss.dll") != nullptr);

    // Privacy assertions: ZERO filesystem paths, drive letters, usernames, or Steam64 IDs!
    assert(std::strstr(report, "C:\\") == nullptr);
    assert(std::strstr(report, "Users") == nullptr);
    assert(std::strstr(report, "Alice") == nullptr);
    assert(std::strstr(report, "/opt/private") == nullptr);
    assert(std::strstr(report, "secret") == nullptr);
    assert(std::strstr(report, "76561198012345678") == nullptr);

    // Privacy helper unit assertions.
    assert(!is_privacy_safe_token("76561198012345678"));
    assert(!is_privacy_safe_token("D:\\SteamLibrary\\dirttown"));
    assert(!is_privacy_safe_token("/var/log/test"));
    assert(is_privacy_safe_token("nvngx_dlss.dll"));
    assert(is_hex_sha256(kStockBuild27184849Sha));
    assert(is_hex_sha256(kStockBuild27267753Sha));
    assert(!is_hex_sha256("not-a-sha"));
    assert(is_hex_commit_id("48a77946f76f"));
    assert(!is_hex_commit_id("C:\\secret\\id"));

    std::printf("[PASS] test_diagnostics_report_completeness_and_privacy\n");
}

static void test_scaled_capacity_16_chainloads_and_256_mods() {
    static_assert(kMaxChainloads == 16u, "Expected 16 active chainload slots");
    static_assert(kMaxChainloadInventory == 32u, "Expected 32 chainload inventory slots");
    static_assert(kMaxMods == 256u, "Expected 256 native plugin slots");
    static_assert(kConfigCapacity == 65536u, "Expected 64 KiB config buffer");
    static_assert(kMaxHooks == 1024u, "Expected 1024 hook records");
    static_assert(kTrampolineCapacity == 256u * 1024u, "Expected 256 KiB trampoline slab");
    static_assert(kMaxGraphicsRows == 128u, "Expected 128 graphics rows");
    static_assert(kMaxModSettingsSections == 64u, "Expected 64 MOD SETTINGS sections");
    static_assert(kMaxServices == 64u, "Expected 64 service slots");
    static_assert(kMaxPostInit == 256u, "Expected 256 post-init callback slots");

    // 1. 16 active chainload slots accepted, 17th rejected; 32 inventory + disabled vetoes honored.
    ChainloadList chain{};
    chain.reset();
    for (size_t i = 0; i < kMaxChainloads; ++i) {
        char dll[64];
        std::snprintf(dll, sizeof(dll), "dt_chainload_%02zu.dll", i);
        assert(chain.add_auto_discovered(dll));
    }
    assert(chain.count == 16u);
    assert(!chain.add_auto_discovered("dt_chainload_16.dll"));
    assert(!chain.add("extra_17th.dll"));
    assert(chain.count == 16u);

    ChainloadList disabled_only{};
    disabled_only.reset();
    for (size_t i = 0; i < kMaxChainloadInventory; ++i) {
        char dll[64];
        std::snprintf(dll, sizeof(dll), "dt_chainload_veto_%02zu.dll", i);
        assert(disabled_only.add_disabled(dll));
    }
    assert(disabled_only.disabled_count == 32u);
    assert(!disabled_only.add_disabled("dt_chainload_veto_32.dll"));
    assert(disabled_only.is_disabled("dt_chainload_veto_31.dll"));
    assert(!disabled_only.add_auto_discovered("dt_chainload_veto_31.dll"));

    static ChainloadEntry entries[kMaxChainloadInventory]{};
    std::memset(entries, 0, sizeof(entries));
    size_t entry_count = 0u;
    uint8_t chain_sel[kMaxChainloadInventory]{};
    for (size_t i = 0; i < kMaxChainloadInventory; ++i) {
        char dll[80];
        std::snprintf(dll, sizeof(dll), "dt_chainload_loader_slot_%02zu_community_bridge.dll", i);
        const bool is_active = (i < kMaxChainloads);
        const size_t idx = upsert_chainload_entry(
            entries, entry_count, dll, is_active, true,
            is_active ? ChainloadEntryStatus::Loaded : ChainloadEntryStatus::Disabled
        );
        assert(idx == i);
        chain_sel[i] = is_active ? 1u : 0u;
    }
    assert(entry_count == 32u);
    assert(upsert_chainload_entry(
        entries, entry_count, "dt_chainload_overflow_33.dll", true, true, ChainloadEntryStatus::Pending
    ) == kMaxChainloadInventory);

    // 2. 256 native plugins accepted, 257th rejected with CapacityReached, planned in valid order.
    static DiscoveredPlugin mods[kMaxMods]{};
    std::memset(mods, 0, sizeof(mods));
    size_t mod_count = 0u;
    uint8_t mod_sel[kMaxMods]{};
    for (size_t i = 0; i < kMaxMods; ++i) {
        char id[64];
        // Use 50-char IDs so 256 mods + 32 chainloads exceed the legacy 16 KiB cap cleanly.
        std::snprintf(id, sizeof(id), "scaled-community-plugin-slot-%03zu-long-identifier-xx", i);
        char json[320];
        if (i == 0u) {
            std::snprintf(
                json, sizeof(json),
                R"({"name":"Scaled Mod %03zu","allow_unknown_build":true,"plugin":{"dll":"m.dll","priority":%d}})",
                i, static_cast<int>(1000 - i)
            );
        } else {
            char prev_id[64];
            std::snprintf(prev_id, sizeof(prev_id), "scaled-community-plugin-slot-%03zu-long-identifier-xx", i - 1u);
            std::snprintf(
                json, sizeof(json),
                R"({"name":"Scaled Mod %03zu","allow_unknown_build":true,"requires":["%s"],"plugin":{"dll":"m.dll","priority":%d}})",
                i, prev_id, static_cast<int>(1000 - i)
            );
        }
        DiscoveredPlugin parsed{};
        assert(parse_plugin_manifest(json, id, parsed, (i % 2u == 0u) ? PluginRoot::DtMods : PluginRoot::Mods));
        assert(add_discovered_plugin(mods, mod_count, parsed, kMaxMods) == PluginAddResult::Added);
        mod_sel[i] = 1u;
    }
    assert(mod_count == 256u);

    DiscoveredPlugin overflow_mod{};
    assert(parse_plugin_manifest(
        R"({"name":"Overflow 257","allow_unknown_build":true,"plugin":{"dll":"over.dll","priority":1}})",
        "scaled-overflow-257", overflow_mod, PluginRoot::Mods
    ));
    assert(add_discovered_plugin(mods, mod_count, overflow_mod, kMaxMods) == PluginAddResult::CapacityReached);
    assert(mod_count == 256u);

    static size_t order[kMaxMods]{};
    const size_t planned = plan_plugin_load_order(mods, mod_count, kStockBuild27184849Sha, order, kMaxMods);
    assert(planned == 256u);
    for (size_t i = 0; i < 256u; ++i)
        assert(order[i] == i);

    char detail[256]{};
    assert(validate_mod_choices_ex(mods, mod_count, mod_sel, detail, sizeof(detail)) == DT_MOD_OK);

    // 3. Serialize & round-trip >16 KiB dt_mods.ingame.toml inside 64 KiB kConfigCapacity.
    static char toml_buf[kConfigCapacity]{};
    constexpr char kHash[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    assert(serialize_ingame_toml(
        kHash, mods, mod_count, mod_sel, entries, entry_count, chain_sel, toml_buf, sizeof(toml_buf)
    ));
    const size_t toml_len = cstr_len(toml_buf);
    assert(toml_len > 16384u && toml_len < kConfigCapacity);

    // Verify legacy 16 KiB buffer would have failed closed on this exact 256-mod payload.
    static char legacy_16k[16384]{};
    assert(!serialize_ingame_toml(
        kHash, mods, mod_count, mod_sel, entries, entry_count, chain_sel, legacy_16k, sizeof(legacy_16k)
    ));

    ChainloadList parsed_chain{};
    parsed_chain.reset();
    assert(parse_ingame_toml_chainload(toml_buf, kHash, parsed_chain));
    assert(parsed_chain.count == 16u);
    assert(parsed_chain.disabled_count == 16u);

    const char* body = match_ingame_toml_base_hash(toml_buf, kHash);
    assert(body != nullptr);
    for (size_t i = 0; i < mod_count; ++i)
        mods[i].enabled = false;
    parse_dt_mods_toml(body, mods, mod_count, nullptr, nullptr);
    for (size_t i = 0; i < mod_count; ++i)
        assert(mods[i].enabled);

    // 4. Privacy-scrubbed diagnostics report fits all 256 mods + 32 chainloads within 64 KiB.
    DiagnosticsSnapshot snap{};
    snap.host_version = kHostVersion;
    snap.build_id = "27184849";
    snap.exe_sha256 = kStockBuild27184849Sha;
    snap.active_hotkey_vk = kVkF7;
    snap.builtin_mods_menu_enabled = true;
    snap.ui_hooks_installed = true;
    snap.mods = mods;
    snap.mod_count = mod_count;
    snap.chainloads = entries;
    snap.chainload_count = entry_count;
    static char diag_buf[kConfigCapacity]{};
    const size_t diag_len = format_diagnostics_report(snap, diag_buf, sizeof(diag_buf));
    assert(diag_len > 16384u && diag_len < kConfigCapacity);
    assert(std::strstr(diag_buf, "scaled-community-plugin-slot-255-long-identifier-xx") != nullptr);
    assert(std::strstr(diag_buf, "dt_chainload_loader_slot_31_community_bridge.dll") != nullptr);

    std::printf("[PASS] test_scaled_capacity_16_chainloads_and_256_mods\n");
}

static void test_aob_pattern_string_xref_and_commit_id() {
    // 0. ABI v1 backwards-compatible optional tail checks.
    static_assert(DT_HOST_API_VERSION == 1u);
    DtHostApi api{};
    api.struct_size = sizeof(DtHostApi);
    assert(DT_HOST_HAS_FIELD(&api, exe_commit_id));
    assert(DT_HOST_HAS_FIELD(&api, find_pattern));
    assert(DT_HOST_HAS_FIELD(&api, find_rdata_string_xref));

    // 1. PE section lookup on a minimal synthetic PE image.
    uint8_t pe[0x3000]{};
    pe[0] = 'M'; pe[1] = 'Z';
    const uint32_t pe_off = 0x80u;
    write_le32(pe + 0x3Cu, pe_off);
    pe[pe_off] = 'P'; pe[pe_off + 1] = 'E';
    const uint16_t nsec = 2u;
    const uint16_t opt_sz = 0xF0u;
    std::memcpy(pe + pe_off + 6u, &nsec, 2u);
    std::memcpy(pe + pe_off + 20u, &opt_sz, 2u);
    const size_t sh0 = pe_off + 24u + opt_sz;
    std::memcpy(pe + sh0, ".text", 5u);
    write_le32(pe + sh0 + 8u, 0x800u);
    write_le32(pe + sh0 + 12u, 0x1000u);
    const size_t sh1 = sh0 + 40u;
    std::memcpy(pe + sh1, ".rdata", 6u);
    write_le32(pe + sh1 + 8u, 0x800u);
    write_le32(pe + sh1 + 12u, 0x2000u);

    uint32_t sec_va = 0u, sec_sz = 0u;
    assert(find_pe_section_in_image(pe, sizeof(pe), ".text", sec_va, sec_sz) && sec_va == 0x1000u && sec_sz == 0x800u);
    assert(find_pe_section_in_image(pe, sizeof(pe), ".rdata", sec_va, sec_sz) && sec_va == 0x2000u && sec_sz == 0x800u);
    assert(!find_pe_section_in_image(pe, sizeof(pe), ".missing", sec_va, sec_sz));
    assert(!find_pe_section_in_image(pe, sizeof(pe), ".too_long_name", sec_va, sec_sz));

    // 2. find_unique_pattern_in_region: exact, wildcard, 0-hit, multi-hit, invalid-arg.
    uint8_t region[64]{};
    // Unique sequence at +10: 48 89 5C 24 08 57
    const uint8_t seq1[6] = {0x48u, 0x89u, 0x5Cu, 0x24u, 0x08u, 0x57u};
    std::memcpy(region + 10u, seq1, sizeof(seq1));
    // Duplicate sequence at +30 and +44: E8 11 22 33 44
    const uint8_t dup[5] = {0xE8u, 0x11u, 0x22u, 0x33u, 0x44u};
    std::memcpy(region + 30u, dup, sizeof(dup));
    std::memcpy(region + 44u, dup, sizeof(dup));

    uint32_t found_rva = 0xDEADu;
    assert(find_unique_pattern_in_region(region, sizeof(region), 0x1000u, seq1, nullptr, sizeof(seq1), &found_rva) == DT_MOD_OK);
    assert(found_rva == 0x100Au);

    const uint8_t masked_pat[6] = {0x48u, 0x00u, 0x5Cu, 0x24u, 0xFFu, 0x57u};
    const uint8_t mask[6] = {1u, 0u, 0xFFu, 1u, 0u, 1u};
    assert(find_unique_pattern_in_region(region, sizeof(region), 0x1000u, masked_pat, mask, sizeof(masked_pat), &found_rva) == DT_MOD_OK);
    assert(found_rva == 0x100Au);

    const uint8_t absent[4] = {0xDEu, 0xADu, 0xBEu, 0xEFu};
    assert(find_unique_pattern_in_region(region, sizeof(region), 0x1000u, absent, nullptr, sizeof(absent), &found_rva) == DT_MOD_ERR_BYTES_MISMATCH);
    assert(found_rva == 0u);

    assert(find_unique_pattern_in_region(region, sizeof(region), 0x1000u, dup, nullptr, sizeof(dup), &found_rva) == DT_MOD_ERR_CONFLICT);
    assert(found_rva == 0u);

    const uint8_t all_wild[3] = {0u, 0u, 0u};
    assert(find_unique_pattern_in_region(region, sizeof(region), 0x1000u, dup, all_wild, 3u, &found_rva) == DT_MOD_ERR_INVALID_ARG);
    assert(find_unique_pattern_in_region(region, sizeof(region), 0x1000u, dup, nullptr, 0u, &found_rva) == DT_MOD_ERR_INVALID_ARG);
    assert(find_unique_pattern_in_region(region, sizeof(region), 0x1000u, dup, nullptr, 5u, nullptr) == DT_MOD_ERR_INVALID_ARG);

    // 3. find_unique_rdata_string_xref: unique 48/4C LEA, suffix trap, 0-xref, multi-xref, dup string.
    uint8_t rdata[256]{};
    // Put "FooMirrors\0" at +4, "\0Mirrors\0" at +20, "\0UniqueR8\0" at +40,
    // "\0DupStr\0" twice at +60 and +80, "\0Orphan\0" at +100, "\0TwoXrefs\0" at +120.
    std::memcpy(rdata + 4u, "FooMirrors", 11u);
    std::memcpy(rdata + 20u, "Mirrors", 8u);
    std::memcpy(rdata + 40u, "UniqueR8", 9u);
    std::memcpy(rdata + 60u, "DupStr", 7u);
    std::memcpy(rdata + 80u, "DupStr", 7u);
    std::memcpy(rdata + 100u, "Orphan", 7u);
    std::memcpy(rdata + 120u, "TwoXrefs", 9u);

    uint8_t text[128]{};
    const uint32_t text_va = 0x1000u;
    const uint32_t rdata_va = 0x2000u;
    auto emit_lea = [&](size_t off, uint8_t rex, uint8_t modrm, uint32_t target_rva) {
        text[off + 0u] = rex;
        text[off + 1u] = 0x8Du;
        text[off + 2u] = modrm;
        const int32_t disp = static_cast<int32_t>(static_cast<int64_t>(target_rva) - static_cast<int64_t>(text_va + off + 7u));
        write_le32(text + off + 3u, static_cast<uint32_t>(disp));
    };
    // Non-RIP-relative decoy `48 8D 45 00` at +2
    text[2] = 0x48u; text[3] = 0x8Du; text[4] = 0x45u; text[5] = 0x00u;
    // Unique `lea rcx, [rip+disp]` -> "Mirrors" (0x2014) at +16
    emit_lea(16u, 0x48u, 0x0Du, rdata_va + 20u);
    // Unique `lea r8, [rip+disp]` -> "UniqueR8" (0x2028) at +32
    emit_lea(32u, 0x4Cu, 0x05u, rdata_va + 40u);
    // Two xrefs to "TwoXrefs" (0x2078) at +48 and +64
    emit_lea(48u, 0x48u, 0x15u, rdata_va + 120u);
    emit_lea(64u, 0x4Cu, 0x0Du, rdata_va + 120u);

    uint32_t ins_rva = 0u, str_rva = 0u;
    assert(find_unique_rdata_string_xref(text, sizeof(text), text_va, rdata, sizeof(rdata), rdata_va,
                                         "Mirrors", &ins_rva, &str_rva) == DT_MOD_OK);
    assert(ins_rva == text_va + 16u && str_rva == rdata_va + 20u);

    assert(find_unique_rdata_string_xref(text, sizeof(text), text_va, rdata, sizeof(rdata), rdata_va,
                                         "UniqueR8", &ins_rva, nullptr) == DT_MOD_OK);
    assert(ins_rva == text_va + 32u);

    // Duplicate string in .rdata -> DT_MOD_ERR_CONFLICT
    assert(find_unique_rdata_string_xref(text, sizeof(text), text_va, rdata, sizeof(rdata), rdata_va,
                                         "DupStr", &ins_rva, &str_rva) == DT_MOD_ERR_CONFLICT);
    // String with 0 xrefs -> DT_MOD_ERR_BYTES_MISMATCH
    assert(find_unique_rdata_string_xref(text, sizeof(text), text_va, rdata, sizeof(rdata), rdata_va,
                                         "Orphan", &ins_rva, &str_rva) == DT_MOD_ERR_BYTES_MISMATCH);
    // String with 2 xrefs -> DT_MOD_ERR_CONFLICT
    assert(find_unique_rdata_string_xref(text, sizeof(text), text_va, rdata, sizeof(rdata), rdata_va,
                                         "TwoXrefs", &ins_rva, &str_rva) == DT_MOD_ERR_CONFLICT);
    // Absent string -> DT_MOD_ERR_BYTES_MISMATCH
    assert(find_unique_rdata_string_xref(text, sizeof(text), text_va, rdata, sizeof(rdata), rdata_va,
                                         "NoSuchLiteral", &ins_rva, &str_rva) == DT_MOD_ERR_BYTES_MISMATCH);

    // 4. Embedded 12-hex commit ID extraction from .rdata.
    char commit[13]{};
    const uint8_t rdata_staging[] = "Close\0dirttown.log\0--version\0" "48a77946f76f\0" "0.2.0\0";
    assert(extract_embedded_commit_id(rdata_staging, sizeof(rdata_staging), commit));
    assert(cstr_eq(commit, "48a77946f76f"));

    const uint8_t rdata_pub[] = "--version\0" "9b728dc85f75\0" "0.1.0\0";
    assert(extract_embedded_commit_id(rdata_pub, sizeof(rdata_pub), commit));
    assert(cstr_eq(commit, "9b728dc85f75"));

    const uint8_t rdata_paren_fallback[] = "0.2.0\0 (\0" "abcdef012345\0)\0tail";
    assert(extract_embedded_commit_id(rdata_paren_fallback, sizeof(rdata_paren_fallback), commit));
    assert(cstr_eq(commit, "abcdef012345"));

    const uint8_t rdata_ambiguous[] = "\0--version\0" "111111111111\0--version\0" "222222222222\0";
    assert(!extract_embedded_commit_id(rdata_ambiguous, sizeof(rdata_ambiguous), commit));
    assert(commit[0] == '\0');

    const uint8_t rdata_bad_hex[] = "\0--version\0zzzzzzzzzzzz\0";
    assert(!extract_embedded_commit_id(rdata_bad_hex, sizeof(rdata_bad_hex), commit));
    assert(commit[0] == '\0');

    std::printf("[PASS] test_aob_pattern_string_xref_and_commit_id\n");
}

static void test_iat_mods_virtualization_and_pe64_patching() {
    // 1. Safe isolated relative directory normalization & rejection guards.
    char norm[kMaxIsolatedModsDir]{};
    assert(normalize_isolated_mods_dir("dt_loader_mods/componentopierce", norm, sizeof(norm)));
    assert(cstr_eq(norm, "dt_loader_mods/componentopierce"));
    assert(normalize_isolated_mods_dir("dt_loader_mods\\comp_1", norm, sizeof(norm)));
    assert(cstr_eq(norm, "dt_loader_mods/comp_1"));
    assert(is_safe_isolated_mods_dir("custom-loaders/a/b/c"));

    // Reject reserved roots, traversal, drive letters, leading/trailing slashes, device names, 15+ digits, >4 segs.
    assert(!is_safe_isolated_mods_dir(""));
    assert(!is_safe_isolated_mods_dir("mods"));
    assert(!is_safe_isolated_mods_dir("MODS/sub"));
    assert(!is_safe_isolated_mods_dir("dt_mods"));
    assert(!is_safe_isolated_mods_dir("dt_mods/sub"));
    assert(!is_safe_isolated_mods_dir("dt_overlays"));
    assert(!is_safe_isolated_mods_dir("/dt_loader_mods/a"));
    assert(!is_safe_isolated_mods_dir("dt_loader_mods/a/"));
    assert(!is_safe_isolated_mods_dir("dt_loader_mods/../other"));
    assert(!is_safe_isolated_mods_dir("C:/dt_loader_mods/a"));
    assert(!is_safe_isolated_mods_dir("dt_loader_mods/CON"));
    assert(!is_safe_isolated_mods_dir("dt_loader_mods/com1.txt"));
    assert(!is_safe_isolated_mods_dir("dt_loader_mods/76561198000000001"));
    assert(!is_safe_isolated_mods_dir("a/b/c/d/e"));

    // 2. TOML `[chainload_mods_dir]` parsing + preservation across ingame overrides.
    const char* toml =
        "[chainload]\n"
        "\"dt_chainload_comp.dll\" = true\n"
        "\"dt_chainload_veiled.dll\" = true\n"
        "\n"
        "[chainload_mods_dir]\n"
        "\"dt_chainload_comp.dll\" = \"dt_loader_mods/componentopierce\"\n"
        "\"dt_chainload_bad.dll\" = \"../escape\"\n"
        "\"dt_chainload_mods.dll\" = \"mods\"\n";
    ChainloadList cl{};
    cl.reset();
    parse_dt_mods_toml(toml, nullptr, 0u, &cl);
    assert(cl.count == 2u);
    assert(cl.isolated_count == 1u);
    assert(cl.find_isolated_mods_dir("DT_CHAINLOAD_COMP.DLL") != nullptr);
    assert(cstr_eq(cl.find_isolated_mods_dir("dt_chainload_comp.dll"), "dt_loader_mods/componentopierce"));
    assert(cl.find_isolated_mods_dir("dt_chainload_veiled.dll") == nullptr);
    assert(cl.find_isolated_mods_dir("dt_chainload_bad.dll") == nullptr);
    assert(cl.find_isolated_mods_dir("dt_chainload_mods.dll") == nullptr);

    // Base-hash-verified dt_mods.ingame.toml preserves desktop [chainload_mods_dir].
    const char* hash64 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const char* ingame =
        "# Base SHA-256: 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
        "[chainload]\n"
        "\"dt_chainload_veiled.dll\" = false\n";
    assert(parse_ingame_toml_chainload(ingame, hash64, cl));
    assert(cl.count == 1u);
    assert(cl.find_isolated_mods_dir("dt_chainload_comp.dll") != nullptr);

    // 3. Wide and narrow path rewriters (absolute, \\?\, \\?\UNC\, relative, mixed case/slash, boundaries).
    auto eq_w = [](const char16_t* a, const char16_t* b) -> bool {
        size_t i = 0u;
        while (a[i] || b[i]) {
            if (a[i] != b[i])
                return false;
            ++i;
        }
        return true;
    };
    const char16_t* gd_w = u"C:\\Games\\Dirt Town";
    const char16_t* tgt_w = u"dt_loader_mods\\comp";
    char16_t out_w[kVfsMaxPath]{};

    assert(rewrite_isolated_mods_path_w(u"C:\\Games\\Dirt Town\\mods\\foo\\mod.toml", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(eq_w(out_w, u"C:\\Games\\Dirt Town\\dt_loader_mods\\comp\\foo\\mod.toml"));

    assert(rewrite_isolated_mods_path_w(u"C:/games/dirt town/MODS", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(eq_w(out_w, u"C:/games/dirt town/dt_loader_mods\\comp"));

    assert(rewrite_isolated_mods_path_w(u"C:\\Games\\Dirt Town\\mods\\", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(eq_w(out_w, u"C:\\Games\\Dirt Town\\dt_loader_mods\\comp\\"));

    assert(rewrite_isolated_mods_path_w(u"\\\\?\\C:\\Games\\Dirt Town\\mods\\loadorder.toml", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(eq_w(out_w, u"\\\\?\\C:\\Games\\Dirt Town\\dt_loader_mods\\comp\\loadorder.toml"));

    const char16_t* unc_gd_w = u"\\\\filesrv\\share\\Dirt Town";
    assert(rewrite_isolated_mods_path_w(u"\\\\?\\UNC\\filesrv\\share\\Dirt Town\\mods\\pack\\a.dtenc", unc_gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(eq_w(out_w, u"\\\\?\\UNC\\filesrv\\share\\Dirt Town\\dt_loader_mods\\comp\\pack\\a.dtenc"));

    assert(rewrite_isolated_mods_path_w(u"mods\\foo.dll", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(eq_w(out_w, u"dt_loader_mods\\comp\\foo.dll"));

    assert(rewrite_isolated_mods_path_w(u".\\./MODS/bar", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(eq_w(out_w, u"dt_loader_mods\\comp/bar"));

    // Non-matching paths must NEVER rewrite.
    assert(!rewrite_isolated_mods_path_w(u"C:\\Games\\Dirt Town\\mods_backup\\a", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(!rewrite_isolated_mods_path_w(u"C:\\Games\\Dirt Town\\modsettings.toml", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(!rewrite_isolated_mods_path_w(u"C:\\Games\\Dirt Town\\data.pack", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(!rewrite_isolated_mods_path_w(u"C:\\Games\\Dirt Town\\dt_loader_mods\\comp\\a", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(!rewrite_isolated_mods_path_w(u"C:\\Other\\Dirt Town\\mods\\a", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(!rewrite_isolated_mods_path_w(u"mods_2\\a", gd_w, tgt_w, out_w, kVfsMaxPath));
    assert(!rewrite_isolated_mods_path_w(u"\\mods\\a", gd_w, tgt_w, out_w, kVfsMaxPath));

    // Tiny buffer overflow fails closed.
    char16_t tiny_w[12]{};
    assert(!rewrite_isolated_mods_path_w(u"C:\\Games\\Dirt Town\\mods\\foo", gd_w, tgt_w, tiny_w, 12u));
    assert(tiny_w[0] == 0);

    // Narrow path rewriter & child-path detection.
    char out_a[kVfsMaxPath]{};
    assert(rewrite_isolated_mods_path_a("C:\\Games\\Dirt Town\\mods\\sub\\x.dll", "C:\\Games\\Dirt Town", "dt_loader_mods\\comp", out_a, sizeof(out_a)));
    assert(cstr_eq(out_a, "C:\\Games\\Dirt Town\\dt_loader_mods\\comp\\sub\\x.dll"));
    assert(is_path_under_isolated_dir_w(u"C:\\Games\\Dirt Town\\dt_loader_mods\\comp\\sub\\x.dll", gd_w, tgt_w));
    assert(is_path_under_isolated_dir_w(u"\\\\?\\C:\\Games\\Dirt Town\\dt_loader_mods\\comp\\x.dll", gd_w, tgt_w));
    assert(is_path_under_isolated_dir_a("dt_loader_mods/comp/x.dll", "C:\\Games\\Dirt Town", "dt_loader_mods\\comp"));
    assert(!is_path_under_isolated_dir_w(u"C:\\Games\\Dirt Town\\dt_loader_mods\\comp_other\\x.dll", gd_w, tgt_w));
    assert(!is_path_under_isolated_dir_w(u"C:\\Windows\\System32\\kernel32.dll", gd_w, tgt_w));

    // 4. Synthetic PE32+ image IAT patching (KERNEL32 + api-ms-win-core-file + USER32 + ordinal + idempotency).
    auto put_le16 = [](uint8_t* p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFFu);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    };
    auto put_le64 = [](uint8_t* p, uint64_t v) {
        for (int b = 0; b < 8; ++b)
            p[b] = static_cast<uint8_t>((v >> (b * 8)) & 0xFFu);
    };
    alignas(16) uint8_t pe[0x2000]{};
    pe[0] = 'M'; pe[1] = 'Z';
    const uint32_t pe_off = 0x80u;
    write_le32(pe + 0x3Cu, pe_off);
    pe[pe_off] = 'P'; pe[pe_off + 1u] = 'E';
    put_le16(pe + pe_off + 4u, 0x8664u);
    uint8_t* opt = pe + pe_off + 24u;
    put_le16(opt, 0x020Bu);               // PE32+
    write_le32(opt + 56u, sizeof(pe));     // SizeOfImage
    write_le32(opt + 108u, 16u);           // NumberOfRvaAndSizes
    const uint32_t imp_rva = 0x400u;
    write_le32(opt + 112u + 8u, imp_rva);  // Import Directory RVA
    write_le32(opt + 112u + 12u, 80u);     // Import Directory Size (3 descriptors + terminator)

    // String pool starting at 0x800
    uint32_t sp = 0x800u;
    auto put_str = [&](const char* s) -> uint32_t {
        const uint32_t rva = sp;
        const size_t n = cstr_len(s) + 1u;
        std::memcpy(pe + sp, s, n);
        sp += static_cast<uint32_t>((n + 3u) & ~size_t{3u});
        return rva;
    };
    auto put_ibn = [&](const char* fn) -> uint32_t {
        const uint32_t rva = sp;
        put_le16(pe + sp, 0u);
        const size_t n = cstr_len(fn) + 1u;
        std::memcpy(pe + sp + 2u, fn, n);
        sp += static_cast<uint32_t>((n + 5u) & ~size_t{3u});
        return rva;
    };
    auto write_desc = [&](size_t idx, uint32_t ilt, uint32_t name, uint32_t iat) {
        uint8_t* d = pe + imp_rva + idx * 20u;
        write_le32(d + 0u, ilt);
        write_le32(d + 12u, name);
        write_le32(d + 16u, iat);
    };

    const uint32_t k32_name = put_str("KERNEL32.dll");
    const uint32_t api_name = put_str("api-ms-win-core-file-l1-1-0.dll");
    const uint32_t u32_name = put_str("USER32.dll");

    // Descriptor 0: KERNEL32.dll (CreateFileW, FindFirstFileExW, LoadLibraryW, GetTickCount64, ordinal @42)
    const uint32_t k32_ilt = 0x500u, k32_iat = 0x600u;
    write_desc(0u, k32_ilt, k32_name, k32_iat);
    uint64_t k32_ilts[6] = {
        put_ibn("CreateFileW"),
        put_ibn("FindFirstFileExW"),
        put_ibn("LoadLibraryW"),
        put_ibn("GetTickCount64"),
        (1ULL << 63) | 42ULL,
        0ULL,
    };
    uint64_t k32_iats[6] = { 0x1001ULL, 0x1002ULL, 0x1003ULL, 0x1004ULL, 0x1005ULL, 0ULL };
    for (size_t k = 0u; k < 6u; ++k) {
        put_le64(pe + k32_ilt + k * 8u, k32_ilts[k]);
        put_le64(pe + k32_iat + k * 8u, k32_iats[k]);
    }

    // Descriptor 1: api-ms-win-core-file-l1-1-0.dll (GetFileAttributesExW, CreateDirectoryW)
    const uint32_t api_ilt = 0x540u, api_iat = 0x640u;
    write_desc(1u, api_ilt, api_name, api_iat);
    uint64_t api_ilts[3] = { put_ibn("GetFileAttributesExW"), put_ibn("CreateDirectoryW"), 0ULL };
    uint64_t api_iats[3] = { 0x2001ULL, 0x2002ULL, 0ULL };
    for (size_t k = 0u; k < 3u; ++k) {
        put_le64(pe + api_ilt + k * 8u, api_ilts[k]);
        put_le64(pe + api_iat + k * 8u, api_iats[k]);
    }

    // Descriptor 2: USER32.dll (MessageBoxW — must be ignored)
    const uint32_t u32_ilt = 0x580u, u32_iat = 0x680u;
    write_desc(2u, u32_ilt, u32_name, u32_iat);
    put_le64(pe + u32_ilt, put_ibn("MessageBoxW"));
    put_le64(pe + u32_iat, 0x3001ULL);

    static uint8_t fake_thunks[kVfsApiCount]{};
    void* captured_orig[kVfsApiCount]{};
    auto resolve_fn = [&](VfsApiId id) -> void* { return &fake_thunks[static_cast<size_t>(id)]; };
    auto is_own_fn = [&](const void* p) -> bool {
        return p >= &fake_thunks[0] && p < &fake_thunks[kVfsApiCount];
    };
    auto write_fn = [&](VfsApiId id, void** slot, void* cur, void* thunk) -> bool {
        captured_orig[static_cast<size_t>(id)] = cur;
        *slot = thunk;
        return true;
    };

    const size_t n1 = patch_pe64_iat_for_vfs(pe, sizeof(pe), resolve_fn, is_own_fn, write_fn);
    assert(n1 == 5u);
    assert(captured_orig[static_cast<size_t>(VfsApiId::CreateFileW)] == reinterpret_cast<void*>(uintptr_t{0x1001}));
    assert(captured_orig[static_cast<size_t>(VfsApiId::FindFirstFileExW)] == reinterpret_cast<void*>(uintptr_t{0x1002}));
    assert(captured_orig[static_cast<size_t>(VfsApiId::LoadLibraryW)] == reinterpret_cast<void*>(uintptr_t{0x1003}));
    assert(captured_orig[static_cast<size_t>(VfsApiId::GetFileAttributesExW)] == reinterpret_cast<void*>(uintptr_t{0x2001}));
    assert(captured_orig[static_cast<size_t>(VfsApiId::CreateDirectoryW)] == reinterpret_cast<void*>(uintptr_t{0x2002}));
    // Untouched entries remain intact.
    assert(read_le64(pe + k32_iat + 3u * 8u) == 0x1004ULL);
    assert(read_le64(pe + k32_iat + 4u * 8u) == 0x1005ULL);
    assert(read_le64(pe + u32_iat) == 0x3001ULL);

    // Second pass is strictly idempotent (returns 0, never overwrites captured origs with thunks).
    const size_t n2 = patch_pe64_iat_for_vfs(pe, sizeof(pe), resolve_fn, is_own_fn, write_fn);
    assert(n2 == 0u);

    // Truncated / malformed PE fails closed.
    uint8_t bad_pe[64]{'M', 'Z'};
    assert(patch_pe64_iat_for_vfs(bad_pe, sizeof(bad_pe), resolve_fn, is_own_fn, write_fn) == 0u);

    // 5. Diagnostics report exposes relative `iat_mods_dir` and `iat_slots` without PII.
    ChainloadEntry ce{};
    size_t ce_count = 0u;
    upsert_chainload_entry(&ce, ce_count, "dt_chainload_comp.dll", true, false, ChainloadEntryStatus::Loaded, "Loaded (IAT isolated)", 1u);
    set_chainload_entry_isolation(&ce, ce_count, "dt_chainload_comp.dll", "dt_loader_mods/componentopierce", 5u);
    DiagnosticsSnapshot snap{};
    snap.host_version = kHostVersion;
    snap.build_id = "27184849";
    snap.exe_sha256 = kStockBuild27184849Sha;
    snap.exe_commit_id = "9b728dc85f75";
    snap.chainloads = &ce;
    snap.chainload_count = ce_count;
    char diag[4096]{};
    assert(format_diagnostics_report(snap, diag, sizeof(diag)) > 0u);
    assert(cstr_contains_ci(diag, "iat_mods_dir=dt_loader_mods/componentopierce"));
    assert(cstr_contains_ci(diag, "iat_slots=5"));

    std::printf("[PASS] test_iat_mods_virtualization_and_pe64_patching\n");
}

static void test_render_translation() {
    struct Profile { uint32_t stock_render, render_sites[4]; };
    Profile profiles[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        profiles[i].stock_render = 100 + i;
        for (uint32_t j = 0; j < 4; ++j)
            profiles[i].render_sites[j] = i * 10 + j + 1;
    }
    uint32_t site, target;
    for (auto& from : profiles) for (auto& to : profiles) for (uint32_t j = 0; j < 4; ++j) {
        assert(translate_ui_render_call(&from, &to, from.render_sites[j], from.stock_render,
                                        &site, &target) == DT_MOD_OK);
        assert(site == to.render_sites[j] && target == to.stock_render);
    }
    auto reject = [&](const Profile* from, const Profile* to, uint32_t caller, uint32_t fn, uint32_t rc) {
        site = target = 99;
        assert(translate_ui_render_call(from, to, caller, fn, &site, &target) == rc);
        assert(site == 0 && target == 0);
    };
    reject(nullptr, profiles, 1, 100, DT_MOD_ERR_UNSUPPORTED_BUILD);
    reject(profiles, nullptr, 1, 100, DT_MOD_ERR_UNSUPPORTED_BUILD);
    reject(profiles, profiles, 1, 101, DT_MOD_ERR_BYTES_MISMATCH);
    reject(profiles, profiles, 5, 100, DT_MOD_ERR_BYTES_MISMATCH);
    assert(translate_ui_render_call(profiles, profiles, 1, 100, &site, &site) == DT_MOD_ERR_INVALID_ARG);
    profiles[0].render_sites[1] = 1;
    reject(profiles, profiles+1, 1, 100, DT_MOD_ERR_CONFLICT);
    reject(profiles+1, profiles, 11, 101, DT_MOD_ERR_CONFLICT);
    DtHostApi old{};
    old.struct_size = offsetof(DtHostApi, translate_ui_render_call);
    const DtHostApi* api = &old;
    assert(DT_HOST_HAS_FIELD(api, find_rdata_string_xref) && !DT_HOST_HAS_FIELD(api, translate_ui_render_call));
}

static void test_missing_provider_ui_notices() {
    assert(should_show_missing_provider_graphics_row("dlss"));
    assert(should_show_missing_provider_graphics_row("DLSS"));
    assert(should_show_missing_provider_graphics_row("fsr"));
    assert(!should_show_missing_provider_graphics_row("outlines"));
    assert(!should_show_missing_provider_graphics_row(nullptr));

    DiscoveredPlugin p{};
    cstr_copy(p.id, sizeof(p.id), "dlss");
    cstr_copy(p.name, sizeof(p.name), "Dirt Town DLSS & DLAA");
    cstr_copy(p.skip_detail, sizeof(p.skip_detail), "nvngx_dlss.dll");
    p.root = PluginRoot::Mods;

    char ms_notice[256]{};
    format_missing_provider_mod_settings_notice(p, ms_notice, sizeof(ms_notice));
    assert(cstr_eq(ms_notice, "Missing nvngx_dlss.dll - place beside dirttown.exe or in mods/dlss/ and restart."));

    p.root = PluginRoot::DtMods;
    format_missing_provider_mod_settings_notice(p, ms_notice, sizeof(ms_notice));
    assert(cstr_eq(ms_notice, "Missing nvngx_dlss.dll - place beside dirttown.exe or in dt_mods/dlss/ and restart."));

    char gfx_hint[192]{};
    format_missing_provider_graphics_hint(p, gfx_hint, sizeof(gfx_hint));
    assert(cstr_eq(gfx_hint, "Missing nvngx_dlss.dll (place beside dirttown.exe or in mod folder)"));

    // Bounded truncation safety
    char tiny[24]{};
    format_missing_provider_mod_settings_notice(p, tiny, sizeof(tiny));
    assert(cstr_len(tiny) == sizeof(tiny) - 1u);
    std::printf("[PASS] test_missing_provider_ui_notices\n");
}

int main() {
    test_render_translation();
    test_missing_provider_ui_notices();
    test_json_scoped_manifest_parsing();
    test_build_requirements();
    test_versioned_requires_manifest();
    test_versioned_dependency_planning_and_choices();
    test_declared_service_manifest();
    test_declared_service_planning_and_runtime();
    test_toml_and_int_overflow_safety();
    test_conflicts_toposort_and_cycles();
    test_integrated_tow_conflict_and_fallback();
    test_distinct_choice_validation_codes();
    test_hook_overlap_and_transaction_rollback();
    test_service_registry_and_rollback();
    test_soft_recommended_ordering();
    test_chainload_toml_parsing_and_safety();
    test_dual_root_discovery_and_paths();
    test_avatar_crash_filter();
    test_unknown_build_survival();
    test_chainload_forwarding_resolution();
    test_mod_status_provider_checks_and_large_manifest();
    test_validate_mod_choices_ex_and_patch_overlap();
    test_paper_button_call_contract();
    test_mod_hover_keeps_pager_position();
    test_pause_panel_lifetime();
    test_mod_settings_pagination();
    test_exe_hash_cache_and_pe_invalidation();
    test_own_host_signature_and_instance_event_name();
    test_chainload_autodiscover_dual_abi_and_external_call_gate();
    test_ui_config_hotkeys_and_ingame_control_supersession();
    test_multiplayer_scope_coop_summary_and_filtering();
    test_resolve_missing_dependencies_atomic();
    test_ingame_toml_roundtrip_chainload_and_stale_hash();
    test_diagnostics_report_completeness_and_privacy();
    test_scaled_capacity_16_chainloads_and_256_mods();
    test_aob_pattern_string_xref_and_commit_id();
    test_iat_mods_virtualization_and_pe64_patching();
    std::printf("ALL HOST CORE TESTS PASSED!\n");
    return 0;
}
