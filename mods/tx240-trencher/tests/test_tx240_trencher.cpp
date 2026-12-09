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

float flat_terrain(double, double, float, void*) { return 0.0f; }
float uphill_terrain(double, double z, float, void*) { return static_cast<float>(z) * 0.28f; } // ~15.6 deg uphill climb
float deep_water(double, double, float, void*) { return -50.0f; }

struct MockTrenchWorld {
    uint32_t material_id = 12u;   // Default real Dirt Town dirt (mat_id 12)
    float cut_pa = 100000.0f;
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
};

float mock_dig_cb(double, double, float target_y, float radius_m, uint32_t* out_mat, void* ud) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    if (out_mat) *out_mat = mw->material_id;
    if (mw->terrain_locked) return 0.0f;
    if (target_y >= 0.0f) return 0.0f;
    const float depth = -target_y;
    const float vol = depth * (3.14159f * radius_m * radius_m) * 0.65f;
    ++mw->dig_calls;
    mw->total_carved_m3 += vol;
    return vol;
}

bool mock_mat_query_cb(double, double, uint32_t* out_mat, float* out_pa, void* ud) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    if (out_mat) *out_mat = mw->material_id;
    if (out_pa) *out_pa = mw->cut_pa;
    return true;
}

bool mock_grain_spawn_cb(void* ud, const float pos[3], const float vel[3], uint32_t) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    if (mw->grains_saturated) return false;
    assert(std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]));
    assert(std::isfinite(vel[0]) && std::isfinite(vel[1]) && std::isfinite(vel[2]));
    ++mw->spawned_grains;
    mw->sum_spawn_x += pos[0];
    mw->sum_spawn_y += pos[1];
    mw->sum_spawn_vx += vel[0];
    mw->sum_spawn_vy += vel[1];
    if (vel[1] < mw->min_spawn_vy) mw->min_spawn_vy = vel[1];
    return true;
}

void mock_deposit_cb(double x, double, float, uint32_t, float vol_m3, void* ud) {
    auto* mw = static_cast<MockTrenchWorld*>(ud);
    ++mw->deposit_calls;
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
    assert(std::fabs(bp.undercarriage.pivot_turn_rate_rad - 1.32f) < 1e-4f);
    assert(std::fabs(bp.anim_rig.actuators[0].max_rate_per_s - 0.56f) < 1e-4f);
    assert(bp.default_contact_kind == DT_ENG_CONTACT_STEEL_TRACKS);
    assert(bp.collision.probe_count == 8u);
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
        assert(tr.dig_drag_n > 1000.0f && tr.dig_drag_n <= tx240_cfg::kOperatingMassKg * 9.81f * 0.121f);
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

        // 4d. Real Dirt Town rock (mat 6) & quartz (mat 13): 0.35x carbide rock-saw + sawing_rock flag + high load!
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
            for (int step = 0; step < 30; ++step) {
                step_tx240_trenching(
                    bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.30f}, false, 1.0f / 60.0f,
                    &flat_terrain, nullptr, &mock_dig_cb, &mw_rock, &mock_grain_spawn_cb, &mw_rock,
                    &mock_deposit_cb, &mw_rock, &mock_mat_query_cb, &mw_rock, tr_rock
                );
            }
            assert(tr_rock.sawing_rock == 1u);
            assert(mw_rock.total_carved_m3 > 0.02f);
            assert(mw_rock.total_carved_m3 < mw.total_carved_m3 * 0.50f);
            assert(tr_rock.cut_load_norm > 0.80f);
        }

        // 4e. Protected asphalt (mat 3) & concrete (mat 8) -> strictly REFUSED!
        for (uint32_t hard_mat : {3u, 8u}) {
            MockTrenchWorld mw_conc{};
            mw_conc.material_id = hard_mat;
            mw_conc.cut_pa = 5000000.0f;
            TrencherState tr_c{};
            tr_c.reset_defaults();
            tr_c.chain_mode = static_cast<uint8_t>(TrencherChainMode::Cut);
            tr_c.chain_speed_mps = tx240_cfg::kChainCutSpeedMps;
            const TrencherStepResult rc = step_tx240_trenching(
                bp, pose, {0.0, 0.0, 0.0}, quat_identity(), {0.0f, 0.0f, 0.25f}, false, 1.0f / 60.0f,
                &flat_terrain, nullptr, &mock_dig_cb, &mw_conc, &mock_grain_spawn_cb, &mw_conc,
                &mock_deposit_cb, &mw_conc, &mock_mat_query_cb, &mw_conc, tr_c
            );
            assert(rc.carved_m3 == 0.0f);
            assert(mw_conc.dig_calls == 0u);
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

        // Range 1 (Creep = 0.90 m/s) forward drive + throaty 1,780..2,200 RPM diesel governor!
        world.set_speed_range(uid, 0u);
        v.controls.throttle = 1.0f;
        for (int s = 0; s < 120; ++s) {
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        assert(v.current_speed_mps > 0.72f && v.current_speed_mps < 1.02f);
        assert(v.current_rpm >= 1760.0f && v.current_rpm <= 2205.0f);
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

        // Unstoppable 380 kN uphill + heavy trenching load test (15.6 deg climb + full cut load NEVER stalls!)
        {
            static VehicleFrameworkWorld hill_world{};
            hill_world.init_defaults();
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
                hv.trencher.dig_drag_n = tx240_cfg::kOperatingMassKg * 9.81f * 0.12f;
                hill_world.step_all(1.0f / 60.0f, &uphill_terrain, &deep_water, nullptr);
            }
            const float up_spd = dot(hv.vel, quat_to_mat3(hv.rot).forward());
            assert(up_spd > 0.85f);          // Steady unstoppable uphill trenching feed!
            assert(hv.pos.z > 2.0);          // Actually climbed well uphill!
            assert(hv.current_rpm >= 1950.0f && hv.current_rpm <= 2205.0f); // Full throaty diesel surge!
        }

        // 0.13 s smooth hydraulic spool-valve ramp + crumber auto-deploy & manual B fold
        {
            v.controls.throttle = 0.0f;
            v.vel = {};
            v.controls.actuator_cmd[0] = -1.0f;
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
            assert(v.trencher.smooth_boom_cmd < -0.10f && v.trencher.smooth_boom_cmd > -0.55f); // Smooth start, NOT binary!
            for (int s = 0; s < 140; ++s) {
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

        // Zero-turn pivot at standstill (hits full authoritative tracked yaw rate cleanly!)
        v.controls.throttle = 0.0f;
        v.vel = {};
        v.controls.steer = 1.0f;
        const float yaw_before = v.yaw;
        for (int s = 0; s < 60; ++s) {
            world.step_all(1.0f / 60.0f, &flat_terrain, &deep_water, nullptr);
        }
        assert(std::fabs(wrap_pi(v.yaw - yaw_before)) > 0.45f);
        assert(quat_to_mat3(v.rot).up().y > 0.990f);

        // Wire compatibility & VFSV v2 save/load roundtrip
        static_assert(sizeof(VfStateSyncPacket) <= 128u);
        static_assert(sizeof(VfSavedVehicleRecord) == 160u);
        static VfSaveSnapshot snap{};
        v.anim.actuator_val[0] = -0.45f;
        world.export_save_snapshot(0x12345678u, snap);
        assert(snap.vehicle_count == 1u);
        assert(std::fabs(snap.vehicles[0].actuators[0] - (-0.45f)) < 1e-4f);

        static VehicleFrameworkWorld world2{};
        world2.init_defaults();
        const uint32_t restored = world2.import_save_snapshot(snap, &flat_terrain, nullptr);
        assert(restored == 1u);
        const int32_t s2 = world2.find_vehicle_slot_by_uid(uid);
        assert(s2 >= 0);
        assert(std::fabs(world2.vehicles[s2].anim.actuator_val[0] - (-0.45f)) < 1e-4f);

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

        // 9) TX240 Streamlined 5-Row Vanilla Cream-Paper HUD View Model (KB+M and PAD) + CAB UP / LOCKED badge
        {
            v.op.hydraulics_interlocked = 0u;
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
            assert(vm_kb.status_count == 5u);
            assert(cstr_eq(vm_kb.status[0].label, "RANGE"));
            assert(cstr_eq(vm_kb.status[1].label, "DEPTH"));
            assert(cstr_eq(vm_kb.status[2].label, "CHAIN"));
            assert(cstr_eq(vm_kb.status[3].label, "CONV"));
            assert(cstr_eq(vm_kb.status[4].label, "LOAD"));
            assert(std::strstr(vm_kb.status[4].value, "CAB UP") != nullptr);
            assert(vm_kb.control_count == 8u);
            assert(vm_pad.control_count == 8u);

            // Safety-lock badge check
            v.op.hydraulics_interlocked = 1u;
            build_vehicle_hud_model(v, bp, false, vm_kb);
            assert(cstr_eq(vm_kb.status[4].value, "LOCKED"));
            assert(vm_kb.alert_banner[0] != '\0');
            v.op.hydraulics_interlocked = 0u;
        }
    }

    // 10) TX240 v2 Engine Governor Config (1780..2200 RPM), Smooth 0.14s/0.50s Envelopes, TOML & 14-WAV Mixer!
    {
        assert(std::fabs(kTx240DieselI6Config.engage_rpm - 1780.0f) < 1e-3f);
        assert(std::fabs(kTx240DieselI6Config.load_rpm_surge - 440.0f) < 1e-3f);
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
        assert(std::fabs(acfg.engine_cfg.idle_rpm - 850.0f) < 1.0f);
        assert(std::fabs(acfg.engine_cfg.redline_rpm - 2200.0f) < 1.0f);
        assert(acfg.sfx_count == kTx240SfxCount);

        FileLoadCtx fctx{tx_dir};
        dt_vf_audio::VehicleSfxMixer mixer{};
        mixer.load_fn = &host_load_sfx;
        mixer.free_fn = &host_free_sfx;
        mixer.file_ctx = &fctx;
        mixer.apply_tx240_toml_config(acfg);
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

    std::printf("ALL STRATA TX240 TRENCHER TESTS PASSED (10/10 suites)!\n");
    return 0;
}
