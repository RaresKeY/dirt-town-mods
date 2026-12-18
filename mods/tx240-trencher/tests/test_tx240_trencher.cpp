/* Dirt Town STRATA TX240 Tracked Rock Trencher — Host ASan+UBSan Verification Suite
 *
 * Exercises the complete TX240 blueprint, analytic coaxial boom hydraulics, all 4 SplineLoopDef
 * closed belts (tracks, cutter chain, cross-conveyor), 7-sample rock-chain terrain excavation and
 * reversible ballistic spoil windrow discharge, 24-tonne tracked physics stability, Drive_Dozer
 * seat pose & full-sweep joystick/pedal IK, 3-camera axis sign parity, TX240 input mapping,
 * vanilla cream-paper HUD view model, and real 14-WAV TX240 spatial SFX + TOML config loading.
 */

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "../../vehicle-framework/src/vf_camera.h"
#include "../../vehicle-framework/src/vf_hud.h"
#include "../../vehicle-framework/src/vf_input_map.h"
#include "../../vehicle-framework/src/vf_seat_pose.h"
#include "../../vehicle-framework/src/vf_sfx_bank.h"
#include "../../vehicle-framework/src/vf_sfx_mixer.h"
#include "../../vehicle-framework/src/vf_world.h"

namespace {

using dt_vf::kGroundMaterialSlots;

float flat_terrain(double, double, float, void*) { return 0.0f; }
float uphill_terrain(double, double z, float, void*) { return static_cast<float>(z) * 0.28f; } // ~15.6 deg uphill climb
float deep_water(double, double, float, void*) { return -50.0f; }

struct MockTrenchWorld {
    uint32_t material_id = 12u;   // Default real Dirt Town dirt (mat_id 12)
    float cut_pa = 100000.0f;
    uint32_t second_material_id = kGroundMaterialSlots;
    uint32_t carved_material_override = kGroundMaterialSlots;
    float second_cut_pa = 60000.0f;
    bool material_available = true;
    bool terrain_locked = false;
    bool grains_saturated = false;
    uint32_t dig_calls = 0u;
    float total_carved_m3 = 0.0f;
    uint32_t spawned_grains = 0u;
    float sum_spawn_x = 0.0f;
    float sum_spawn_y = 0.0f;
    float sum_spawn_vx = 0.0f;
    float sum_spawn_vy = 0.0f;
    float min_spawn_vy = 1e9f;
    uint32_t deposit_calls = 0u;
    float total_deposited_m3 = 0.0f;
    double last_deposit_x = 0.0;
    float carved_by_mat_m3[kGroundMaterialSlots]{};
    float deposited_by_mat_m3[kGroundMaterialSlots]{};
    uint32_t grains_by_mat[kGroundMaterialSlots]{};

    uint32_t material_at(double z) const {
        return second_material_id < kGroundMaterialSlots && z < -4.5 ? second_material_id : material_id;
    }
};

float mock_dig_cb(double, double z, float target_y, float radius_m, uint32_t* out_mat, void* ud) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    const uint32_t mat = mw->carved_material_override < kGroundMaterialSlots
        ? mw->carved_material_override : mw->material_at(z);
    if (out_mat) *out_mat = mat;
    if (mw->terrain_locked) return 0.0f;
    if (target_y >= 0.0f) return 0.0f;
    const float depth = -target_y;
    const float vol = depth * (3.14159f * radius_m * radius_m) * 0.65f;
    ++mw->dig_calls;
    mw->total_carved_m3 += vol;
    assert(mat < kGroundMaterialSlots);
    mw->carved_by_mat_m3[mat] += vol;
    return vol;
}

bool mock_mat_query_cb(double, double z, uint32_t* out_mat, float* out_pa, void* ud) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    const uint32_t mat = mw->material_at(z);
    if (out_mat) *out_mat = mat;
    if (out_pa) *out_pa = mat == mw->material_id ? mw->cut_pa : mw->second_cut_pa;
    return mw->material_available;
}

bool mock_grain_spawn_cb(void* ud, const float pos[3], const float vel[3], uint32_t mat) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    if (mw->grains_saturated) return false;
    assert(std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]));
    assert(std::isfinite(vel[0]) && std::isfinite(vel[1]) && std::isfinite(vel[2]));
    assert(mat < kGroundMaterialSlots);
    ++mw->grains_by_mat[mat];
    ++mw->spawned_grains;
    mw->sum_spawn_x += pos[0];
    mw->sum_spawn_y += pos[1];
    mw->sum_spawn_vx += vel[0];
    mw->sum_spawn_vy += vel[1];
    if (vel[1] < mw->min_spawn_vy) mw->min_spawn_vy = vel[1];
    return true;
}

void mock_deposit_cb(double x, double, float, uint32_t mat, float vol_m3, void* ud) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    ++mw->deposit_calls;
    assert(mat < kGroundMaterialSlots);
    assert(vol_m3 >= 0.003f);
    mw->deposited_by_mat_m3[mat] += vol_m3;
    mw->total_deposited_m3 += vol_m3;
    mw->last_deposit_x = x;
}

std::string resolve_tx240_dir() {
    const char* candidates[] = {
        "mods/tx240-trencher",
        "../",
        ".",
    };
    for (const char* c : candidates) {
        std::string p = std::string(c) + "/assets/audio/tx240_audio.toml";
        std::ifstream f(p, std::ios::binary);
        if (f.good()) return std::string(c);
    }
    return "mods/tx240-trencher";
}

struct FileLoadCtx {
    std::string base_dir;
};

void* host_load_sfx(const char* rel_path, size_t* out_size, void* ud) {
    auto* ctx = static_cast<FileLoadCtx*>(ud);
    const std::string full = ctx->base_dir + "/" + rel_path;
    std::ifstream f(full, std::ios::binary | std::ios::ate);
    if (!f.good()) return nullptr;
    const std::streamsize sz = f.tellg();
    if (sz <= 0) return nullptr;
    f.seekg(0, std::ios::beg);
    void* buf = std::malloc(static_cast<size_t>(sz));
    if (!buf) return nullptr;
    if (!f.read(static_cast<char*>(buf), sz)) {
        std::free(buf);
        return nullptr;
    }
    if (out_size) *out_size = static_cast<size_t>(sz);
    return buf;
}

void host_free_sfx(void* ptr, void*) { std::free(ptr); }

} // namespace

int main() {
    using namespace dt_vf;

    // 1) Blueprint structure & v2 invariant verification (47-part DAG, cameras, unstoppable tracked specs)
    static VehicleFrameworkWorld world{};
    world.init_defaults();
    const int32_t bp_idx = world.find_blueprint_index("dt_trencher_tx240");
    assert(bp_idx >= 0);
    const VehicleBlueprint& bp = world.blueprints[bp_idx];
    assert(VehicleFrameworkWorld::validate_blueprint(bp));
    assert(bp.arrangement.part_count == tx240_cfg::kPartCount);
    assert(bp.arrangement.part_count == 47u);
    assert(cstr_eq(bp.arrangement.parts[tx240_cfg::kPartLiftCylBarrelL].name, "lift_cyl_barrel_l"));
    assert(cstr_eq(bp.arrangement.parts[tx240_cfg::kPartLiftCylRodL].name, "lift_cyl_rod_l"));
    assert(cstr_eq(bp.arrangement.parts[tx240_cfg::kPartLiftCylBarrelR].name, "lift_cyl_barrel_r"));
    assert(cstr_eq(bp.arrangement.parts[tx240_cfg::kPartLiftCylRodR].name, "lift_cyl_rod_r"));
    assert(cstr_eq(bp.arrangement.parts[tx240_cfg::kPartCrumberArm].name, "crumber_arm"));
    assert(bp.arrangement.parts[tx240_cfg::kPartCrumberArm].parent_idx == static_cast<int32_t>(tx240_cfg::kPartBoomAssembly));
    assert(bp.undercarriage.locomotion_kind == DT_VF_LOCO_TRACKED);
    assert(std::fabs(bp.undercarriage.mass_kg - 24000.0f) < 1.0f);
    assert(std::fabs(bp.undercarriage.com_local.y - 0.80f) < 1e-4f);
    assert(std::fabs(bp.undercarriage.com_local.z - 0.20f) < 1e-4f);
    assert(std::fabs(bp.undercarriage.drive_force_n - 380000.0f) < 1.0f);
    assert(std::fabs(bp.undercarriage.brake_force_n - 280000.0f) < 1.0f);
    assert(std::fabs(bp.undercarriage.power_kw - 225.0f) < 0.1f);
    assert(std::fabs(bp.undercarriage.max_speed_mps - 2.85f) < 1e-4f);
    assert(std::fabs(bp.undercarriage.max_reverse_mps - 2.45f) < 1e-4f);
    assert(std::fabs(bp.undercarriage.pivot_turn_rate_rad - 0.68f) < 1e-4f);
    assert(std::fabs(bp.stock_undercarriage.pivot_turn_rate_rad - 0.68f) < 1e-4f);
    assert(std::fabs(bp.anim_rig.actuators[0].max_rate_per_s - 0.56f) < 1e-4f);
    assert(bp.default_contact_kind == DT_ENG_CONTACT_STEEL_TRACKS);
    assert(bp.collision.probe_count == 10u); // 5x2 full-span idler-to-sprocket track probes (+/-1.440 m)
    {
        float sum_k = 0.0f, sum_kz = 0.0f;
        for (uint32_t pi = 0u; pi < 5u; ++pi) {
            const auto& pl = bp.collision.probes[pi * 2u + 0u];
            const auto& pr = bp.collision.probes[pi * 2u + 1u];
            assert(std::fabs(pl.local_pos.x - tx240_cfg::kTrackHalfSpanX) < 1e-4f);
            assert(std::fabs(pr.local_pos.x + tx240_cfg::kTrackHalfSpanX) < 1e-4f);
            assert(std::fabs(pl.local_pos.z - tx240_cfg::kTrackProbeZ[pi]) < 1e-4f);
            assert(std::fabs(pr.local_pos.z - tx240_cfg::kTrackProbeZ[pi]) < 1e-4f);
            sum_k += pl.spring_k + pr.spring_k;
            sum_kz += pl.spring_k * pl.local_pos.z + pr.spring_k * pr.local_pos.z;
        }
        assert(std::fabs(sum_k - 3924000.0f) < 1.0f);
        assert(std::fabs((sum_kz / sum_k) - bp.undercarriage.com_local.z) < 1e-3f);
    }
    assert(std::fabs(bp.idle_rpm - 820.0f) < 1e-3f);
    assert(std::fabs(bp.redline_rpm - 2200.0f) < 1e-3f);
    assert(std::fabs(bp.speed_ranges.smart_creep_min_scale - 0.32f) < 1e-4f);
    assert(std::fabs(bp.speed_ranges.smart_creep_load_start - 0.25f) < 1e-4f);
    assert(std::fabs(bp.powertrain_audio.idle_rpm - 820.0f) < 1e-3f);
    assert(std::fabs(bp.powertrain_audio.engage_rpm - 1520.0f) < 1e-3f);
    assert(std::fabs(bp.powertrain_audio.load_rpm_surge - 580.0f) < 1e-3f);
    assert(std::fabs(bp.powertrain_audio.redline_rpm - 2200.0f) < 1e-3f);
    assert(std::fabs(bp.powertrain_audio.max_boost_psi - 24.0f) < 1e-3f);
    assert(bp.collision.flood_box.enabled);
    assert(bp.hooks.hook_count == 4u);
    assert(bp.paint.area_count == 5u);
    assert(bp.arrangement.camera_count == 3u);
    assert(cstr_eq(bp.arrangement.cameras[0].name, "chase"));
    assert(std::fabs(bp.arrangement.cameras[0].chase_dist_m - 11.4f) < 1e-3f);
    assert(std::fabs(bp.arrangement.cameras[0].chase_height_m - 4.6f) < 1e-3f);
    assert(std::fabs(bp.arrangement.cameras[0].fov_deg - 68.0f) < 1e-3f);
    assert(cstr_eq(bp.arrangement.cameras[1].name, "cab"));
    assert(std::fabs(bp.arrangement.cameras[1].fov_deg - 80.0f) < 1e-3f);
    assert(cstr_eq(bp.arrangement.cameras[2].name, "trench_work"));
    assert(bp.arrangement.seat_count == 1u);
    assert(bp.arrangement.seats[0].hide_head_only_in_cab == 1u);
    assert(bp.anim_rig.actuator_count == 6u);
    assert(bp.anim_rig.spline_loop_count == 4u);

    // 2) Twin L/R Coaxial boom lift cylinders (-62 deg .. +16 deg) + crumber auto-deploy & B fold!
    ArrangementPose pose{};
    pose.reset(bp.arrangement);
    VehicleOperatorState op{};
    op.reset_defaults();
    for (int deg = -62; deg <= 16; deg += 2) {
        const float pitch = static_cast<float>(deg) * kDegToRad;
        const Tx240HydraulicPose hyd = solve_tx240_hydraulics(pitch);
        assert(isfinite_f(hyd.lift_barrel_rx_rad));
        assert(isfinite_f(hyd.lift_rod_local_rx_rad));
        assert(hyd.lift_cyl_len_m > 1.50f && hyd.lift_cyl_len_m < 2.50f);
        assert(hyd.rod_overlap_m > 0.35f); // Strictly zero pull-out across full -62..+16 deg arc!

        pose.local_delta[tx240_cfg::kPartBoomAssembly].rot = quat_from_axis_angle({1.0f, 0.0f, 0.0f}, pitch - tx240_cfg::kBoomRestPitchRad);
        apply_tx240_articulation_pose(bp.arrangement, pitch, op, pose);

        // Verify BOTH Left (p27/p28) AND Right (p44/p45) coaxial lift cylinders!
        const Vec3 bl_pos = pose.model_space[tx240_cfg::kPartLiftCylBarrelL].pos;
        const Vec3 rl_pos = pose.model_space[tx240_cfg::kPartLiftCylRodL].pos;
        const Vec3 br_pos = pose.model_space[tx240_cfg::kPartLiftCylBarrelR].pos;
        const Vec3 rr_pos = pose.model_space[tx240_cfg::kPartLiftCylRodR].pos;
        assert(std::fabs(bl_pos.x - 0.560f) < 1e-4f && std::fabs(rl_pos.x - 0.560f) < 1e-4f);
        assert(std::fabs(br_pos.x + 0.560f) < 1e-4f && std::fabs(rr_pos.x + 0.560f) < 1e-4f);

        const Vec3 span_l = rl_pos - bl_pos;
        const Vec3 span_r = rr_pos - br_pos;
        assert(std::fabs(length(span_l) - hyd.lift_cyl_len_m) < 1e-3f);
        assert(std::fabs(length(span_r) - hyd.lift_cyl_len_m) < 1e-3f);

        const Vec3 rest_dir_l = normalize_or(
            (tx240_cfg::kBoomPivot + tx240_cfg::kLiftCylRodInBoomL) - tx240_cfg::kLiftCylBarrelPivotL);
        const Vec3 rest_dir_r = normalize_or(
            (tx240_cfg::kBoomPivot + tx240_cfg::kLiftCylRodInBoomR) - tx240_cfg::kLiftCylBarrelPivotR);
        assert(dot(normalize_or(pose.dir_in_vehicle_space(tx240_cfg::kPartLiftCylBarrelL, rest_dir_l)), normalize_or(span_l)) > 0.9999f);
        assert(dot(normalize_or(pose.dir_in_vehicle_space(tx240_cfg::kPartLiftCylRodL,    rest_dir_l)), normalize_or(span_l)) > 0.9999f);
        assert(dot(normalize_or(pose.dir_in_vehicle_space(tx240_cfg::kPartLiftCylBarrelR, rest_dir_r)), normalize_or(span_r)) > 0.9999f);
        assert(dot(normalize_or(pose.dir_in_vehicle_space(tx240_cfg::kPartLiftCylRodR,    rest_dir_r)), normalize_or(span_r)) > 0.9999f);

        // Verify crumber auto-deploy profile: 0 deg when >= -18 deg, smoothly deploys to -42 deg when <= -46 deg
        const float cr_tgt = compute_tx240_crumber_target_rad(pitch, 0u);
        if (deg >= -18) assert(std::fabs(cr_tgt) < 1e-5f);
        if (deg <= -46) assert(std::fabs(cr_tgt - tx240_cfg::kCrumberDeployRad) < 1e-4f);
        assert(compute_tx240_crumber_target_rad(pitch, 1u) == 0.0f); // Manual B stow folds crumber to 0 deg!
    }
    // Verify default +4 deg boom pitch gives massive ground clearance (> 1.75 m under tip idler chain!)
    {
        pose.reset(bp.arrangement);
        const float def_p = tx240_cfg::kBoomPitchDefaultRad;
        pose.local_delta[tx240_cfg::kPartBoomAssembly].rot = quat_from_axis_angle({1.0f, 0.0f, 0.0f}, def_p);
        apply_tx240_articulation_pose(bp.arrangement, def_p, op, pose);
        const Vec3 tip_bot = pose.point_in_vehicle_space(
            tx240_cfg::kPartBoomAssembly,
            tx240_cfg::kBoomTipIdlerLocal + Vec3{0.0f, -tx240_cfg::kChainPitchRadius, 0.0f});
        assert(tip_bot.y > 1.70f);
    }

    // 3) All 4 SplineLoopDef closed belts: counts, outward normals, travel direction, & far-LOD thinning
    {
        const uint32_t expected_cnt[4] = {54u, 54u, 72u, 34u};
        for (uint32_t li = 0u; li < 4u; ++li) {
            const auto& sl = bp.anim_rig.spline_loops[li];
            assert(sl.enabled == 1u);
            assert(sl.instance_count == expected_cnt[li]);
            assert(sl.path.total_length > 5.0f && sl.path.total_length < 15.0f);
            assert(bp.anim_rig.is_spline_loop_template(sl.template_part_idx));

            // Compute loop 2D center to verify outward (+Y) normal points strictly away from interior!
            float cu = 0.0f, cv = 0.0f;
            for (uint32_t p = 0u; p < sl.path.point_count; ++p) {
                cu += sl.path.z[p];
                cv += sl.path.y[p];
            }
            cu /= static_cast<float>(sl.path.point_count);
            cv /= static_cast<float>(sl.path.point_count);

            for (uint32_t k = 0u; k < sl.instance_count; ++k) {
                const Transform xf = sl.sample_instance_local(k, 0.37f);
                assert(isfinite_f(xf.pos.x) && isfinite_f(xf.pos.y) && isfinite_f(xf.pos.z));
                const Vec3 out_n = quat_rotate(xf.rot, {0.0f, 1.0f, 0.0f});
                if (sl.axis_mode == SplineLoopAxisMode::XY_RollZ) {
                    // Raised S-curve v2 conveyor (+/-2.05 m span, +/-0.68 m knee, y=0.005..0.340 midline)
                    if (xf.pos.x > 2.05f) assert(out_n.x > 0.10f);
                    else if (xf.pos.x < -2.05f) assert(out_n.x < -0.10f);
                    else {
                        const float mid_y = (absf(xf.pos.x) > 0.68f)
                            ? lerpf(0.005f, 0.340f, (absf(xf.pos.x) - 0.68f) / 1.37f)
                            : 0.005f;
                        assert((xf.pos.y - mid_y) * out_n.y > 0.01f);
                    }
                } else {
                    const float radial = (xf.pos.z - cu) * out_n.z + (xf.pos.y - cv) * out_n.y;
                    assert(radial > 0.01f);
                }
            }
            // Far-LOD thinning (step = 2) halves draw count cleanly
            uint32_t lod_draws = 0u;
            for (uint32_t k = 0u; k < sl.instance_count; k += 2u) {
                const Transform xf = sl.sample_instance_local(k, 1.25f);
                assert(isfinite_f(xf.pos.y));
                ++lod_draws;
            }
            assert(lod_draws == sl.instance_count / 2u);
        }

        // Verify track top run moves +Z as travel increases (so bottom ground shoes move -Z = zero slip!)
        const auto& trk_l = bp.anim_rig.spline_loops[0];
        const float top_s = trk_l.path.total_length - 0.50f;
        const Transform t0 = trk_l.sample_instance_local(0u, top_s);
        const Transform t1 = trk_l.sample_instance_local(0u, top_s + 0.10f);
        assert(t0.pos.y > tx240_cfg::kTrackHubY + 0.30f);
        assert(t1.pos.z > t0.pos.z + 0.05f);

        // Verify conveyor top run moves +X (Left) as conveyor_dist_m increases!
        const auto& conv = bp.anim_rig.spline_loops[3];
        const float ctop_s = 1.90f; // Center flat section of top run (-0.68 .. +0.68, y = +0.105)
        const Transform c0 = conv.sample_instance_local(0u, ctop_s);
        const Transform c1 = conv.sample_instance_local(0u, ctop_s + 0.10f);
        assert(c0.pos.y > 0.09f);
        assert(c1.pos.x > c0.pos.x + 0.05f);
    }

    // 4) Real Dirt Town materials.toml IDs (0..17), 7-sample trenching, & rooster-tail spoil arc (vy > 0!)
    {
        // 4.0 Exhaustive materials.toml ID verification (0..17 + custom 5-bit IDs up to 31)
        const uint32_t soil_ids[] = {0u, 1u, 2u, 5u, 7u, 9u, 10u, 11u, 12u, 14u, 15u, 16u, 17u};
        for (uint32_t sid : soil_ids) {
            bool is_rock = true;
            const float rate = tx240_rock_chain_cut_rate(sid, -1.0f, &is_rock);
            assert(!is_rock);
            assert(rate >= 0.80f && rate <= 1.35f);
        }
        for (uint32_t rid : {4u, 6u, 13u}) {
            bool is_rock = false;
            const float rate = tx240_rock_chain_cut_rate(rid, -1.0f, &is_rock);
            assert(is_rock);
            assert(std::fabs(rate - 0.35f) < 1e-4f);
        }
        for (uint32_t bad : {3u, 8u}) {
            bool is_rock = true;
            const float rate = tx240_rock_chain_cut_rate(bad, -1.0f, &is_rock);
            assert(!is_rock);
            assert(rate == 0.0f);
        }
        assert(tx240_rock_chain_cut_rate(12u, 9000000.0f, nullptr) == 0.0f); // Explicit >= 8 MPa slab refused!
        assert(tx240_rock_chain_cut_rate(20u, -1.0f, nullptr) >= 0.80f);     // 5-bit IDs 18..31 handled cleanly!
        assert(tx240_rock_chain_cut_rate(32u, -1.0f, nullptr) == 0.0f);

        pose.reset(bp.arrangement);
        const float deep_pitch = -48.0f * kDegToRad;
        pose.local_delta[tx240_cfg::kPartBoomAssembly].rot = quat_from_axis_angle({1.0f, 0.0f, 0.0f}, deep_pitch - tx240_cfg::kBoomRestPitchRad);
        apply_tx240_articulation_pose(bp.arrangement, deep_pitch, op, pose);

        // 4a. Real Dirt Town dirt (mat 12) + grass/duff (mat 9) + topsoil (mat 10) + moraine (mat 11) + Left (+X) rooster-tail arc!
        MockTrenchWorld mw{};
        mw.material_id = 9u; // Duff / grass — MUST cut at full soil rate!
        mw.cut_pa = 60000.0f;
        TrencherState tr{};
        tr.reset_defaults();
        tr.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
        tr.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
        tr.conveyor_dir = 1; // Left (+X)
        tr.conveyor_speed_mps = tx240_cfg::kConveyorSpeedMps;

        bool saw_thud = false;
        for (int step = 0; step < 30; ++step) {
            const TrencherStepResult res = step_tx240_trenching(
                bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.55f}, false, 1.0f / 60.0f,
                &flat_terrain, nullptr, &mock_dig_cb, &mw, &mock_grain_spawn_cb, &mw,
                &mock_deposit_cb, &mw, &mock_mat_query_cb, &mw, tr
            );
            if (res.boom_ground_thud) saw_thud = true;
        }
        assert(saw_thud);
        assert(!tr.sawing_rock);
        assert(tr.live_trench_depth_m > 1.2f);
        assert(mw.total_carved_m3 > 0.12f);
        assert(mw.spawned_grains > 60u);
        assert((mw.sum_spawn_x / static_cast<float>(mw.spawned_grains)) > 2.00f);  // Elevated +2.15 m chute!
        assert((mw.sum_spawn_y / static_cast<float>(mw.spawned_grains)) > 1.90f);  // Elevated ~2.05 m chute!
        assert((mw.sum_spawn_vx / static_cast<float>(mw.spawned_grains)) > 2.40f); // Fast 3.1 m/s outward throw!
        assert((mw.sum_spawn_vy / static_cast<float>(mw.spawned_grains)) > 0.50f); // Upward rooster-tail arc!
        assert(mw.min_spawn_vy > 0.15f);                                           // Every grain launches UP (vy > 0)!
        assert(tr.cut_load_norm > 0.25f);
        assert(tr.dig_drag_n > 2000.0f && tr.dig_drag_n <= tx240_cfg::kOperatingMassKg * 9.81f * 0.325f);
        assert(tr.yaw_wall_damp_nm_per_rad > 10000.0f);

        // 4b. Reversible Right (-X) rooster-tail conveyor discharge on topsoil (mat 10)
        MockTrenchWorld mw_r{};
        mw_r.material_id = 10u;
        mw_r.cut_pa = 60000.0f;
        tr.conveyor_dir = -1;
        tr.conveyor_speed_mps = -tx240_cfg::kConveyorSpeedMps;
        for (int step = 0; step < 30; ++step) {
            step_tx240_trenching(
                bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.55f}, false, 1.0f / 60.0f,
                &flat_terrain, nullptr, &mock_dig_cb, &mw_r, &mock_grain_spawn_cb, &mw_r,
                &mock_deposit_cb, &mw_r, &mock_mat_query_cb, &mw_r, tr
            );
        }
        assert(mw_r.spawned_grains > 60u);
        assert((mw_r.sum_spawn_x / static_cast<float>(mw_r.spawned_grains)) < -2.00f);
        assert((mw_r.sum_spawn_vx / static_cast<float>(mw_r.spawned_grains)) < -2.40f);
        assert((mw_r.sum_spawn_vy / static_cast<float>(mw_r.spawned_grains)) > 0.50f);

        // 4c. Saturated GrainSystem -> seamless heightfield deposit fallback
        MockTrenchWorld mw_fb{};
        mw_fb.material_id = 11u; // Moraine
        mw_fb.cut_pa = 270000.0f;
        mw_fb.grains_saturated = true;
        for (int step = 0; step < 30; ++step) {
            step_tx240_trenching(
                bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.55f}, false, 1.0f / 60.0f,
                &flat_terrain, nullptr, &mock_dig_cb, &mw_fb, &mock_grain_spawn_cb, &mw_fb,
                &mock_deposit_cb, &mw_fb, &mock_mat_query_cb, &mw_fb, tr
            );
        }
        assert(mw_fb.spawned_grains == 0u);
        assert(mw_fb.deposit_calls > 0u);
        assert(mw_fb.total_deposited_m3 > 0.05f);
        assert(mw_fb.last_deposit_x < -2.5);

        // 4d. Real Dirt Town rock (mat 6) & quartz (mat 13) at 5 MPa: carbide rock-saw + sawing_rock + high load (NOT refused)!
        for (uint32_t rmat : {6u, 13u}) {
            MockTrenchWorld mw_rock{};
            mw_rock.material_id = rmat;
            mw_rock.cut_pa = 5000000.0f;
            TrencherState tr_rock{};
            tr_rock.reset_defaults();
            tr_rock.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
            tr_rock.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
            tr_rock.conveyor_dir = 1;
            tr_rock.conveyor_speed_mps = tx240_cfg::kConveyorSpeedMps;
            TrencherStepResult last_r{};
            for (int step = 0; step < 30; ++step) {
                last_r = step_tx240_trenching(
                    bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.30f}, false, 1.0f / 60.0f,
                    &flat_terrain, nullptr, &mock_dig_cb, &mw_rock, &mock_grain_spawn_cb, &mw_rock,
                    &mock_deposit_cb, &mw_rock, &mock_mat_query_cb, &mw_rock, tr_rock
                );
            }
            assert(!last_r.boom_refused && tr_rock.boom_refused == 0u);
            assert(tr_rock.sawing_rock == 1u);
            assert(std::fabs(last_r.plunge_rate_scale - 0.35f) < 1e-4f);
            assert(mw_rock.total_carved_m3 > 0.02f);
            assert(mw_rock.total_carved_m3 < mw.total_carved_m3 * 0.50f);
            assert(tr_rock.cut_load_norm > 0.80f);
            assert(last_r.chain_bog_factor < 0.70f);
        }

        // 4e. Protected asphalt (mat 3), concrete (mat 8), & explicit >= 8 MPa slab -> strictly REFUSED with upward pushback!
        struct RefusalCase { uint32_t mat; float pa; };
        const RefusalCase refusal_cases[] = {
            { 3u, 3000000.0f}, // Asphalt
            { 8u, 5000000.0f}, // Concrete
            {12u, 8500000.0f}, // Explicit >= 8 MPa hard slab override
        };
        for (const auto& rcase : refusal_cases) {
            MockTrenchWorld mw_conc{};
            mw_conc.material_id = rcase.mat;
            mw_conc.cut_pa = rcase.pa;
            TrencherState tr_c{};
            tr_c.reset_defaults();
            tr_c.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
            tr_c.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
            const TrencherStepResult rc = step_tx240_trenching(
                bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.25f}, false, 1.0f / 60.0f,
                &flat_terrain, nullptr, &mock_dig_cb, &mw_conc, &mock_grain_spawn_cb, &mw_conc,
                &mock_deposit_cb, &mw_conc, &mock_mat_query_cb, &mw_conc, tr_c
            );
            assert(rc.boom_refused && tr_c.boom_refused == 1u);
            assert(rc.carved_m3 == 0.0f && mw_conc.dig_calls == 0u);
            assert(std::fabs(rc.cut_load_norm - 1.0f) < 1e-4f && std::fabs(tr_c.cut_load_norm - 1.0f) < 1e-4f);
            assert(rc.plunge_rate_scale == 0.0f && tr_c.plunge_rate_scale == 0.0f);
            assert(rc.excavation.vertical_reaction_n > 10000.0f);
            assert(rc.excavation.has_drag_lever);
        }

        // 4f. Hydraulic safety lockout & terrain lock refusal
        MockTrenchWorld mw_lock{};
        mw_lock.terrain_locked = true;
        TrencherState tr_l{};
        tr_l.reset_defaults();
        tr_l.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
        tr_l.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
        const TrencherStepResult rl1 = step_tx240_trenching(
            bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.25f}, true /* interlocked */, 1.0f / 60.0f,
            &flat_terrain, nullptr, &mock_dig_cb, &mw_lock, &mock_grain_spawn_cb, &mw_lock,
            &mock_deposit_cb, &mw_lock, &mock_mat_query_cb, &mw_lock, tr_l
        );
        assert(rl1.carved_m3 == 0.0f && mw_lock.dig_calls == 0u);
        const TrencherStepResult rl2 = step_tx240_trenching(
            bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.25f}, false, 1.0f / 60.0f,
            &flat_terrain, nullptr, &mock_dig_cb, &mw_lock, &mock_grain_spawn_cb, &mw_lock,
            &mock_deposit_cb, &mw_lock, &mock_mat_query_cb, &mw_lock, tr_l
        );
        assert(rl2.carved_m3 == 0.0f);

        // 4g. Monotonic tactile dirt resistance across sand/topsoil < clay/moraine < rock/quartz
        {
            auto eval_mat = [&](uint32_t mat_id, float cut_pa) -> TrencherStepResult {
                MockTrenchWorld m{};
                m.material_id = mat_id;
                m.cut_pa = cut_pa;
                TrencherState ts{};
                ts.reset_defaults();
                ts.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
                ts.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
                ts.conveyor_dir = 1;
                ts.conveyor_speed_mps = tx240_cfg::kConveyorSpeedMps;
                TrencherStepResult last{};
                for (int s = 0; s < 40; ++s) {
                    last = step_tx240_trenching(
                        bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.50f}, false, 1.0f / 60.0f,
                        &flat_terrain, nullptr, &mock_dig_cb, &m, &mock_grain_spawn_cb, &m,
                        &mock_deposit_cb, &m, &mock_mat_query_cb, &m, ts
                    );
                }
                return last;
            };
            const TrencherStepResult r_sand    = eval_mat( 0u, -1.0f);      // 50 kPa
            const TrencherStepResult r_topsoil = eval_mat(10u, -1.0f);      // 60 kPa
            const TrencherStepResult r_clay    = eval_mat( 2u, -1.0f);      // 100 kPa
            const TrencherStepResult r_moraine = eval_mat(11u, -1.0f);      // 270 kPa
            const TrencherStepResult r_rock    = eval_mat( 6u, 5000000.0f); // 5 MPa carbide rock-saw
            const TrencherStepResult r_quartz  = eval_mat(13u, 5000000.0f); // 5 MPa carbide rock-saw

            // Monotonic cut_load_norm & excavation.drag_force_n
            assert(r_sand.cut_load_norm < r_topsoil.cut_load_norm);
            assert(r_topsoil.cut_load_norm < r_clay.cut_load_norm);
            assert(r_clay.cut_load_norm < r_moraine.cut_load_norm);
            assert(r_moraine.cut_load_norm < r_rock.cut_load_norm);
            assert(std::fabs(r_rock.cut_load_norm - r_quartz.cut_load_norm) < 1e-4f);

            const float max_drag_w = tx240_cfg::kOperatingMassKg * 9.81f * 0.325f;
            assert(r_sand.excavation.drag_force_n > 2000.0f);
            assert(r_sand.excavation.drag_force_n < r_topsoil.excavation.drag_force_n);
            assert(r_topsoil.excavation.drag_force_n < r_clay.excavation.drag_force_n);
            assert(r_clay.excavation.drag_force_n < r_moraine.excavation.drag_force_n);
            assert(r_moraine.excavation.drag_force_n < r_rock.excavation.drag_force_n);
            assert(r_rock.excavation.drag_force_n <= max_drag_w);
            assert(std::fabs(r_rock.excavation.drag_force_n - r_quartz.excavation.drag_force_n) < 1.0f);

            // Monotonic decreasing plunge_rate_scale on harder ground
            assert(r_sand.plunge_rate_scale > r_topsoil.plunge_rate_scale);
            assert(r_topsoil.plunge_rate_scale > r_clay.plunge_rate_scale);
            assert(r_clay.plunge_rate_scale > r_moraine.plunge_rate_scale);
            assert(r_moraine.plunge_rate_scale > r_rock.plunge_rate_scale);
            assert(std::fabs(r_rock.plunge_rate_scale - 0.35f) < 1e-4f);
            assert(std::fabs(r_quartz.plunge_rate_scale - 0.35f) < 1e-4f);

            // Chain bog factor < 1.0f and strictly stronger under harder material
            assert(r_sand.chain_bog_factor < 1.0f);
            assert(r_sand.chain_bog_factor > r_clay.chain_bog_factor);
            assert(r_clay.chain_bog_factor > r_moraine.chain_bog_factor);
            assert(r_moraine.chain_bog_factor > r_rock.chain_bog_factor);
            assert(r_rock.chain_bog_factor < 0.70f);
        }

        // 4h. Stopped-boom ground stop: chain OFF contacting ground blocks further downward plunge!
        {
            MockTrenchWorld mw_stop{};
            mw_stop.material_id = 12u;
            mw_stop.cut_pa = 100000.0f;
            TrencherState tr_stop{};
            tr_stop.reset_defaults();
            tr_stop.chain_mode = static_cast<uint8_t>(TrencherChainMode::Off);
            tr_stop.chain_speed_mps = 0.0f;
            const TrencherStepResult rs = step_tx240_trenching(
                bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.0f}, false, 1.0f / 60.0f,
                &flat_terrain, nullptr, &mock_dig_cb, &mw_stop, &mock_grain_spawn_cb, &mw_stop,
                &mock_deposit_cb, &mw_stop, &mock_mat_query_cb, &mw_stop, tr_stop
            );
            assert(rs.boom_ground_blocked && tr_stop.boom_ground_blocked == 1u);
            assert(!rs.boom_refused && tr_stop.boom_refused == 0u);
            assert(rs.plunge_rate_scale == 0.0f && tr_stop.plunge_rate_scale == 0.0f);
            assert(rs.carved_m3 == 0.0f && mw_stop.dig_calls == 0u);
            assert(rs.excavation.vertical_reaction_n > 0.0f);
        }

        auto start_active_trencher = [] {
            TrencherState state{};
            state.reset_defaults();
            state.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
            state.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
            state.conveyor_speed_mps = tx240_cfg::kConveyorSpeedMps;
            return state;
        };
        auto step_active = [&](MockTrenchWorld& fixture, TrencherState& state) {
            return step_tx240_trenching(
                bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.25f}, false, 1.0f / 60.0f,
                &flat_terrain, nullptr, &mock_dig_cb, &fixture, &mock_grain_spawn_cb, &fixture,
                &mock_deposit_cb, &fixture, &mock_mat_query_cb, &fixture, state, nullptr, true
            );
        };

        // Valley dense IDs differ from the default catalog. The live query marks pavement at 8 MPa.
        {
            struct ActiveCase { uint32_t id; float cut_pa; bool refused; bool rock; };
            const ActiveCase cases[] = {
                {2u, 8000000.0f, true, false},  // Asphalt
                {7u, 8000000.0f, true, false},  // Concrete
                {4u,   37500.0f, false, false}, // Snow
                {5u, 5000000.0f, false, true},  // Rock
                {8u,   60000.0f, false, false}, // Duff
                {3u,       0.0f, false, false}, // A zero cut pressure is valid and catalog ID 3 is irrelevant.
                {0u, 1000000.0f, false, true},  // Inclusive rock threshold
                {0u,      -1.0f, true, false},
                {0u, std::numeric_limits<float>::quiet_NaN(), true, false},
                {0u, std::numeric_limits<float>::infinity(), true, false},
                {kGroundMaterialSlots, 60000.0f, true, false},
            };
            for (const auto& entry : cases) {
                MockTrenchWorld fixture{};
                fixture.material_id = entry.id;
                fixture.cut_pa = entry.cut_pa;
                auto state = start_active_trencher();
                const auto result = step_active(fixture, state);
                assert(result.boom_refused == entry.refused);
                assert((state.sawing_rock != 0) == entry.rock);
                assert((result.carved_m3 > 0.0f) == !entry.refused);
                assert((fixture.dig_calls > 0u) == !entry.refused);
            }

            MockTrenchWorld fixture{};
            fixture.material_available = false;
            auto state = start_active_trencher();
            const auto unavailable = step_active(fixture, state);
            assert(unavailable.boom_refused && fixture.dig_calls == 0u);

            fixture.material_available = true;
            fixture.material_id = 4u;
            fixture.cut_pa = 37500.0f;
            fixture.carved_material_override = 8u;
            const auto mismatched = step_active(fixture, state);
            assert(mismatched.boom_refused && fixture.dig_calls > 0u);
            assert(mismatched.carved_m3 == 0.0f && state.spoil_transit_m3 == 0.0f);
            assert(mismatched.grains_spawned == 0u && mismatched.fallback_deposited_m3 == 0.0f);
        }

        // Preserve the source of each sample through transit, grain spawn and saturated fallback.
        {
            MockTrenchWorld fixture{};
            fixture.material_id = 4u;
            fixture.cut_pa = 37500.0f;
            fixture.second_material_id = 8u;
            auto state = start_active_trencher();
            fixture.grains_saturated = true;
            for (int step = 0; step < 12; ++step) {
                const auto result = step_active(fixture, state);
                assert(result.fallback_deposited_m3 <= 0.04501f && result.grains_spawned == 0u);
            }
            fixture.grains_saturated = false;
            fixture.second_material_id = kGroundMaterialSlots;
            fixture.material_id = 31u;
            const auto mixed = step_active(fixture, state);
            assert(mixed.grains_spawned > 0u && mixed.grains_spawned <= 96u);
            fixture.terrain_locked = true;
            for (int step = 0; step < 80; ++step) {
                const auto result = step_active(fixture, state);
                assert(result.grains_spawned <= 96u);
            }

            for (uint32_t mat : {4u, 8u}) {
                assert(fixture.carved_by_mat_m3[mat] > 0.0f);
                assert(fixture.deposited_by_mat_m3[mat] > 0.0f);
                assert(fixture.grains_by_mat[mat] > 0u);
            }
            assert(fixture.grains_by_mat[31u] > 0u);
            float transit = 0.0f;
            float discharge = 0.0f;
            for (uint32_t mat = 0; mat < kGroundMaterialSlots; ++mat) {
                transit += state.spoil_transit_by_mat_m3[mat];
                discharge += state.spoil_discharge_by_mat_m3[mat];
                const float accounted = state.spoil_transit_by_mat_m3[mat] + state.spoil_discharge_by_mat_m3[mat]
                    + fixture.deposited_by_mat_m3[mat] + static_cast<float>(fixture.grains_by_mat[mat]) * kGrainVolumeM3;
                assert(std::fabs(accounted - fixture.carved_by_mat_m3[mat] * kSoilSwellFactor) < 1e-5f);
            }
            assert(std::fabs(transit - state.spoil_transit_m3) < 1e-5f);
            assert(std::fabs(discharge - state.spoil_discharge_rem_m3) < 1e-5f);
        }

        {
            MockTrenchWorld fixture{};
            fixture.terrain_locked = true;
            fixture.grains_saturated = true;
            auto state = start_active_trencher();
            state.spoil_discharge_by_mat_m3[4u] = 0.002f;
            state.spoil_discharge_by_mat_m3[8u] = 0.002f;
            state.spoil_discharge_rem_m3 = 0.004f;
            const auto result = step_active(fixture, state);
            assert(result.fallback_deposited_m3 == 0.0f && fixture.deposit_calls == 0u);
            assert(state.spoil_discharge_by_mat_m3[4u] == 0.002f);
            assert(state.spoil_discharge_by_mat_m3[8u] == 0.002f);
            assert(state.spoil_discharge_rem_m3 == 0.004f);
        }
    }

    // 5) 24-tonne tracked physics stability, speed ranges, zero-turn pivot, & save/MP wire roundtrip
    {
        const uint32_t uid = world.spawn_vehicle(0, "dt_trencher_tx240", {10.0, 0.08, 10.0}, 0.0f, false, false);
        assert(uid != 0u);
        const int32_t slot = world.find_vehicle_slot_by_uid(uid);
        assert(slot >= 0);
        assert(world.enter_seat(uid, 0, false));

        // Settle 1.5 seconds on flat ground -> level upright near Y = 0.00 m
        for (int s = 0; s < 90; ++s) {
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        auto& v = world.vehicles[slot];
        assert(v.was_grounded == 1u);
        assert(std::fabs(v.pos.y) < 0.08);
        assert(quat_to_mat3(v.rot).up().y > 0.998f); // Dead level, zero tilt/flip!

        // Range 1 (Creep = 0.90 m/s) forward drive + muscular 1,520..2,200 RPM diesel governor!
        world.set_speed_range(uid, 0u);
        v.controls.throttle = 1.0f;
        for (int s = 0; s < 120; ++s) {
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        assert(v.current_speed_mps > 0.72f && v.current_speed_mps < 1.02f);
        assert(v.current_rpm >= 1500.0f && v.current_rpm <= 2205.0f);
        assert(quat_to_mat3(v.rot).up().y > 0.995f);

        // Range 2 (Work = 1.75 m/s) forward drive
        world.set_speed_range(uid, 1u);
        for (int s = 0; s < 120; ++s) {
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        assert(v.current_speed_mps > 1.45f && v.current_speed_mps < 1.92f);

        // Range 3 (Travel = 2.85 m/s) forward drive
        world.set_speed_range(uid, 2u);
        for (int s = 0; s < 150; ++s) {
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        assert(v.current_speed_mps > 2.35f && v.current_speed_mps < 3.05f);
        assert(quat_to_mat3(v.rot).up().y > 0.990f);

        // SmartTEC tightened creep (smart_creep_min_scale = 0.32f) + unstoppable uphill digging climb + chain bog!
        {
            // 5a. Flat-ground SmartTEC speed trimming: heavy load (0.90) trims travel speed sharply vs light load (0.05)
            auto measure_flat_work_speed = [](float fixed_cut_load, float& out_chain_spd) -> float {
                static VehicleFrameworkWorld sw{};
                sw.init_defaults();
                sw.grain_system_live = true; // Keep externally supplied cut_load_norm & chain_bog_factor stable
                const uint32_t su = sw.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.05, 0.0}, 0.0f, false, false);
                assert(su != 0u);
                assert(sw.enter_seat(su, 0, false));
                auto& sv = sw.vehicles[sw.find_vehicle_slot_by_uid(su)];
                sw.set_speed_range(su, 1u); // Range 2 Work (1.75 m/s)
                sv.controls.throttle = 1.0f;
                sv.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
                for (int s = 0; s < 150; ++s) {
                    sv.trencher.cut_load_norm = fixed_cut_load;
                    sv.trencher.chain_bog_factor = lerpf(1.0f, 0.56f, fixed_cut_load);
                    sw.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
                }
                out_chain_spd = sv.trencher.chain_speed_mps;
                return dot(sv.vel, quat_to_mat3(sv.rot).forward());
            };
            float chain_light = 0.0f, chain_heavy = 0.0f;
            const float spd_light = measure_flat_work_speed(0.05f, chain_light);
            const float spd_heavy = measure_flat_work_speed(0.90f, chain_heavy);
            assert(spd_light > 1.45f && spd_light < 1.92f);
            // At cut_load=0.90, load_t = (0.90-0.25)/0.75 = 0.867 -> scale = lerpf(1.0, 0.32, 0.867) = 0.411 -> ~0.72 m/s
            assert(spd_heavy > 0.50f && spd_heavy < spd_light * 0.55f);
            assert(chain_heavy < chain_light * 0.72f); // Heavy load visibly bogs spinning rock chain!

            // 5b. Unstoppable 380 kN uphill + heavy trenching load test (15.6 deg climb + SmartTEC NEVER stalls!)
            static VehicleFrameworkWorld hill_world{};
            hill_world.init_defaults();
            hill_world.grain_system_live = true;
            const uint32_t huid = hill_world.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.05, 0.0}, 0.0f, false, false);
            assert(huid != 0u);
            assert(hill_world.enter_seat(huid, 0, false));
            const int32_t hslot = hill_world.find_vehicle_slot_by_uid(huid);
            auto& hv = hill_world.vehicles[hslot];
            hill_world.set_speed_range(huid, 1u); // Range 2 Work (1.75 m/s)
            hv.controls.throttle = 1.0f;
            hv.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
            for (int s = 0; s < 180; ++s) {
                hv.trencher.cut_load_norm = 0.95f;
                hv.trencher.chain_bog_factor = lerpf(1.0f, 0.56f, 0.95f);
                hv.trencher.dig_drag_n = tx240_cfg::kOperatingMassKg * 9.81f * 0.25f;
                hill_world.step_all(1.0f / 60.0f, &uphill_terrain, &deep_water, nullptr);
            }
            const float up_spd = dot(hv.vel, quat_to_mat3(hv.rot).forward());
            assert(up_spd > 0.22f && up_spd < 0.78f); // Steady SmartTEC-metered uphill feed without stalling!
            assert(hv.pos.z > 0.65);                  // Actually climbed uphill under heavy 25% weight drag!
            assert(hv.current_rpm >= 1950.0f && hv.current_rpm <= 2205.0f); // Full throaty diesel governor surge!
            assert(hv.trencher.chain_speed_mps < tx240_cfg::kChainCutSpeedMps * 0.68f);

            // 5c. Stopped-boom ground block & refusal block prevent further boom lowering while allowing raise!
            {
                static VehicleFrameworkWorld blk_w{};
                blk_w.init_defaults();
                blk_w.grain_system_live = true;
                const uint32_t bu = blk_w.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.05, 0.0}, 0.0f, false, false);
                assert(bu != 0u && blk_w.enter_seat(bu, 0, false));
                auto& bv = blk_w.vehicles[blk_w.find_vehicle_slot_by_uid(bu)];
                bv.anim.actuator_val[0] = -0.35f;
                bv.trencher.boom_ground_blocked = 1u;
                bv.trencher.plunge_rate_scale = 0.0f;
                bv.controls.actuator_cmd[0] = -1.0f;
                for (int s = 0; s < 20; ++s) blk_w.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
                assert(std::fabs(bv.anim.actuator_val[0] - (-0.35f)) < 1e-4f); // Stopped boom MUST NOT plunge into terrain!

                // Refusal triggers hydraulic relief stall while blocking downward plunge
                bv.trencher.boom_ground_blocked = 0u;
                bv.trencher.boom_refused = 1u;
                blk_w.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
                assert(std::fabs(bv.anim.actuator_val[0] - (-0.35f)) < 1e-4f);
                assert(bv.hyd_relief_active == 1u);

                // Raising boom (+1.0) still lifts cleanly even while blocked/refused!
                bv.controls.actuator_cmd[0] = 1.0f;
                for (int s = 0; s < 25; ++s) blk_w.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
                assert(bv.anim.actuator_val[0] > -0.25f);
            }
        }

        // 0.13 s smooth hydraulic spool-valve ramp + stopped-boom ground stop + powered plunge & crumber auto-deploy / B fold
        {
            v.controls.throttle = 0.0f;
            v.vel = {};
            v.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Off);
            v.controls.actuator_cmd[0] = -1.0f;
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
            assert(v.trencher.smooth_boom_cmd < -0.10f && v.trencher.smooth_boom_cmd > -0.55f); // Smooth start, NOT binary!
            for (int s = 0; s < 100; ++s) {
                world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
            }
            // With chain OFF, boom stops cleanly on ground contact instead of clipping underground!
            assert(v.trencher.boom_ground_blocked == 1u);
            assert(v.anim.actuator_val[0] > -35.0f * kDegToRad);

            // Engage rock-cutter chain (Cut mode) -> boom plunges smoothly past -45 deg & crumber auto-deploys!
            v.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
            for (int s = 0; s < 160; ++s) {
                world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
            }
            assert(v.trencher.smooth_boom_cmd < -0.95f);
            assert(v.anim.actuator_val[0] < -45.0f * kDegToRad);
            assert(v.trencher.crumber_angle_rad < -35.0f * kDegToRad); // Crumber auto-deployed!
            assert(v.trencher.sfx_env_hyd_dn > 0.10f || v.hyd_relief_active != 0u);

            // Manual B stow folds crumber cleanly back to 0 deg while boom stays deep!
            v.controls.actuator_cmd[0] = 0.0f;
            v.trencher.crumber_stowed = 1u;
            for (int s = 0; s < 60; ++s) {
                world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
            }
            assert(std::fabs(v.trencher.crumber_angle_rad) < 0.02f);
            assert(std::fabs(v.trencher.smooth_boom_cmd) < 0.02f);
            v.trencher.crumber_stowed = 0u;

            // Lift boom back to transport pitch & disengage chain for subsequent dry cab-lift / pivot tests
            v.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Off);
            v.anim.actuator_val[0] = tx240_cfg::kBoomPitchDefaultRad;
            v.anim.actuator_val[1] = 0.0f;
            v.trencher.chain_speed_mps = 0.0f;
            v.trencher.live_trench_depth_m = 0.0f;
            v.trencher.last_excavation = ExcavationLoadFeedback{};
            v.trencher.dig_drag_n = 0.0f;
            v.trencher.yaw_wall_damp_nm_per_rad = 0.0f;
            v.trencher.boom_ground_blocked = 0u;
        }

        // +0.72 m Elevating Cab (T toggle): carries rops_cab, seat, seated avatar & 1st-person cab cam with ZERO drift!
        {
            v.controls = DriveControls{};
            v.vel = {};
            v.ang_vel = {};
            v.rot = quat_identity();
            v.snap_render_pose();
            v.trencher.cab_elev_target = 0u;
            v.trencher.cab_elev_m = 0.0f;
            v.trencher.prev_cab_elev_m = 0.0f;
            v.trencher.render_cab_elev_m = 0.0f;
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);

            const float cab_y0 = v.pose.model_space[tx240_cfg::kPartRopsCab].pos.y;
            const Vec3 eye_v0  = v.pose.point_in_vehicle_space(tx240_cfg::kPartRopsCab, tx240_cfg::kCabEyeInCab);
            DtSeatPoseOut sp0{};
            build_vehicle_seat_pose(v, bp, 0, sp0);

            v.trencher.cab_elev_target = 1u;
            bool saw_lift_hyd_sfx = false;
            for (int s = 0; s < 120; ++s) { // 2.0 s (> 1.6 s stroke)
                world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
                if (s > 10 && s < 80 && v.trencher.sfx_env_hyd_up > 0.25f) saw_lift_hyd_sfx = true;
            }
            assert(saw_lift_hyd_sfx);
            assert(std::fabs(v.trencher.cab_elev_m - tx240_cfg::kCabElevationMaxM) < 1e-4f);
            const float cab_y1 = v.pose.model_space[tx240_cfg::kPartRopsCab].pos.y;
            const Vec3 eye_v1  = v.pose.point_in_vehicle_space(tx240_cfg::kPartRopsCab, tx240_cfg::kCabEyeInCab);
            DtSeatPoseOut sp1{};
            build_vehicle_seat_pose(v, bp, 0, sp1);

            assert(std::fabs((cab_y1 - cab_y0) - 0.720f) < 0.01f);
            assert(std::fabs((eye_v1.y - eye_v0.y) - 0.720f) < 0.01f);
            assert(std::fabs((sp1.seat_pos[1] - sp0.seat_pos[1]) - 0.720) < 0.02);
            // Hands & feet stay locked onto cab joysticks/pedals with ZERO relative drift!
            assert(std::fabs(sp1.left_hand.target_pos[1] - sp0.left_hand.target_pos[1]) < 0.01f);
            assert(std::fabs(sp1.right_hand.target_pos[1] - sp0.right_hand.target_pos[1]) < 0.01f);
            assert(std::fabs(sp1.left_foot.target_pos[1] - sp0.left_foot.target_pos[1]) < 0.01f);

            // Lower cab back down cleanly
            v.trencher.cab_elev_target = 0u;
            bool saw_lower_hyd_sfx = false;
            for (int s = 0; s < 120; ++s) {
                world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
                if (s > 10 && s < 80 && v.trencher.sfx_env_hyd_dn > 0.25f) saw_lower_hyd_sfx = true;
            }
            assert(saw_lower_hyd_sfx);
            assert(v.trencher.cab_elev_m < 1e-4f);
        }

        // Zero-turn pivot at standstill (realistic 24t hydrostatic crawler yaw rate at 0.68 rad/s!)
        v.controls.throttle = 0.0f;
        v.vel = {};
        v.controls.steer = 1.0f;
        const float yaw_before = v.yaw;
        for (int s = 0; s < 60; ++s) {
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        const float pivot_delta = std::fabs(wrap_pi(v.yaw - yaw_before));
        assert(pivot_delta > 0.30f && pivot_delta < 0.72f);
        assert(quat_to_mat3(v.rot).up().y > 0.990f);

        // Wire compatibility & full VFSV v3 (plus legacy VFSV v2) save/load roundtrip
        static_assert(sizeof(VfStateSyncPacket) == 128u);
        static_assert(sizeof(VfSavedVehicleRecordV2) == 160u);
        static_assert(sizeof(VfSavedVehicleRecord) == 232u);
        static_assert(kMaxVfSaveBytes <= kVfSaveIoBufCap);
        static VfSaveSnapshot snap{};
        static VfSaveSnapshot snap_dec{};
        static uint8_t io_buf[kVfSaveIoBufCap]{};
        v.anim.actuator_val[0] = -0.45f;
        v.anim.actuator_val[1] = 1.0f;
        v.anim.actuator_val[3] = -1.0f;
        v.anim.actuator_val[4] = 0.42f;  // Lateral conveyor shift (+0.42 m)
        v.anim.actuator_val[5] = 0.0f;   // Safety lock lowered
        v.trencher.cab_elev_m = 0.58f;
        v.trencher.cab_elev_target = 1u;
        v.trencher.crumber_stowed = 1u;
        v.trencher.depth_hold_enabled = 1u;
        v.trencher.depth_hold_target_m = 1.65f;
        v.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
        v.trencher.conveyor_dir = -1;
        world.export_save_snapshot(0x12345678u, snap);
        assert(snap.vehicle_count == 1u);
        assert(std::fabs(snap.vehicles[0].actuators[0] - (-0.45f)) < 1e-4f);
        assert(std::fabs(snap.vehicles[0].actuators[4] - 0.42f) < 1e-4f);
        assert(std::fabs(snap.vehicles[0].actuators[5] - 0.0f) < 1e-4f);
        assert((snap.vehicles[0].v3_flags & kVfSaveV3FlagHasTrencher) != 0u);

        const size_t n_v3 = serialize_vf_save(snap, io_buf, sizeof(io_buf));
        assert(n_v3 > sizeof(VfSaveHeader));
        assert(deserialize_vf_save(io_buf, n_v3, 0x12345678u, snap_dec));

        static VehicleFrameworkWorld world2{};
        world2.init_defaults();
        const uint32_t restored = world2.import_save_snapshot(snap_dec, &flat_terrain, nullptr);
        assert(restored == 1u);
        const int32_t s2 = world2.find_vehicle_slot_by_uid(uid);
        assert(s2 >= 0);
        const auto& v2 = world2.vehicles[s2];
        assert(std::fabs(v2.anim.actuator_val[0] - (-0.45f)) < 1e-4f);
        assert(std::fabs(v2.anim.actuator_val[4] - 0.42f) < 1e-4f);
        assert(std::fabs(v2.anim.actuator_val[5] - 0.0f) < 1e-4f);
        assert(std::fabs(v2.trencher.cab_elev_m - 0.58f) < 1e-4f);
        assert(v2.trencher.cab_elev_target == 1u);
        assert(v2.trencher.crumber_stowed == 1u);
        assert(v2.trencher.depth_hold_enabled == 1u);
        assert(std::fabs(v2.trencher.depth_hold_target_m - 1.65f) < 1e-4f);
        assert(v2.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut));
        assert(v2.trencher.conveyor_dir == -1);
        // Immediate post-load pose check: conveyor shifted +0.42 m X, ROPS cab elevated +0.58 m Y, crumber stowed!
        assert(std::fabs(v2.pose.model_space[tx240_cfg::kPartConveyorFrame].pos.x - 0.42f) < 0.01f);
        assert(std::fabs(v2.pose.model_space[tx240_cfg::kPartRopsCab].pos.y - (tx240_cfg::kCabPivot.y + 0.58f)) < 0.01f);
        assert(std::fabs(v2.trencher.crumber_angle_rad) < 1e-4f);

        // Legacy VFSV v2 binary file compatibility check
        const size_t n_v2 = serialize_vf_save_v2(snap, io_buf, sizeof(io_buf));
        assert(n_v2 > sizeof(VfSaveHeader) && n_v2 < n_v3);
        assert(deserialize_vf_save(io_buf, n_v2, 0x12345678u, snap_dec));
        assert(snap_dec.vehicles[0].v3_flags == 0u);
        world2.init_defaults();
        assert(world2.import_save_snapshot(snap_dec, &flat_terrain, nullptr) == 1u);
        const int32_t s2_leg = world2.find_vehicle_slot_by_uid(uid);
        assert(s2_leg >= 0);
        assert(std::fabs(world2.vehicles[s2_leg].anim.actuator_val[0] - (-0.45f)) < 1e-4f);
        assert(std::fabs(world2.vehicles[s2_leg].anim.actuator_val[4]) < 1e-4f); // Default centered conveyor
        assert(std::fabs(world2.vehicles[s2_leg].anim.actuator_val[5] - bp.anim_rig.actuators[5].default_val) < 1e-4f);

        // Reset test vehicle state back to clean defaults for subsequent suites
        v.anim.actuator_val[4] = 0.0f;
        v.trencher.cab_elev_m = 0.0f;
        v.trencher.cab_elev_target = 0u;
        v.trencher.crumber_stowed = 0u;
        v.trencher.depth_hold_enabled = 0u;

        // 6) Drive_Dozer seat pose & full-sweep dual-joystick + pedal IK
        const float sweep_vals[3] = {-1.0f, 0.0f, 1.0f};
        for (float jl : sweep_vals) {
            for (float jr : sweep_vals) {
                v.op.joy_l_pitch = jl * 0.28f;
                v.op.joy_l_roll  = -jl * 0.24f;
                v.op.joy_r_pitch = jr * 0.28f;
                v.op.joy_r_roll  = jr * 0.24f;
                v.op.pedal_l_rad = (jl > 0.0f) ? 0.20f : 0.0f;
                v.op.pedal_r_rad = (jr > 0.0f) ? 0.20f : 0.0f;
                v.op.seat_heave_m = 0.03f * jl;
                apply_tx240_articulation_pose(bp.arrangement, -0.35f, v.op, v.pose);

                DtSeatPoseOut sp{};
                build_vehicle_seat_pose(v, bp, 0, sp);
                assert(sp.seat_clip && cstr_eq(sp.seat_clip, "Drive_Dozer"));

                const Vec3 r0{sp.r0[0], sp.r0[1], sp.r0[2]};
                const Vec3 r1{sp.r1[0], sp.r1[1], sp.r1[2]};
                const Vec3 fw{sp.fwd[0], sp.fwd[1], sp.fwd[2]};
                const float det = dot(r0, cross(r1, fw));
                assert(std::fabs(det - 1.0f) < 1e-4f);

                const Vec3 lh{sp.left_hand.target_pos[0], sp.left_hand.target_pos[1], sp.left_hand.target_pos[2]};
                const Vec3 rh{sp.right_hand.target_pos[0], sp.right_hand.target_pos[1], sp.right_hand.target_pos[2]};
                const Vec3 lf{sp.left_foot.target_pos[0], sp.left_foot.target_pos[1], sp.left_foot.target_pos[2]};
                const Vec3 rf{sp.right_foot.target_pos[0], sp.right_foot.target_pos[1], sp.right_foot.target_pos[2]};
                const float l_arm = length(lh - kClipDriveDozer.left_shoulder);
                const float r_arm = length(rh - kClipDriveDozer.right_shoulder);
                const float l_leg = length(lf - kClipDriveDozer.hips);
                const float r_leg = length(rf - kClipDriveDozer.hips);
                assert(l_arm > 0.25f && l_arm < 0.68f);
                assert(r_arm > 0.25f && r_arm < 0.68f);
                assert(l_leg > 0.45f && l_leg < 0.92f);
                assert(r_leg > 0.45f && r_leg < 0.92f);
                assert(sp.left_hand.bar_grip_direct_mode == 1u);
                assert(sp.right_hand.bar_grip_direct_mode == 1u);
                assert(sp.left_foot.grip_style_flag == 1u);
                assert(sp.right_foot.grip_style_flag == 1u);
            }
        }

        // 7) Camera axis sign parity (+xrel -> RIGHT, -yrel -> UP) in Chase, Cab (+/-145 deg), and Trench Work
        {
            const Mat3 id_basis = quat_to_mat3(quat_identity());
            CameraLookSettings lcfg{};
            lcfg.mouse_sensitivity = 1.0f;
            lcfg.invert_mouse_y = false;
            float dyaw = 0.0f, dpitch = 0.0f;
            compute_look_deltas(+50.0f, -40.0f, 0.0f, 0.0f, 1.0f / 60.0f, lcfg, dyaw, dpitch);
            assert(dyaw > 0.0f && dpitch > 0.0f);

            // Chase (v2 11.4 m / 4.6 m / 68 deg)
            VehicleCameraRigState rig{};
            rig.reset_for_boarding();
            const CameraPoseOut ch0 = solve_chase_camera_pose({0, 0, 0}, id_basis, 11.4f, 2.8f, 68.0f, rig, 0.0f, true);
            step_chase_orbit_input(rig, dyaw, dpitch, 0.0f, 0.0f, false, 1.0f / 60.0f, true);
            const CameraPoseOut ch1 = solve_chase_camera_pose({0, 0, 0}, id_basis, 11.4f, 2.8f, 68.0f, rig, 0.0f, true);
            assert(wrap_pi(ch1.yaw - ch0.yaw) > 0.05f);
            assert(ch1.pitch > ch0.pitch + 0.02f);

            // Cab (v2 80 deg FOV, +/-145 deg horizontal look!)
            rig.reset_cab_look();
            const CameraPoseOut cb0 = solve_mounted_camera_pose(
                {0, 0, 0}, id_basis, tx240_cfg::kCabEyeInCab, true, false, 80.0f, rig, 0.0f, 0.0f, kAutoMountedPitch);
            step_cab_look_input(rig, dyaw, dpitch, tx240_cfg::kCabMaxLookYawRad);
            const CameraPoseOut cb1 = solve_mounted_camera_pose(
                {0, 0, 0}, id_basis, tx240_cfg::kCabEyeInCab, true, false, 80.0f, rig, 0.0f, 0.0f, kAutoMountedPitch);
            assert(wrap_pi(cb1.yaw - cb0.yaw) > 0.05f);
            assert(cb1.pitch > cb0.pitch + 0.02f);
            // Verify +/-145 deg cab look reaches beyond stock 78 deg so operator can inspect rear boom!
            step_cab_look_input(rig, 3.0f, 0.0f, tx240_cfg::kCabMaxLookYawRad);
            assert(rig.cab_look_yaw > 2.45f && rig.cab_look_yaw <= tx240_cfg::kCabMaxLookYawRad + 1e-4f);

            // Trench Work camera (rear-left quarter view + free look parity)
            rig.reset_cab_look();
            const CameraPoseOut tw0 = solve_mounted_camera_pose(
                {0, 0, 0}, id_basis, tx240_cfg::kTrenchWorkCamPos, false, false, 65.0f, rig,
                0.0f, 0.0f, tx240_cfg::kTrenchWorkPitchRad, tx240_cfg::kTrenchWorkYawOffRad, true);
            step_cab_look_input(rig, dyaw, dpitch, tx240_cfg::kCabMaxLookYawRad);
            const CameraPoseOut tw1 = solve_mounted_camera_pose(
                {0, 0, 0}, id_basis, tx240_cfg::kTrenchWorkCamPos, false, false, 65.0f, rig,
                0.0f, 0.0f, tx240_cfg::kTrenchWorkPitchRad, tx240_cfg::kTrenchWorkYawOffRad, true);
            assert(wrap_pi(tw1.yaw - tw0.yaw) > 0.05f);
            assert(tw1.pitch > tw0.pitch + 0.02f);

            // Inverted mouse Y flips pitch sign cleanly
            lcfg.invert_mouse_y = true;
            compute_look_deltas(+50.0f, -40.0f, 0.0f, 0.0f, 1.0f / 60.0f, lcfg, dyaw, dpitch);
            assert(dyaw > 0.0f && dpitch < 0.0f);
        }

        // 8) TX240 KB+M & Gamepad control mapping (R/E one-handed boom, G free for conveyor dir, KP8/KP2 boom, RS camera)
        {
            VehicleKbMouseRaw kb{};
            GamepadRawState pad{};
            kb.g = true;
            kb.kp8 = true;
            const MappedVehicleInputs m1 = map_vehicle_controls(false, SkidControlLayout::ClassicKb, kb, pad, true);
            assert(m1.boom_cmd > 0.9f);
            assert(std::fabs(m1.bucket_cmd) < 1e-5f); // G MUST NOT nudge conveyor shift!

            // One-handed R (boom raise) / E (boom lower) in ClassicKb
            kb = {};
            kb.r = true;
            const MappedVehicleInputs mr = map_vehicle_controls(false, SkidControlLayout::ClassicKb, kb, pad, true);
            assert(mr.boom_cmd > 0.9f);
            kb = {};
            kb.e = true;
            const MappedVehicleInputs me = map_vehicle_controls(false, SkidControlLayout::ClassicKb, kb, pad, true);
            assert(me.boom_cmd < -0.9f);

            kb = {};
            pad.connected = true;
            pad.rx = 0.85f;
            pad.dpad_left = true;
            const MappedVehicleInputs m2 = map_vehicle_controls(false, SkidControlLayout::PadHoldLb, kb, pad, true);
            assert(m2.cam_stick_x > 0.5f);      // RS free-orbits camera when LB not held!
            assert(m2.handbrake == 0.0f);       // D-Pad Left reserved for conveyor L, not brake!

            pad.lb = true;
            pad.ry = -0.80f;
            const MappedVehicleInputs m3 = map_vehicle_controls(false, SkidControlLayout::PadHoldLb, kb, pad, true);
            assert(m3.cam_stick_x == 0.0f);
            assert(m3.boom_cmd > 0.5f);
            assert(m3.bucket_cmd > 0.5f);
        }

        // 9) TX240 Streamlined 6-Row Vanilla Cream-Paper HUD View Model (KB+M and PAD) + LIGHTS + CAB UP / LOCKED badge
        {
            v.op.hydraulics_interlocked = 0u;
            v.op.light_mode = 0u;
            v.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
            v.trencher.live_trench_depth_m = 1.35f;
            v.trencher.depth_hold_enabled = 1u;
            v.trencher.conveyor_dir = 1;
            v.trencher.conveyor_speed_mps = tx240_cfg::kConveyorSpeedMps;
            v.trencher.cut_load_norm = 0.65f;
            v.trencher.cab_elev_target = 1u;
            v.trencher.cab_elev_m = 0.72f;
            VfHudViewModel vm_kb{}, vm_pad{};
            build_vehicle_hud_model(v, bp, false, vm_kb);
            build_vehicle_hud_model(v, bp, true, vm_pad);
            assert(cstr_eq(vm_kb.title, "STRATA TX240"));
            assert(vm_kb.status_count == 6u);
            assert(vm_pad.status_count == 6u);
            assert(cstr_eq(vm_kb.status[0].label, "RANGE"));
            assert(cstr_eq(vm_kb.status[1].label, "DEPTH"));
            assert(cstr_eq(vm_kb.status[2].label, "CHAIN"));
            assert(cstr_eq(vm_kb.status[3].label, "CONV"));
            assert(cstr_eq(vm_kb.status[4].label, "LOAD"));
            assert(cstr_eq(vm_kb.status[5].label, "LIGHTS"));
            assert(cstr_eq(vm_kb.status[5].value, "off") && vm_kb.status[5].tone == VfHudBadgeTone::Muted);
            assert(cstr_eq(vm_kb.status[5].keycap, "L"));
            assert(cstr_eq(vm_pad.status[5].keycap, "X"));
            assert(std::strstr(vm_kb.status[4].value, "CAB UP") != nullptr);
            assert(vm_kb.control_count == 10u);
            assert(vm_pad.control_count == 10u);
            assert(cstr_eq(vm_kb.controls[7].action, "Lights / Wpr / Horn") && cstr_eq(vm_kb.controls[7].keycap, "L  /  I  /  M"));
            assert(cstr_eq(vm_kb.controls[9].action, "Camera / Exit") && cstr_eq(vm_kb.controls[9].keycap, "C  /  F"));
            assert(cstr_eq(vm_pad.controls[3].action, "Chain / Lights") && cstr_eq(vm_pad.controls[3].keycap, "RB  /  X"));
            assert(cstr_eq(vm_pad.controls[9].action, "Cam / Exit / HUD") && cstr_eq(vm_pad.controls[9].keycap, "RS Clk / Y / Back"));

            // Verify LIGHTS transitions cleanly: off (0) -> WORK (1) -> BEACON (2)
            v.op.light_mode = 1u;
            build_vehicle_hud_model(v, bp, false, vm_kb);
            assert(cstr_eq(vm_kb.status[5].value, "WORK") && vm_kb.status[5].tone == VfHudBadgeTone::Good);
            v.op.light_mode = 2u;
            build_vehicle_hud_model(v, bp, false, vm_kb);
            assert(cstr_eq(vm_kb.status[5].value, "BEACON") && vm_kb.status[5].tone == VfHudBadgeTone::Active);

            // Safety-lock badge check (KB [K] and Gamepad [LB+Y] banner parity)
            v.op.hydraulics_interlocked = 1u;
            build_vehicle_hud_model(v, bp, false, vm_kb);
            build_vehicle_hud_model(v, bp, true, vm_pad);
            assert(cstr_eq(vm_kb.status[4].value, "LOCKED"));
            assert(std::strstr(vm_kb.alert_banner, "[K]") != nullptr);
            assert(std::strstr(vm_pad.alert_banner, "[LB+Y]") != nullptr);
            v.op.hydraulics_interlocked = 0u;
        }
    }

    // 10) TX240 Engine Governor Config (820..2200 RPM, 1520 engage, +580 load surge, 24 psi), Smooth Envelopes, TOML & 14-WAV Mixer!
    {
        assert(std::fabs(kTx240DieselI6Config.idle_rpm - 820.0f) < 1e-3f);
        assert(std::fabs(kTx240DieselI6Config.engage_rpm - 1520.0f) < 1e-3f);
        assert(std::fabs(kTx240DieselI6Config.load_rpm_surge - 580.0f) < 1e-3f);
        assert(std::fabs(kTx240DieselI6Config.redline_rpm - 2200.0f) < 1e-3f);
        assert(std::fabs(kTx240DieselI6Config.max_boost_psi - 24.0f) < 1e-3f);
        assert(std::fabs(kTx240DieselI6Config.top_speed_mps - 2.85f) < 1e-3f);

        // Verify 0.14 s attack / 0.50 s release exponential envelope behavior
        float env = 0.0f;
        for (int i = 0; i < 8; ++i) env = step_tx240_sfx_envelope(env, 1.0f, 1.0f / 60.0f, 0.14f, 0.50f);
        assert(env > 0.55f && env < 0.72f); // ~1 - exp(-0.133/0.14) = 0.614
        const float env_peak = env;
        for (int i = 0; i < 15; ++i) env = step_tx240_sfx_envelope(env, 0.0f, 1.0f / 60.0f, 0.14f, 0.50f);
        assert(env < env_peak * 0.70f && env > env_peak * 0.45f); // Smooth 0.50 s release tail!

        const std::string tx_dir = resolve_tx240_dir();
        std::ifstream tf(tx_dir + "/assets/audio/tx240_audio.toml", std::ios::binary);
        assert(tf.good());
        std::string toml_txt((std::istreambuf_iterator<char>(tf)), std::istreambuf_iterator<char>());
        VfPackAudioConfig acfg{};
        assert(parse_pack_audio_toml(toml_txt.data(), toml_txt.size(), acfg));
        assert(cstr_eq(acfg.vehicle_id, "dt_trencher_tx240"));
        assert(cstr_eq(acfg.engine_profile_id, "tx240_diesel_i6"));
        assert(acfg.contact_kind == DT_ENG_CONTACT_STEEL_TRACKS);
        assert(std::fabs(acfg.engine_cfg.idle_rpm - 820.0f) < 1.0f);
        assert(std::fabs(acfg.engine_cfg.engage_rpm - 1520.0f) < 1.0f);
        assert(std::fabs(acfg.engine_cfg.load_rpm_surge - 580.0f) < 1.0f);
        assert(std::fabs(acfg.engine_cfg.redline_rpm - 2200.0f) < 1.0f);
        assert(std::fabs(acfg.engine_cfg.max_boost_psi - 24.0f) < 1.0f);
        assert(acfg.sfx_count == kTx240SfxCount);

        FileLoadCtx fctx{tx_dir};
        dt_vf_audio::VehicleSfxMixer mixer{};
        mixer.load_fn = &host_load_sfx;
        mixer.free_fn = &host_free_sfx;
        mixer.file_ctx = &fctx;
        mixer.apply_tx240_toml_config(acfg);
        // Verify TOML emitter_part and emitter_offset_m overrides applied cleanly
        assert(cstr_eq(mixer.tx240_cue(dt_vf_audio::TX240_CHAIN_DIG_EARTH).emitter_part, "boom_assembly"));
        assert(std::fabs(mixer.tx240_cue(dt_vf_audio::TX240_CHAIN_DIG_EARTH).emitter_offset_m[2] - (-3.10f)) < 1e-3f);
        assert(cstr_eq(mixer.tx240_cue(dt_vf_audio::TX240_CONVEYOR_BELT).emitter_part, "conveyor_frame"));
        assert(std::fabs(mixer.tx240_cue(dt_vf_audio::TX240_CONVEYOR_BELT).emitter_offset_m[1] - 0.34f) < 1e-3f);
        mixer.ensure_tx240_loaded();
        assert(mixer.tx240_loaded);
        for (uint32_t i = 0u; i < kTx240SfxCount; ++i) {
            assert(mixer.tx240_clips[i].samples != nullptr);
            assert(mixer.tx240_clips[i].count > 1000u);
        }

        mixer.set_master_volume(1.0f, false);
        mixer.begin_frame_targets();
        mixer.accumulate_loop(dt_vf_audio::LOOP_TX240_CHAIN_DIG, 0.60f, 1.05f, -0.35f);
        mixer.accumulate_loop(dt_vf_audio::LOOP_TX240_CONVEYOR, 0.45f, 1.00f, 0.25f);
        mixer.trigger_tx240_oneshot(dt_vf_audio::TX240_CHAIN_CLUTCH_ENGAGE, 3.0f, false, 1.0f, 1.0f, 0.0f);
        assert(mixer.has_active_output());

        int16_t pcm[2048]{};
        mixer.render_pcm16_stereo(pcm, 1024u);
        int32_t peak = 0;
        for (int i = 0; i < 2048; ++i) {
            const int32_t a = std::abs(static_cast<int32_t>(pcm[i]));
            if (a > peak) peak = a;
        }
        assert(peak > 120);
        mixer.release_clips();
    }

    // 11) Jolt Boom Collider Cutting-Mode Safety (Cut-only, plunge-gated, buried-exit refusal!)
    {
        static VehicleFrameworkWorld jw{};
        jw.init_defaults();
        jw.grain_system_live = true;
        const uint32_t juid = jw.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.0, 0.0}, 0.0f, false, false);
        assert(juid != 0u && jw.enter_seat(juid, 0, false));
        auto& jv = jw.vehicles[jw.find_vehicle_slot_by_uid(juid)];
        jv.jolt_dynamic_active = 1u;
        jv.jolt_solid_body_id = 777u;
        jv.jolt_boom_cutting_mode = 0u;
        jv.jolt_shapes_dirty = 0u;

        // 11a. Reverse mode MUST NOT engage boom cutting mode even when plunged deep!
        jv.anim.actuator_val[0] = -0.55f;
        jv.anim.actuator_val[1] = -0.40f;
        jv.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Reverse);
        jv.trencher.chain_speed_mps = tx240_cfg::kChainRevSpeedMps;
        jv.trencher.live_trench_depth_m = 0.90f;
        jw.step_fixed_tick(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        assert(jv.jolt_boom_cutting_mode == 0u);

        // 11b. Forward Cut above -0.18 rad MUST NOT engage boom cutting mode!
        jv.anim.actuator_val[0] = -0.10f;
        jv.anim.actuator_val[1] = 1.0f;
        jv.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
        jv.trencher.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
        jv.trencher.live_trench_depth_m = 0.0f;
        jw.step_fixed_tick(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        assert(jv.jolt_boom_cutting_mode == 0u);

        // 11c. Forward Cut + plunged below -0.18 rad engages cutting mode cleanly (0 -> 1) & marks shapes dirty!
        jv.anim.actuator_val[0] = -0.50f;
        jv.anim.actuator_val[1] = 1.0f;
        jv.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
        jv.trencher.live_trench_depth_m = 0.85f;
        jv.jolt_shapes_dirty = 0u;
        jw.step_fixed_tick(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        assert(jv.jolt_boom_cutting_mode == 1u);
        assert(jv.jolt_shapes_dirty == 1u);

        // 11d. Turning chain OFF while buried underground (depth > 0.02 & pitch < -0.10) REFUSES 1 -> 0 exit!
        jv.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Off);
        jv.anim.actuator_val[1] = 0.0f;
        jv.trencher.chain_speed_mps = 0.0f;
        jv.trencher.live_trench_depth_m = 0.80f;
        jv.anim.actuator_val[0] = -0.45f;
        jv.jolt_shapes_dirty = 0u;
        jw.step_fixed_tick(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        assert(jv.jolt_boom_cutting_mode == 1u); // Safely holds exclusion while buried!

        // 11e. Lifting boom clear above -0.10 rad exits cutting mode cleanly (1 -> 0) & marks shapes dirty!
        jv.anim.actuator_val[0] = -0.04f;
        jv.trencher.live_trench_depth_m = 0.0f;
        jv.jolt_shapes_dirty = 0u;
        jw.step_fixed_tick(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        assert(jv.jolt_boom_cutting_mode == 0u);
        assert(jv.jolt_shapes_dirty == 1u);
    }

    // 12) TX240 15-Emitter Lighting Bank & Tree Felling / Log Bucking Capabilities
    {
        // 12a. Verify all 15 declarative bp.lights emitters & rops_cab beacon anchoring
        assert(bp.lights.emitter_count == 15u);
        uint32_t nose_hl = 0u, cab_hl = 0u, gantry_wl = 0u, cab_wl = 0u;
        uint32_t beacon_cnt = 0u, tail_cnt = 0u, brake_cnt = 0u, rev_cnt = 0u, dome_cnt = 0u;
        int32_t beacon_idx = -1;
        for (uint32_t i = 0u; i < bp.lights.emitter_count; ++i) {
            const auto& e = bp.lights.emitters[i];
            if (e.circuit == VfLightCircuit::Headlight) {
                if (e.part_idx == tx240_cfg::kPartChassis) ++nose_hl;
                else if (e.part_idx == tx240_cfg::kPartRopsCab) ++cab_hl;
            } else if (e.circuit == VfLightCircuit::WorklightRear) {
                if (e.part_idx == tx240_cfg::kPartChassis) ++gantry_wl;
                else if (e.part_idx == tx240_cfg::kPartRopsCab) ++cab_wl;
            } else if (e.circuit == VfLightCircuit::RotatingBeacon) {
                ++beacon_cnt;
                beacon_idx = static_cast<int32_t>(i);
                assert(e.part_idx == tx240_cfg::kPartRopsCab);
                assert((e.flags & kLightEmitRotatingSweep) != 0u);
                assert((e.flags & kLightEmitDirectionalFlare) != 0u);
                assert((e.flags & kLightEmitWorldLight) != 0u);
                assert((e.flags & kLightEmitLensGlow) != 0u);
            } else if (e.circuit == VfLightCircuit::Taillight) {
                assert(e.part_idx == tx240_cfg::kPartChassis);
                ++tail_cnt;
            } else if (e.circuit == VfLightCircuit::BrakeLight) {
                assert(e.part_idx == tx240_cfg::kPartChassis);
                ++brake_cnt;
            } else if (e.circuit == VfLightCircuit::ReverseLight) {
                assert(e.part_idx == tx240_cfg::kPartChassis);
                ++rev_cnt;
            } else if (e.circuit == VfLightCircuit::CabDome) {
                assert(e.part_idx == tx240_cfg::kPartRopsCab);
                ++dome_cnt;
            }
        }
        assert(nose_hl == 2u && cab_hl == 2u && gantry_wl == 2u && cab_wl == 2u);
        assert(beacon_cnt == 1u && beacon_idx >= 0);
        assert(tail_cnt == 2u && brake_cnt == 2u && rev_cnt == 1u && dome_cnt == 1u);

        // Verify cab elevation (+0.72 m) carries rops_cab beacon emitter cleanly in world space
        ArrangementPose p_lo{}, p_hi{};
        p_lo.reset(bp.arrangement);
        p_hi.reset(bp.arrangement);
        VehicleOperatorState op_l{};
        op_l.reset_defaults();
        apply_tx240_articulation_pose(bp.arrangement, 0.0f, op_l, p_lo, nullptr, 0.0f);
        apply_tx240_articulation_pose(bp.arrangement, 0.0f, op_l, p_hi, nullptr, tx240_cfg::kCabElevationMaxM);
        VfLightEvalInput lin{};
        lin.light_mode = 2u;
        lin.engine_running = 1u;
        lin.night_factor = 1.0f;
        lin.beacon_clock_s = 0.29f;
        lin.beacon_phase_rad = 0.0f;
        const VfLightEvalOut bev = evaluate_light_emitter(bp.lights.emitters[beacon_idx], lin);
        assert(bev.active && bev.intensity > 0.5f);
        Vec3d wp_lo{}, wp_hi{};
        Vec3 wa_lo{}, wa_hi{};
        compute_emitter_world_pose(bp.lights.emitters[beacon_idx], bev, p_lo, {0.0, 0.0, 0.0}, quat_to_mat3(quat_identity()), wp_lo, wa_lo);
        compute_emitter_world_pose(bp.lights.emitters[beacon_idx], bev, p_hi, {0.0, 0.0, 0.0}, quat_to_mat3(quat_identity()), wp_hi, wa_hi);
        assert(std::fabs((wp_hi.y - wp_lo.y) - tx240_cfg::kCabElevationMaxM) < 1e-3);

        // 12b. Verify TX240 bp.tree_interaction & end-to-end driving push + active rock-chain sawing + log bucking!
        assert(bp.tree_interaction.can_push_trees);
        assert(bp.tree_interaction.cutter.enabled);
        assert(bp.tree_interaction.cutter.can_buck_logs);
        assert(bp.tree_interaction.cutter.requires_powered_tool);
        assert(bp.tree_interaction.cutter.parent_part_idx == tx240_cfg::kPartBoomAssembly);

        struct MockTreeWorld {
            std::vector<TreeSnapshot> trees;
            uint32_t wakes = 0u;
            uint32_t cuts = 0u;
            uint32_t impulses = 0u;
            uint32_t splits = 0u;
            uint32_t removes = 0u;
            float last_cut_lo = 0.0f;
            float last_cut_hi = 0.0f;
        } tw{};

        // Tree 0: Standing tree right in front of TX240 nose (Channel 1 driving push)
        {
            TreeSnapshot t{};
            t.root_pos = {0.0, 0.0, 2.75};
            t.trunk_radius = 0.22f;
            t.height = 10.0f;
            t.standing = 1u;
            t.jolt_body_id = 5001u;
            t.log_origin = t.root_pos;
            t.log_axis = {0.0f, 1.0f, 0.0f};
            t.has_body_pose = true;
            tw.trees.push_back(t);
        }
        // Tree 1: Standing tree intersecting TX240 trailing boom (Channel 2 powered rock-chain saw)
        {
            TreeSnapshot t{};
            t.root_pos = {0.0, 0.0, -4.60};
            t.trunk_radius = 0.24f;
            t.height = 12.0f;
            t.standing = 1u;
            t.jolt_body_id = 5002u;
            t.log_origin = t.root_pos;
            t.log_axis = {0.0f, 1.0f, 0.0f};
            t.has_body_pose = true;
            tw.trees.push_back(t);
        }
        // Tree 2: Felled 10 m long log lying across TX240 boom at z = -4.60, y = 0.85 (Channel 2 split_buck_log)
        {
            TreeSnapshot t{};
            t.root_pos = {-5.0, 0.85, -4.60};
            t.trunk_radius = 0.20f;
            t.height = 10.0f;
            t.standing = 0u;
            t.is_log = 1u;
            t.log_t0 = 0.0f;
            t.log_t1 = 1.0f;
            t.jolt_body_id = 5003u;
            t.log_origin = t.root_pos;
            t.log_axis = {1.0f, 0.0f, 0.0f};
            t.has_body_pose = true;
            tw.trees.push_back(t);
        }

        TreeHostCallbacks tcb{};
        tcb.user = &tw;
        tcb.get_tree_count = [](void* u) -> uint32_t {
            return static_cast<uint32_t>(static_cast<MockTreeWorld*>(u)->trees.size());
        };
        tcb.read_tree = [](void* u, uint32_t idx, TreeSnapshot* out) -> bool {
            auto* m = static_cast<MockTreeWorld*>(u);
            if (idx >= m->trees.size() || !out) return false;
            *out = m->trees[idx];
            return true;
        };
        tcb.wake_tree_on_roots = [](void* u, uint32_t idx, bool) -> bool {
            auto* m = static_cast<MockTreeWorld*>(u);
            if (idx >= m->trees.size()) return false;
            m->trees[idx].awake_on_roots = 1u;
            ++m->wakes;
            return true;
        };
        tcb.cut_tree_roots_through = [](void* u, uint32_t idx) -> bool {
            auto* m = static_cast<MockTreeWorld*>(u);
            if (idx >= m->trees.size()) return false;
            m->trees[idx].standing = 0u;
            m->trees[idx].log_axis = {0.0f, 0.0f, 0.0f}; // Prevent immediate re-buck in same spot
            ++m->cuts;
            return true;
        };
        tcb.set_tree_torn = [](void* u, uint32_t idx, float v) {
            auto* m = static_cast<MockTreeWorld*>(u);
            if (idx < m->trees.size()) m->trees[idx].torn = v;
        };
        tcb.set_tree_crush = [](void* u, uint32_t idx, float v) {
            auto* m = static_cast<MockTreeWorld*>(u);
            if (idx < m->trees.size()) m->trees[idx].crush_progress = v;
        };
        tcb.activate_body = [](void*, uint32_t) {};
        tcb.apply_impulse_at_point = [](void* u, uint32_t, const Vec3&, const Vec3&) {
            ++static_cast<MockTreeWorld*>(u)->impulses;
        };
        tcb.split_buck_log = [](void* u, uint32_t idx, float lo, float hi) -> bool {
            auto* m = static_cast<MockTreeWorld*>(u);
            if (idx >= m->trees.size()) return false;
            m->last_cut_lo = lo;
            m->last_cut_hi = hi;
            m->trees[idx].jolt_body_id = kInvalidTreeBodyId;
            ++m->splits;
            return true;
        };
        tcb.remove_whole_log = [](void* u, uint32_t idx) -> bool {
            auto* m = static_cast<MockTreeWorld*>(u);
            if (idx >= m->trees.size()) return false;
            m->trees[idx].jolt_body_id = kInvalidTreeBodyId;
            ++m->removes;
            return true;
        };

        // Compute TX240 lowered boom cutter world segment (-25 deg -> intersects y ~ 0.85 m at z = -4.60 m!)
        ArrangementPose tpose{};
        tpose.reset(bp.arrangement);
        const float saw_pitch = -25.0f * kDegToRad;
        tpose.local_delta[tx240_cfg::kPartBoomAssembly].rot = quat_from_axis_angle({1.0f, 0.0f, 0.0f}, saw_pitch);
        apply_tx240_articulation_pose(bp.arrangement, saw_pitch, op_l, tpose);
        Vec3d seg_s{}, seg_e{};
        assert(compute_tool_cutter_world_segment(
            bp.tree_interaction.cutter, tpose, {0.0, 0.0, 0.0}, quat_to_mat3(quat_identity()), seg_s, seg_e));

        TreeInteractionInput tin{};
        tin.spec = bp.tree_interaction;
        tin.veh_pos = {0.0, 0.0, 0.0};
        tin.veh_vel = {0.0f, 0.0f, 1.2f};
        tin.veh_fwd = {0.0f, 0.0f, 1.0f};
        tin.veh_mass_kg = bp.undercarriage.mass_kg;
        tin.throttle_mag = 1.0f;
        tin.veh_aabb_min = {-1.35f, 0.0f, -2.40f};
        tin.veh_aabb_max = { 1.35f, 3.2f,  2.55f};
        tin.tool_active = true;
        tin.tool_start_world = seg_s;
        tin.tool_end_world = seg_e;
        tin.dt = 0.10f;

        TreeInteractionResult tres{};
        uint32_t total_felled = 0u, total_bucked = 0u;
        bool saw_chassis_push = false, saw_tool_saw = false;
        for (int step = 0; step < 40; ++step) {
            step_vehicle_tree_interaction(tin, tcb, tres);
            if (tres.touching_tree_chassis) saw_chassis_push = true;
            if (tres.sawing_tree_tool) saw_tool_saw = true;
            total_felled += tres.trees_felled;
            total_bucked += tres.logs_bucked;
            if (step == 0) {
                assert(tres.active_load > 0.50f);
                assert(tres.drag_force_n > 5000.0f);
            }
        }
        assert(saw_chassis_push && saw_tool_saw);
        assert(tw.wakes == 2u);    // Woke both Tree 0 (push) & Tree 1 (boom saw)!
        assert(total_felled == 2u && tw.cuts == 2u);
        assert(total_bucked == 1u && tw.splits == 1u && tw.removes == 0u);
        assert(tw.last_cut_lo > 0.40f && tw.last_cut_hi < 0.60f && tw.last_cut_hi > tw.last_cut_lo);
        assert(tw.impulses > 2u);
    }

    // 13) TX240 Full 16-Player MP (0xF4 Live + 0xF7 Late-Join Snapshot) Replication & Remote Dig SFX
    {
        struct TxNetHub {
            VehicleFrameworkWorld* peers[3]{};
            int32_t sender_slot = 0;
        };
        static VehicleFrameworkWorld host_w{}, peer1_w{}, peer2_w{};
        host_w.init_defaults();  host_w.local_player_slot = 0;
        peer1_w.init_defaults(); peer1_w.local_player_slot = 1;
        peer2_w.init_defaults(); peer2_w.local_player_slot = 2;

        TxNetHub hub{};
        hub.peers[0] = &host_w;
        hub.peers[1] = &peer1_w;
        hub.peers[2] = &peer2_w;

        struct TxSendCtx { TxNetHub* hub; int32_t self; };
        TxSendCtx ctx0{&hub, 0}, ctx1{&hub, 1}, ctx2{&hub, 2};
        auto send_cb = [](int32_t target, int32_t exclude, bool /*rel*/,
                          const uint8_t* data, size_t len, void* uctx) {
            auto* sc = static_cast<TxSendCtx*>(uctx);
            for (int32_t p = 0; p < 3; ++p) {
                if (!sc->hub->peers[p]) continue;
                if (target >= 0 && p != target) continue;
                if (target < 0 && p == exclude) continue;
                if (p == sc->self) continue;
                sc->hub->peers[p]->handle_net_packet(sc->self, data, len);
            }
        };
        host_w.net_send_fn = send_cb;  host_w.net_send_ctx = &ctx0;
        peer1_w.net_send_fn = send_cb; peer1_w.net_send_ctx = &ctx1;
        peer2_w.net_send_fn = send_cb; peer2_w.net_send_ctx = &ctx2;

        // Disconnect peer2 initially to simulate late join on 0xF7!
        hub.peers[2] = nullptr;

        const uint32_t uid = host_w.spawn_vehicle(0, "dt_trencher_tx240", {5.0, 0.05, 5.0}, 0.25f, false, true);
        assert(uid != 0u);
        assert(host_w.enter_seat(uid, 0, true));
        const int32_t hs = host_w.find_vehicle_slot_by_uid(uid);
        const int32_t p1s = peer1_w.find_vehicle_slot_by_uid(uid);
        assert(hs >= 0 && p1s >= 0);

        auto& vh = host_w.vehicles[hs];
        vh.anim.actuator_val[0] = -0.62f;
        vh.anim.actuator_val[1] = 0.95f;
        vh.anim.actuator_val[3] = 0.90f;
        vh.anim.actuator_val[4] = -0.38f;
        vh.trencher.cab_elev_m = 0.64f;
        vh.trencher.cab_elev_target = 1u;
        vh.trencher.crumber_stowed = 1u;
        vh.trencher.depth_hold_enabled = 1u;
        vh.trencher.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
        vh.trencher.conveyor_dir = 1;
        vh.trencher.sawing_rock = 1u;
        vh.trencher.cut_load_norm = 0.78f;
        vh.trencher.live_trench_depth_m = 1.45f;
        vh.push_sfx_event(kSfxEvtChainClutch | kSfxEvtBoomGroundThud);

        // Emit live 0xF4 packet from Host -> Peer 1
        ++host_w.sim_tick;
        host_w.emit_state_packet(vh, 0.0f, 0.45f, 0.45f, -1, -2, false, false);
        vh.mp_pending_sfx_mask = 0u;

        auto& vp1 = peer1_w.vehicles[p1s];
        assert(std::fabs(vp1.anim.actuator_val[4] - (-0.38f)) < 0.005f);
        assert(std::fabs(vp1.trencher.cab_elev_m - 0.64f) < 0.01f);
        assert(vp1.trencher.cab_elev_target == 1u);
        assert(vp1.trencher.crumber_stowed == 1u);
        assert(vp1.trencher.depth_hold_enabled == 1u);
        assert(vp1.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut));
        assert(vp1.trencher.conveyor_dir == 1);
        assert(vp1.trencher.sawing_rock == 1u);
        assert(std::fabs(vp1.trencher.cut_load_norm - 0.78f) < 0.01f);
        assert(std::fabs(vp1.trencher.live_trench_depth_m - 1.45f) < 0.02f);
        assert((vp1.sfx_oneshot_mask & kSfxEvtChainClutch) != 0u);
        assert((vp1.sfx_oneshot_mask & kSfxEvtBoomGroundThud) != 0u);

        // Step remote Peer 1 -> verify chain_dig_earth SFX envelope ramps UP and cab/conveyor visual pose matches!
        for (int s = 0; s < 25; ++s) {
            peer1_w.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        assert(vp1.trencher.sfx_env_chain_dig > 0.45f);
        assert(std::fabs(vp1.pose.model_space[tx240_cfg::kPartConveyorFrame].pos.x - (-0.38f)) < 0.02f);
        assert(std::fabs(vp1.pose.model_space[tx240_cfg::kPartRopsCab].pos.y - (tx240_cfg::kCabPivot.y + 0.64f)) < 0.03f);

        // Late-join Peer 2 requests full 0xF7 snapshot from Host!
        hub.peers[2] = &peer2_w;
        vh.push_sfx_event(kSfxEvtHorn); // Must NOT replay on 0xF7 snapshot!
        peer2_w.request_full_sync_from_host();
        const int32_t p2s = peer2_w.find_vehicle_slot_by_uid(uid);
        assert(p2s >= 0);
        const auto& vp2 = peer2_w.vehicles[p2s];
        assert(std::fabs(vp2.anim.actuator_val[4] - (-0.38f)) < 0.005f);
        assert(std::fabs(vp2.trencher.cab_elev_m - 0.64f) < 0.01f);
        assert(vp2.trencher.cab_elev_target == 1u);
        assert(vp2.trencher.crumber_stowed == 1u);
        assert(vp2.trencher.depth_hold_enabled == 1u);
        assert(vp2.trencher.chain_mode == static_cast<uint8_t>(TrencherChainMode::Cut));
        assert(vp2.trencher.conveyor_dir == 1);
        assert(vp2.trencher.sawing_rock == 1u);
        assert(std::fabs(vp2.trencher.cut_load_norm - 0.78f) < 0.01f);
        assert(std::fabs(vp2.trencher.live_trench_depth_m - 1.45f) < 0.02f);
        assert((vp2.sfx_oneshot_mask & kSfxEvtHorn) == 0u);
        // Immediate snapshot pose check on frame 0 without stepping!
        assert(std::fabs(vp2.pose.model_space[tx240_cfg::kPartConveyorFrame].pos.x - (-0.38f)) < 0.02f);
        assert(std::fabs(vp2.pose.model_space[tx240_cfg::kPartRopsCab].pos.y - (tx240_cfg::kCabPivot.y + 0.64f)) < 0.02f);
    }

    // 14) TX240 Bumps & Barriers (Solid Jolt OBB-vs-Heightfield):
    //     Range 1 Creep (0.90 m/s), boom at +4 deg -> crosses 16 cm & 25 cm terrain lips in BOTH forward & reverse,
    //     while a 60 cm solid vertical barrier blocks cleanly!
    {
        struct TxSolidBody {
            uint32_t id = 0xFFFFFFFFu;
            Vec3d pos{};
            Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
            Vec3 vel{};
            Vec3 ang_vel{};
            Vec3 com_local{};
            float mass = 24000.0f;
            Vec3 I_local{100000.0f, 100000.0f, 100000.0f};

            void init_from(const VehicleInstance& v, uint32_t bid) {
                id = bid;
                pos = v.pos; rot = v.rot; vel = v.vel; ang_vel = v.ang_vel;
                com_local = v.undercarriage.com_local;
                mass = v.undercarriage.mass_kg;
                I_local = {
                    mass * v.undercarriage.inertia_radius_m.x * v.undercarriage.inertia_radius_m.x,
                    mass * v.undercarriage.inertia_radius_m.y * v.undercarriage.inertia_radius_m.y,
                    mass * v.undercarriage.inertia_radius_m.z * v.undercarriage.inertia_radius_m.z,
                };
            }
            void add_pt_imp(const Vec3& imp, const Vec3d& pt) {
                vel += imp * (1.0f / mass);
                const Mat3 b = quat_to_mat3(rot);
                const Vec3d com_w = pos + b.mul(com_local);
                const Vec3 r{
                    static_cast<float>(pt.x - com_w.x),
                    static_cast<float>(pt.y - com_w.y),
                    static_cast<float>(pt.z - com_w.z),
                };
                add_ang_imp(cross(r, imp));
            }
            void add_ang_imp(const Vec3& aimp) {
                const Mat3 b = quat_to_mat3(rot);
                const Vec3 il = b.mul_transpose(aimp);
                const Vec3 dw{il.x / I_local.x, il.y / I_local.y, il.z / I_local.z};
                ang_vel += b.mul(dw);
            }
            void integrate(float dt) {
                vel.y -= 9.81f * dt;
                vel = vel * (1.0f - 0.05f * dt);
                ang_vel = ang_vel * (1.0f - 0.25f * dt);
                const Mat3 b0 = quat_to_mat3(rot);
                const Vec3d com0 = pos + b0.mul(com_local);
                const Vec3d com1{
                    com0.x + static_cast<double>(vel.x * dt),
                    com0.y + static_cast<double>(vel.y * dt),
                    com0.z + static_cast<double>(vel.z * dt),
                };
                const float wl = length(ang_vel);
                if (wl > 1e-6f) {
                    const Quat dq = quat_from_axis_angle(ang_vel * (1.0f / wl), wl * dt);
                    rot = quat_normalize(quat_mul(dq, rot));
                }
                const Mat3 b1 = quat_to_mat3(rot);
                const Vec3 coff = b1.mul(com_local);
                pos = {
                    com1.x - static_cast<double>(coff.x),
                    com1.y - static_cast<double>(coff.y),
                    com1.z - static_cast<double>(coff.z),
                };
            }
            void resolve_solid_obbs_vs_heightfield(
                const DtJoltChildShapeDesc* shapes, uint32_t shape_cnt,
                TerrainHeightFn tf, void* tctx
            ) {
                const float inv_m = 1.0f / mass;
                const Vec3 inv_I{1.0f / I_local.x, 1.0f / I_local.y, 1.0f / I_local.z};
                static constexpr float kSamp3[3] = {-1.0f, 0.0f, 1.0f};
                for (int iter = 0; iter < 4; ++iter) {
                    const Mat3 basis = quat_to_mat3(rot);
                    const Vec3d com_w = pos + basis.mul(com_local);
                    for (uint32_t si = 0u; si < shape_cnt; ++si) {
                        const auto& s = shapes[si];
                        const Vec3 c_v{s.pos[0], s.pos[1], s.pos[2]};
                        const Quat q_v = quat_normalize({s.quat[0], s.quat[1], s.quat[2], s.quat[3]});
                        const Mat3 sm = quat_to_mat3(q_v);
                        const Vec3 ax = basis.mul(sm.right());
                        const Vec3 ay = basis.mul(sm.up());
                        const Vec3 az = basis.mul(sm.forward());
                        const Vec3d c_w = pos + basis.mul(c_v);

                        for (float su : kSamp3) {
                            for (float sv : kSamp3) {
                                for (float sw : kSamp3) {
                                    if (su == 0.0f && sv == 0.0f && sw == 0.0f) continue;
                                    const Vec3 off = ax * (su * s.extents[0])
                                                   + ay * (sv * s.extents[1])
                                                   + az * (sw * s.extents[2]);
                                    const Vec3d p_w = c_w + off;
                                    const float gy = tf(p_w.x, p_w.z, static_cast<float>(p_w.y) + 1.0f, tctx);
                                    if (!isfinite_f(gy)) continue;
                                    const float vpen = gy - static_cast<float>(p_w.y);
                                    if (vpen <= 0.0005f) continue;

                                    Vec3 nrm{0.0f, 1.0f, 0.0f};
                                    float depth = vpen;
                                    const Vec3 to_c_h{
                                        static_cast<float>(c_w.x - p_w.x), 0.0f, static_cast<float>(c_w.z - p_w.z)
                                    };
                                    const float hlen = length(to_c_h);
                                    bool side_wall = false;
                                    if (hlen > 0.05f && vpen > 0.04f) {
                                        const Vec3 dir_h = to_c_h * (1.0f / hlen);
                                        const float back_d = minf(0.25f, hlen);
                                        const float gy_back = tf(p_w.x + static_cast<double>(dir_h.x * back_d),
                                                                 p_w.z + static_cast<double>(dir_h.z * back_d),
                                                                 static_cast<float>(p_w.y) + 1.0f, tctx);
                                        if (isfinite_f(gy_back) && (gy - gy_back) > 0.12f && (gy_back < static_cast<float>(p_w.y) + 0.04f)) {
                                            side_wall = true;
                                            float lo = 0.0f, hi = back_d;
                                            for (int b = 0; b < 6; ++b) {
                                                const float mid = 0.5f * (lo + hi);
                                                const float gm = tf(p_w.x + static_cast<double>(dir_h.x * mid),
                                                                    p_w.z + static_cast<double>(dir_h.z * mid),
                                                                    static_cast<float>(p_w.y) + 1.0f, tctx);
                                                if (isfinite_f(gm) && gm > static_cast<float>(p_w.y) + 0.04f) lo = mid;
                                                else hi = mid;
                                            }
                                            nrm = dir_h;
                                            depth = hi;
                                        }
                                    }
                                    if (!side_wall) {
                                        constexpr double kEps = 0.04;
                                        float hx1 = tf(p_w.x + kEps, p_w.z, gy + 0.5f, tctx);
                                        float hx0 = tf(p_w.x - kEps, p_w.z, gy + 0.5f, tctx);
                                        float hz1 = tf(p_w.x, p_w.z + kEps, gy + 0.5f, tctx);
                                        float hz0 = tf(p_w.x, p_w.z - kEps, gy + 0.5f, tctx);
                                        if (!isfinite_f(hx1)) hx1 = gy;
                                        if (!isfinite_f(hx0)) hx0 = gy;
                                        if (!isfinite_f(hz1)) hz1 = gy;
                                        if (!isfinite_f(hz0)) hz0 = gy;
                                        const float inv2e = 1.0f / static_cast<float>(2.0 * kEps);
                                        nrm = normalize_or({-(hx1 - hx0) * inv2e, 1.0f, -(hz1 - hz0) * inv2e}, {0.0f, 1.0f, 0.0f});
                                        if (nrm.y < 0.45f) nrm = normalize_or({nrm.x, 0.45f, nrm.z}, {0.0f, 1.0f, 0.0f});
                                        depth = vpen * nrm.y;
                                    }

                                    const Vec3 r{
                                        static_cast<float>(p_w.x - com_w.x),
                                        static_cast<float>(p_w.y - com_w.y),
                                        static_cast<float>(p_w.z - com_w.z),
                                    };
                                    const Vec3 pt_vel = vel + cross(ang_vel, r);
                                    const float vn = dot(pt_vel, nrm);
                                    const float m_eff = compute_effective_mass_along(r, nrm, basis, inv_m, inv_I);
                                    if (vn < 0.0f) {
                                        const float jn = -vn * m_eff;
                                        add_pt_imp(nrm * jn, p_w);
                                        const Vec3 vt = pt_vel - nrm * vn;
                                        const float vt_len = length(vt);
                                        if (vt_len > 1e-4f) {
                                            const Vec3 tdir = vt * (1.0f / vt_len);
                                            const float mt = compute_effective_mass_along(r, tdir, basis, inv_m, inv_I);
                                            const float jt = minf(vt_len * mt, 0.14f * jn);
                                            add_pt_imp(tdir * (-jt), p_w);
                                        }
                                    }
                                    if (depth > 0.001f) {
                                        const float corr = (depth - 0.001f) * 0.65f;
                                        pos.x += static_cast<double>(nrm.x * corr);
                                        pos.y += static_cast<double>(nrm.y * corr);
                                        pos.z += static_cast<double>(nrm.z * corr);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        };

        auto run_tx_lip_test = [](float step_h, bool reverse_dir, int ticks) -> Vec3d {
            struct LipCtx { float h; bool rev; } lctx{step_h, reverse_dir};
            auto lip_fn = [](double, double z, float, void* ctx) -> float {
                const auto* c = static_cast<const LipCtx*>(ctx);
                if (!c->rev) return (z >= 3.0) ? c->h : 0.0f;
                return (z <= -3.0) ? c->h : 0.0f;
            };
            static VehicleFrameworkWorld tw{};
            tw.init_defaults();
            tw.grain_system_live = true;
            const uint32_t uid = tw.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.02, 0.0}, 0.0f, false, false);
            assert(uid != 0u && tw.enter_seat(uid, 0, false));
            const int32_t slot = tw.find_vehicle_slot_by_uid(uid);
            auto& tv = tw.vehicles[slot];
            const auto& tbp = tw.blueprints[tv.blueprint_idx];

            assert(std::fabs(tbp.collision.min_hull_bottom_y - 0.22f) < 1e-4f);
            assert(tbp.collision.shape_count <= kMaxCollidersPerVehicle);

            TxSolidBody body{};
            body.init_from(tv, 9400u);
            tv.jolt_solid_body_id = body.id;
            tv.jolt_dynamic_active = 1u;
            tv.jolt_com_local = body.com_local;
            tw.jolt_impulse_sink.ctx = &body;
            tw.jolt_impulse_sink.add_impulse_at_point = [](uint32_t, const Vec3& imp, const Vec3d& pt, void* ctx) {
                static_cast<TxSolidBody*>(ctx)->add_pt_imp(imp, pt);
            };
            tw.jolt_impulse_sink.add_angular_impulse = [](uint32_t, const Vec3& aimp, void* ctx) {
                static_cast<TxSolidBody*>(ctx)->add_ang_imp(aimp);
            };

            // Boom at +4 deg default transport pitch, Range 1 Creep (0.90 m/s)
            tw.set_speed_range(uid, 0u);
            tv.anim.actuator_val[0] = tx240_cfg::kBoomPitchDefaultRad;
            tv.controls.throttle = 1.0f;
            tv.controls.reverse_gear = reverse_dir ? 1u : 0u;
            DtJoltChildShapeDesc shapes[kMaxCollidersPerVehicle]{};

            for (int step = 0; step < ticks; ++step) {
                tv.pos = body.pos; tv.rot = body.rot; tv.vel = body.vel; tv.ang_vel = body.ang_vel;
                tw.step_fixed_tick(1.0f / 60.0f, lip_fn, &deep_water, &lctx);
                const uint32_t sn = tbp.collision.export_jolt_solid_shapes(
                    tv.pose, shapes, kMaxCollidersPerVehicle, true, tv.jolt_boom_cutting_mode != 0u);
                body.integrate(1.0f / 60.0f);
                body.resolve_solid_obbs_vs_heightfield(shapes, sn, lip_fn, &lctx);
                tw.apply_jolt_dynamic_post_step(static_cast<uint32_t>(slot), body.pos, body.rot, body.vel, body.ang_vel, 1.0f / 60.0f);
                assert(quat_to_mat3(tv.rot).up().y > 0.85f);
            }
            return tv.pos;
        };

        // 16 cm terrain lip: crosses cleanly in Range 1 Creep BOTH forward (+Z) and reverse (-Z)
        {
            const Vec3d p_fwd = run_tx_lip_test(0.16f, false, 480);
            assert(p_fwd.z > 4.6 && p_fwd.y > 0.12);
            const Vec3d p_rev = run_tx_lip_test(0.16f, true, 480);
            assert(p_rev.z < -4.6 && p_rev.y > 0.12);
        }
        // 25 cm terrain lip: crosses cleanly in Range 1 Creep BOTH forward (+Z) and reverse (-Z)
        {
            const Vec3d p_fwd = run_tx_lip_test(0.25f, false, 540);
            assert(p_fwd.z > 4.6 && p_fwd.y > 0.20);
            const Vec3d p_rev = run_tx_lip_test(0.25f, true, 540);
            assert(p_rev.z < -4.6 && p_rev.y > 0.20);
        }
        // 60 cm solid vertical barrier: solidly blocks BOTH forward and reverse!
        {
            const Vec3d b_fwd = run_tx_lip_test(0.60f, false, 360);
            assert(b_fwd.z < 1.35 && b_fwd.y < 0.25);
            const Vec3d b_rev = run_tx_lip_test(0.60f, true, 360);
            assert(b_rev.z > -1.35 && b_rev.y < 0.25);
        }
    }

    // 15) TX240 outward cab door swing (-Y hinge, +X outward) & safe dismount clearance (cab lowered & raised)
    {
        auto flat_ground = [](double, double, float, void*) -> float { return 0.0f; };
        auto dry_water   = [](double, double, float, void*) -> float { return -50.0f; };
        // A blocked manual command must cancel Depth Hold only once the lap bar permits motion.
        {
            VehicleFrameworkWorld w{};
            w.init_defaults();
            const uint32_t uid = w.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.0, 0.0}, 0.0f, false, false);
            assert(uid != 0u && w.enter_seat(uid, 0, false));
            auto& tv = w.vehicles[w.find_vehicle_slot_by_uid(uid)];
            tv.op.lap_bar_rad = 0.20f;
            tv.op.lap_bar_up_target = 1u;
            tv.trencher.depth_hold_enabled = 1u;
            tv.controls.actuator_cmd[0] = 0.25f;
            auto tick = [&] { w.step_fixed_tick(1.0f / 60.0f, flat_ground, dry_water, nullptr); };
            tick();
            assert(tv.op.hydraulics_interlocked && tv.trencher.depth_hold_enabled);
            tv.op.lap_bar_up_target = 0u;
            for (int i = 0; i < 10 && tv.op.hydraulics_interlocked; ++i) tick();
            assert(!tv.op.hydraulics_interlocked && !tv.trencher.depth_hold_enabled);
            assert(tv.trencher.smooth_boom_cmd > 0.0f);
        }
        for (int elevated = 0; elevated < 2; ++elevated) {
            VehicleFrameworkWorld w{};
            w.init_defaults();
            const uint32_t uid = w.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.0, 0.0}, 0.0f, false, false);
            assert(uid != 0u);
            assert(w.enter_seat(uid, 0, false));
            auto& tv = w.vehicles[w.find_vehicle_slot_by_uid(uid)];
            const auto& tbp = w.blueprints[tv.blueprint_idx];

            if (elevated != 0) {
                tv.trencher.cab_elev_target = 1u;
                for (int i = 0; i < 160; ++i) w.step_fixed_tick(1.0f / 60.0f, flat_ground, dry_water, nullptr);
                assert(tv.trencher.cab_elev_m > tx240_cfg::kCabElevationMaxM - 0.02f);
            } else {
                w.step_fixed_tick(1.0f / 60.0f, flat_ground, dry_water, nullptr);
                assert(tv.trencher.cab_elev_m < 0.01f);
            }

            // Closed door: free rearward edge (-Z in door local) sits flush along hinge X
            const Vec3 hinge_closed = tv.pose.point_in_vehicle_space(tx240_cfg::kPartCabDoor, {0.0f, 0.0f, 0.0f});
            const Vec3 edge_closed  = tv.pose.point_in_vehicle_space(tx240_cfg::kPartCabDoor, {0.0f, 0.0f, -0.75f});
            assert(std::fabs(edge_closed.x - hinge_closed.x) < 0.02f);

            // Dismounting opens cab door (door_open_target = 1u) and steps Actuator2 to kCabDoorMaxRad (72 deg)
            assert(w.exit_seat(uid, 0, false));
            assert(tv.op.door_open_target == 1u);
            for (int i = 0; i < 120; ++i) w.step_fixed_tick(1.0f / 60.0f, flat_ground, dry_water, nullptr);
            assert(tv.anim.actuator_val[2] > tx240_cfg::kCabDoorMaxRad - 0.02f);

            const Vec3 hinge_open = tv.pose.point_in_vehicle_space(tx240_cfg::kPartCabDoor, {0.0f, 0.0f, 0.0f});
            const Vec3 edge_open  = tv.pose.point_in_vehicle_space(tx240_cfg::kPartCabDoor, {0.0f, 0.0f, -0.75f});
            // Free edge MUST swing OUTWARD toward vehicle left (+X > hinge_x + 0.65 m), never inward (-X)!
            assert(edge_open.x > hinge_open.x + 0.65f);
            assert(std::fabs(edge_open.y - hinge_open.y) < 0.02f);

            // Safe dismount position lands outside left track (+1.375) and clears all solid colliders & terrain
            const Vec3d exit_w = compute_safe_dismount_position(
                tbp.collision, tv.pose, tv.pos, tv.rot,
                tbp.arrangement.seats[0].exit_offset, flat_ground, nullptr);
            assert(exit_w.x >= 2.05);
            assert(exit_w.y >= 0.14 && exit_w.y <= 0.60);
            assert(!capsule_overlaps_solid_vehicle_shapes(
                tbp.collision, tv.pose, tv.pos, quat_to_mat3(tv.rot), exit_w));
        }
    }

    // 16. Pack registration lifecycle: VF gates pack_slug blueprints until register_vehicle_pack()
    // activates them, and manifest pins allow_unknown_build + vehicle-framework version floor so
    // newer Vehicle Framework updates never strand tx240-trencher behind UnsupportedBuild.
    {
        VehicleFrameworkWorld w{};
        w.init_defaults();
        const int32_t bp_idx = w.find_blueprint_index("dt_trencher_tx240");
        assert(bp_idx >= 0);
        // Mirror vehicle-framework dt_mod_init gating of pack_slug blueprints.
        for (uint32_t i = 0u; i < w.blueprint_count; ++i) {
            if (!w.blueprints[i].is_external_plugin && w.blueprints[i].meta.pack_slug[0] != '\0') {
                w.blueprints[i].valid = 0u;
            }
        }
        assert(w.blueprints[bp_idx].valid == 0u);
        assert(w.find_blueprint_index("dt_trencher_tx240") == -1);
        assert(w.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.0, 0.0}, 0.0f, false, false) == 0u);

        // Registering the standalone pack unlocks dt_trencher_tx240 for all 16 slots and sets pack dir.
        w.set_blueprint_pack_dir(static_cast<uint32_t>(bp_idx), "mods/tx240-trencher");
        assert(w.activate_vehicle_pack("dt_trencher_tx240"));
        assert(w.blueprints[bp_idx].valid == 1u);
        assert(w.find_blueprint_index("dt_trencher_tx240") == bp_idx);
        assert(cstr_eq(w.get_blueprint_pack_dir(static_cast<uint32_t>(bp_idx)), "mods/tx240-trencher"));
        for (int32_t slot = 0; slot < static_cast<int32_t>(kMaxPlayers16); ++slot) {
            assert(w.player_owns_blueprint(slot, static_cast<uint32_t>(bp_idx)));
        }
        const uint32_t uid = w.spawn_vehicle(0, "dt_trencher_tx240", {0.0, 0.0, 0.0}, 0.0f, false, false);
        assert(uid != 0u);

        // Verify tx240-trencher/mod.json keeps allow_unknown_build + vehicle-framework version floor.
        std::string mod_json_path;
        std::FILE* mf = nullptr;
        for (const char* cand : {
                 "mods/tx240-trencher/mod.json",
                 "../mod.json",
                 "../../mods/tx240-trencher/mod.json"}) {
            mf = std::fopen(cand, "rb");
            if (mf) {
                mod_json_path = cand;
                break;
            }
        }
        assert(mf != nullptr && !mod_json_path.empty());
        std::string mj;
        char buf[1024];
        while (size_t n = std::fread(buf, 1, sizeof(buf), mf)) mj.append(buf, n);
        std::fclose(mf);
        assert(mj.find("\"allow_unknown_build\": true") != std::string::npos);
        assert(mj.find("\"requires_versions\"") != std::string::npos);
        assert(mj.find("\"vehicle-framework\": \"0.2.0\"") != std::string::npos);
    }

    std::printf("ALL STRATA TX240 TRENCHER TESTS PASSED (16/16 suites)!\n");
    return 0;
}
