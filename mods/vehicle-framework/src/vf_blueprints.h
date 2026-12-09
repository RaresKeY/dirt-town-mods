#pragma once
/* Dirt Town Vehicle Framework — Vehicle Blueprints (vf_blueprints.h)
 *
 * Ready-to-run vehicle definitions & external plugin adapters for:
 *   1. Quartz QH-400 Utility Helicopter ("qh400_helicopter") — bridges qh400-helicopter mod
 *   2. Compact Skidsteer Loader ("dt_skidsteer_compact")     — future skidsteer model ready
 *   3. Off-Road Sport Buggy ("dt_buggy_maverick")            — future Maverick X3-vibe buggy ready
 *
 * All blueprint initializers write directly into a caller-supplied VehicleBlueprint& so
 * Win64 freestanding DLL builds (-mno-stack-arg-probe) never allocate ~10 KiB stack frames.
 */

#include "dt_vehicle_framework_api.h"
#include "vf_animation.h"
#include "vf_arrangement.h"
#include "vf_chain_hooks.h"
#include "vf_collision.h"
#include "vf_locomotion.h"
#include "vf_paint.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kMaxBlueprints = 16u;
constexpr uint32_t kMaxAttachments = 16u;

struct AttachmentDef {
    char id[48];
    uint32_t id_hash;
    char display_name[64];
    char carrier_blueprint_id[48];
    uint32_t carrier_blueprint_hash;
    char tagline[128];
    uint32_t kind;           /* DtVfAttachmentKind */
    uint32_t price_credits;
    uint8_t modular_group;   /* 1..7 on carrier blueprint, or 0 for external-callback-only */
    uint8_t starts_unlocked; /* 1 = included with carrier on Dispatch -> Attachments, 0 = buy in Shop */
    uint8_t valid;
    uint8_t pad;
    DtVfExternalEquipFn ext_equip;
    void* ext_user_data;
};

inline void clear_attachment(AttachmentDef& att) {
    __builtin_memset(&att, 0, sizeof(att));
}

struct VehicleBlueprint {
    char id[48];
    uint32_t id_hash;
    char display_name[64];
    char engine_profile_id[40];  /* Profile ID in dt.engine_sounds, or empty if plugin-owned */
    uint32_t category;           /* DtVfCategory */
    uint32_t price_credits;
    float idle_rpm;              /* Per-blueprint cockpit tachometer zero */
    float redline_rpm;           /* Per-blueprint cockpit tachometer full-scale */
    uint8_t starts_unlocked;
    uint8_t is_external_plugin;
    uint8_t valid;
    uint8_t pad;

    UndercarriageSpec undercarriage;        /* Active default undercarriage */
    UndercarriageSpec stock_undercarriage;  /* Stock donor reuse preset */
    UndercarriageSpec custom_undercarriage; /* Custom mod wheel/track mesh preset */
    ArrangementDef arrangement;
    AnimationRigDef anim_rig;
    CollisionProfileDef collision;
    ChainHookProfileDef hooks;
    PaintProfileDef paint;

    // Optional external simulation & lifecycle bridge (e.g. qh400-helicopter)
    DtVfExternalSyncFn ext_sync;
    DtVfExternalPaintFn ext_paint;
    DtVfExternalSpawnFn ext_spawn;
    DtVfExternalDespawnFn ext_despawn;
    DtVfExternalSeatFn ext_seat;
    void* ext_user_data;
};

inline void clear_blueprint(VehicleBlueprint& bp) {
    __builtin_memset(&bp, 0, sizeof(bp));
}

/* 1. Quartz QH-400 Utility Helicopter Blueprint (bridges mods/qh400-helicopter) */
inline void init_qh400_helicopter_blueprint(VehicleBlueprint& bp) {
    clear_blueprint(bp);
    cstr_copy(bp.id, sizeof(bp.id), "qh400_helicopter");
    bp.id_hash = fnv1a_str(bp.id);
    cstr_copy(bp.display_name, sizeof(bp.display_name), "Quartz QH-400 Utility Helicopter");
    bp.engine_profile_id[0] = '\0'; // Uses QH-400 dedicated twin-turbine & rotor audio mixer
    bp.category = DT_VF_CAT_AVIATION;
    bp.price_credits = 0u;
    bp.idle_rpm = 120.0f;
    bp.redline_rpm = 460.0f; // Main rotor NR RPM scale
    bp.starts_unlocked = 1u;
    bp.is_external_plugin = 1u;
    bp.valid = 1u;

    bp.custom_undercarriage.locomotion_kind = DT_VF_LOCO_EXTERNAL;
    bp.custom_undercarriage.source = DT_VF_UNDER_CUSTOM_MESH;
    cstr_copy(bp.custom_undercarriage.custom_mesh_tag, sizeof(bp.custom_undercarriage.custom_mesh_tag), "qh400_mesh.qh4m");
    bp.custom_undercarriage.mass_kg = 1350.0f;
    bp.custom_undercarriage.max_speed_mps = 58.0f;
    bp.stock_undercarriage = bp.custom_undercarriage;
    bp.undercarriage = bp.custom_undercarriage;

    bp.arrangement.mesh_asset.format = MeshPackFormat::Qh4mV2;
    cstr_copy(bp.arrangement.mesh_asset.asset_path, sizeof(bp.arrangement.mesh_asset.asset_path), "assets/qh400_mesh.qh4m");

    // Hierarchical arrangement (root fuselage -> skids, mast, main rotor, tail boom, tail rotor, hook, gauges)
    int32_t p_hull = bp.arrangement.add_part("fuselage", -1, PartRole::Chassis, {0, 0, 0}, quat_identity(), 0u);
    int32_t p_cab = bp.arrangement.add_part("cabin_frame", p_hull, PartRole::Cabin, {0, 1.25f, -0.45f}, quat_identity(), 1u, 0u, 1u, kMatFlagPaintable | kMatFlagGlass);
    bp.arrangement.add_part("door_left", p_cab, PartRole::Door, {-0.75f, 0.0f, -0.10f}, quat_identity(), 0u, 1u, 1u, kMatFlagPaintable | kMatFlagGlass);
    bp.arrangement.add_part("door_right", p_cab, PartRole::Door, { 0.75f, 0.0f, -0.10f}, quat_identity(), 0u, 1u, 1u, kMatFlagPaintable | kMatFlagGlass);
    bp.arrangement.add_part("skid_gear", p_hull, PartRole::Custom, {0, 0.06f, -0.05f}, quat_identity(), 2u);
    int32_t p_mast = bp.arrangement.add_part("rotor_mast", p_hull, PartRole::Custom, {0, 2.55f, 0.0f}, quat_identity(), 2u);
    int32_t p_mrot = bp.arrangement.add_part("main_rotor", p_mast, PartRole::MainRotor, {0, 0.35f, 0.0f}, quat_identity(), 3u);
    int32_t p_boom = bp.arrangement.add_part("tail_boom", p_hull, PartRole::Boom, {0, 1.40f, 2.20f}, quat_identity(), 0u);
    int32_t p_trot = bp.arrangement.add_part("tail_rotor", p_boom, PartRole::TailRotor, {0.22f, 0.35f, 3.10f}, quat_identity(), 3u);
    int32_t p_hook = bp.arrangement.add_part("belly_hook_ring", p_hull, PartRole::HookRing, {0, 0.34f, 0.0f}, quat_identity(), 4u);
    int32_t p_g_nr = bp.arrangement.add_part("gauge_nr", p_cab, PartRole::GaugeNeedle, {-0.18f, 0.12f, -0.62f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    int32_t p_g_tq = bp.arrangement.add_part("gauge_tq", p_cab, PartRole::GaugeNeedle, { 0.18f, 0.12f, -0.62f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.default_module_mask = 0x02u; // Doors installed by default

    bp.arrangement.add_seat("pilot", p_cab, {0.38f, -0.15f, -0.35f}, {1.65f, 0.0f, -0.2f}, true, true);
    bp.arrangement.add_seat("copilot", p_cab, {-0.38f, -0.15f, -0.35f}, {-1.65f, 0.0f, -0.2f}, false, true);
    bp.arrangement.add_camera("chase", p_hull, {0, 2.4f, 0}, 68.0f, 11.0f, 3.2f, false);
    bp.arrangement.add_camera("cockpit", p_cab, {0.38f, 0.28f, -0.28f}, 75.0f, 0.0f, 0.0f, true);

    // Animations
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_mrot), AnimKind::Spin, AnimSignal::MainRotorOmega, {0, 1, 0}, 1.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_trot), AnimKind::Spin, AnimSignal::TailRotorOmega, {1, 0, 0}, 1.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_hook), AnimKind::HookRingSwing, AnimSignal::SlingPull, {0, -1, 0}, 1.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_g_nr), AnimKind::GaugeNeedle, AnimSignal::EngineRpmNorm, {0, 0, 1}, -4.2f, 2.1f, -2.4f, 2.4f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_g_tq), AnimKind::GaugeNeedle, AnimSignal::BoostNorm, {0, 0, 1}, -4.2f, 2.1f, -2.4f, 2.4f);

    // Compound Colliders (exact 6 shapes verified in qh400-helicopter ensure_heli_jolt_shape!)
    const Quat q_rot90y = quat_from_axis_angle({0, 1, 0}, kHalfPi);
    bp.collision.bounding_radius_m = 4.6f;
    bp.collision.add_capsule("skid_left", p_hull, {-1.12f, 0.064f, -0.05f}, 1.48f, 0.048f, q_rot90y);
    bp.collision.add_capsule("skid_right", p_hull, {1.12f, 0.064f, -0.05f}, 1.48f, 0.048f, q_rot90y);
    bp.collision.add_capsule("cross_front", p_hull, {0.0f, 0.49f, -0.96f}, 0.88f, 0.042f);
    bp.collision.add_capsule("cross_rear", p_hull, {0.0f, 0.49f, 0.78f}, 0.88f, 0.042f);
    bp.collision.add_box("belly_hook_blk", p_hull, {0.0f, 0.34f, 0.0f}, {0.10f, 0.08f, 0.10f});
    bp.collision.add_box("fuselage_hull", p_hull, {0.0f, 1.15f, -0.10f}, {0.74f, 0.56f, 1.50f});
    bp.collision.add_walkable_deck("skid_step_l", p_hull, {-1.12f, 0.10f, -0.10f}, {0.14f, 0.04f, 1.30f});
    bp.collision.add_trigger("board_zone", p_hull, {0.0f, 1.20f, -0.20f}, {2.20f, 1.40f, 2.00f});

    // 5 Chain hooks matching QH-400 (belly cargo sling + 4 skid tie-down eyes)
    bp.hooks.add_hook("Belly Cargo", p_hook, DT_VF_HOOK_BELLY_SLING, {0, -0.04f, 0}, {0, -1, 0}, 18500.0f);
    bp.hooks.add_hook("Skid FL Eye", p_hull, DT_VF_HOOK_LASHING_TIEDOWN, {-1.12f, 0.12f, -1.15f}, {-1, 0, 0}, 25000.0f);
    bp.hooks.add_hook("Skid FR Eye", p_hull, DT_VF_HOOK_LASHING_TIEDOWN, { 1.12f, 0.12f, -1.15f}, { 1, 0, 0}, 25000.0f);
    bp.hooks.add_hook("Skid RL Eye", p_hull, DT_VF_HOOK_LASHING_TIEDOWN, {-1.12f, 0.12f,  1.05f}, {-1, 0, 0}, 25000.0f);
    bp.hooks.add_hook("Skid RR Eye", p_hull, DT_VF_HOOK_LASHING_TIEDOWN, { 1.12f, 0.12f,  1.05f}, { 1, 0, 0}, 25000.0f);

    // 5 Paint areas (calibrated to exact stock qh400_mesh.qh4m sRGB livery so VFSV round-trips preserve stock look)
    bp.paint.add_area("fuselage", 0.784f, 0.204f, 0.086f);
    bp.paint.add_area("accent_stripe", 0.925f, 0.886f, 0.808f);
    bp.paint.add_area("skids_mast", 0.290f, 0.322f, 0.349f);
    bp.paint.add_area("rotor_tips", 0.863f, 0.596f, 0.133f);
    bp.paint.add_area("cargo_hook", 0.204f, 0.227f, 0.259f);
}

/* Analytic coaxial hydraulic cylinder solver for the authored S70 Skidsteer CAD rig
 * (mirrors dirt-town-vehicles/include/skidsteer_blueprint.h::SolveHydraulicCylinders using freestanding vf_math). */
struct SkidsteerHydraulicPose {
    float lift_barrel_rx_rad = 0.0f;
    float lift_rod_local_rx_rad = 0.0f;
    float lift_cyl_len_m = 1.1463f;
    float tilt_barrel_local_rx_rad = 0.0f;
    float tilt_rod_local_rx_rad = 0.0f;
    float tilt_cyl_len_m = 0.4738f;
};

inline SkidsteerHydraulicPose solve_skidsteer_hydraulics(float lift_up_rad, float bucket_dump_rad) {
    SkidsteerHydraulicPose out{};
    const float rx_arm = -lift_up_rad; // Canonical +X left: negative Rx raises front +Z boom toward +Y

    // Symmetric L/R lift cylinder in YZ plane (chassis barrel pivot -> boom rod pivot)
    constexpr float arm_y = 1.66477f, arm_z = -1.0750f;
    constexpr float lcb_y = 0.71977f, lcb_z = -0.0700f;
    constexpr float lcr_y = 1.55977f, lcr_z = -0.8500f;
    const float ang_lift0 = atan2f_fast(lcr_z - lcb_z, lcr_y - lcb_y);
    const float ca = cosf_fast(rx_arm), sa = sinf_fast(rx_arm);
    const float dy_r = lcr_y - arm_y, dz_r = lcr_z - arm_z;
    const float lcr_ty = arm_y + ca * dy_r - sa * dz_r;
    const float lcr_tz = arm_z + sa * dy_r + ca * dz_r;
    const float d_lift = wrap_pi(atan2f_fast(lcr_tz - lcb_z, lcr_ty - lcb_y) - ang_lift0);
    out.lift_barrel_rx_rad = d_lift;
    out.lift_rod_local_rx_rad = wrap_pi(d_lift - rx_arm);
    const float ldy = lcr_ty - lcb_y, ldz = lcr_tz - lcb_z;
    out.lift_cyl_len_m = sqrtf_fast(ldy * ldy + ldz * ldz);

    // Bucket tilt cylinder in lift_arms local space (TA -> TB around quick_attach pivot)
    constexpr float qa_y  = 0.61577f, qa_z  = 1.1500f;
    constexpr float tcb_y = 1.04977f, tcb_z = 0.8800f;
    constexpr float tcr_y = 0.71977f, tcr_z = 1.2200f;
    const float ang_tilt0 = atan2f_fast(tcr_z - tcb_z, tcr_y - tcb_y);
    const float ct = cosf_fast(bucket_dump_rad), st = sinf_fast(bucket_dump_rad);
    const float dy_t = tcr_y - qa_y, dz_t = tcr_z - qa_z;
    const float tcr_ty = qa_y + ct * dy_t - st * dz_t;
    const float tcr_tz = qa_z + st * dy_t + ct * dz_t;
    const float d_tilt = wrap_pi(atan2f_fast(tcr_tz - tcb_z, tcr_ty - tcb_y) - ang_tilt0);
    out.tilt_barrel_local_rx_rad = d_tilt;
    out.tilt_rod_local_rx_rad = wrap_pi(d_tilt - bucket_dump_rad);
    const float tdy = tcr_ty - tcb_y, tdz = tcr_tz - tcb_z;
    out.tilt_cyl_len_m = sqrtf_fast(tdy * tdy + tdz * tdz);
    return out;
}

/* 2. S70 Compact Skid-Steer Loader Blueprint (reconciled to authored CAD/rig in dirt-town-vehicles/:
 *    canonical right-handed frame +X left, +Y up [Y=0 ground contact], +Z forward;
 *    custom 12-16.5 heavy-duty skid wheels by default OR stock Bandvagn/Dozer tracks). */
inline void init_skidsteer_blueprint(VehicleBlueprint& bp, bool use_stock_tracks = false) {
    clear_blueprint(bp);
    cstr_copy(bp.id, sizeof(bp.id), "dt_skidsteer_compact");
    bp.id_hash = fnv1a_str(bp.id);
    cstr_copy(bp.display_name, sizeof(bp.display_name), "S70 Compact Skid-Steer Loader");
    cstr_copy(bp.engine_profile_id, sizeof(bp.engine_profile_id), "dozer_diesel"); // Hydrostatic load-sense +500 RPM!
    bp.category = DT_VF_CAT_EARTHMOVING;
    bp.price_credits = 0u;
    bp.idle_rpm = 950.0f;
    bp.redline_rpm = 2600.0f;
    bp.starts_unlocked = 1u;
    bp.is_external_plugin = 0u;
    bp.valid = 1u;

    // Dual undercarriage presets: authored 12-16.5 HD skid-steer wheels (default) vs stock Bandvagn rubber tracks
    auto fill_base = [](UndercarriageSpec& u) {
        u.mass_kg = 3450.0f;
        u.max_speed_mps = 4.80f;
        u.max_reverse_mps = 4.20f;
        u.drive_force_n = 38500.0f;
        u.brake_force_n = 52000.0f;
        u.track_width_m = 1.570f;
        u.wheelbase_m = 1.250f;
    };
    fill_base(bp.stock_undercarriage);
    apply_stock_undercarriage_donor(bp.stock_undercarriage, "bandvagn");
    cstr_copy(bp.stock_undercarriage.custom_mesh_tag, sizeof(bp.stock_undercarriage.custom_mesh_tag), "stock_bandvagn_track");

    fill_base(bp.custom_undercarriage);
    bp.custom_undercarriage.locomotion_kind = DT_VF_LOCO_SKIDSTEER_WHEEL;
    bp.custom_undercarriage.source = DT_VF_UNDER_CUSTOM_MESH;
    cstr_copy(bp.custom_undercarriage.custom_mesh_tag, sizeof(bp.custom_undercarriage.custom_mesh_tag), "skid_hd_tires_12x16.5");
    bp.custom_undercarriage.wheel_radius_m = 0.425f;
    bp.custom_undercarriage.wheel_width_m = 0.324f;
    bp.custom_undercarriage.lateral_grip = 7.4f;
    bp.custom_undercarriage.rolling_drag = 0.75f;
    bp.custom_undercarriage.pivot_turn_rate_rad = 2.05f;
    bp.custom_undercarriage.tyre_pressure_bar = 3.10f; // 310 kPa Normal Haul preset

    bp.undercarriage = use_stock_tracks ? bp.stock_undercarriage : bp.custom_undercarriage;

    bp.arrangement.mesh_asset.format = MeshPackFormat::Qh4mV2;
    cstr_copy(bp.arrangement.mesh_asset.asset_path, sizeof(bp.arrangement.mesh_asset.asset_path), "assets/skidsteer_compact.qh4m");

    // Exact 27-part S70 articulated DAG (indices 0..26 match skidsteer_compact.qh4m 1:1; +X left, +Y up, +Z forward)
    int32_t p_root = bp.arrangement.add_part("chassis",           -1,     PartRole::Chassis,     { 0.000f, -0.00023f, 0.000f}, quat_identity(), 0u, 0u, 1u, kMatFlagPaintable);
    int32_t p_fan  = bp.arrangement.add_part("cooling_fan",       p_root, PartRole::Custom,      { 0.000f,  1.140f, -1.350f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("exhaust_stack",                      p_root, PartRole::Exhaust,     {-0.420f,  1.450f, -0.910f}, quat_identity(), 4u, 0u, 1u, kMatFlagPaintable);
    int32_t p_arms = bp.arrangement.add_part("lift_arms",         p_root, PartRole::Boom,        { 0.000f,  1.665f, -1.075f}, quat_identity(), 2u, 0u, 1u, kMatFlagPaintable);
    bp.arrangement.add_part("lift_cyl_rod_l",                     p_arms, PartRole::Custom,      { 0.650f, -0.105f,  0.225f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("lift_cyl_rod_r",                     p_arms, PartRole::Custom,      {-0.650f, -0.105f,  0.225f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    int32_t p_qa   = bp.arrangement.add_part("quick_attach",      p_arms, PartRole::QuickAttach, { 0.000f, -1.049f,  2.225f}, quat_identity(), 3u, 0u, 1u, kMatFlagPaintable);
    int32_t p_bkt  = bp.arrangement.add_part("bucket",            p_qa,   PartRole::Bucket,      { 0.000f, -0.096f,  0.090f}, quat_identity(), 3u, 2u, 1u, kMatFlagPaintable);
    bp.arrangement.add_part("tilt_cyl_rod",                       p_qa,   PartRole::Custom,      { 0.000f,  0.104f,  0.070f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("tilt_cyl_barrel",                    p_arms, PartRole::Custom,      { 0.000f, -0.615f,  1.955f}, quat_identity(), 2u, 0u, 1u, kMatFlagPaintable);
    bp.arrangement.add_part("lift_cyl_barrel_l",                  p_root, PartRole::Custom,      { 0.650f,  0.720f, -0.070f}, quat_identity(), 2u, 0u, 1u, kMatFlagPaintable);
    bp.arrangement.add_part("lift_cyl_barrel_r",                  p_root, PartRole::Custom,      {-0.650f,  0.720f, -0.070f}, quat_identity(), 2u, 0u, 1u, kMatFlagPaintable);
    int32_t p_cab  = bp.arrangement.add_part("rops_cab",          p_root, PartRole::Cabin,       { 0.000f,  0.850f,  0.000f}, quat_identity(), 1u, 0u, 1u, kMatFlagPaintable | kMatFlagGlass);
    int32_t p_door = bp.arrangement.add_part("cab_door",          p_cab,  PartRole::Door,        { 0.510f,  0.565f,  0.6603f}, quat_identity(), 1u, 1u, 1u, kMatFlagPaintable | kMatFlagGlass);
    bp.arrangement.add_part("wiper_arm",                          p_door, PartRole::Custom,      {-0.280f,  0.475f, -0.1456f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    int32_t p_seat = bp.arrangement.add_part("cab_seat",          p_cab,  PartRole::Custom,      { 0.000f,  0.085f, -0.205f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("joystick_l",                         p_cab,  PartRole::Custom,      { 0.361f,  0.380f,  0.086f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("joystick_r",                         p_cab,  PartRole::Custom,      {-0.361f,  0.380f,  0.086f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("lap_bar",                            p_cab,  PartRole::Custom,      { 0.000f,  0.509f, -0.360f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("pedal_l",                            p_cab,  PartRole::Custom,      { 0.180f, -0.010f,  0.320f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("pedal_r",                            p_cab,  PartRole::Custom,      {-0.180f, -0.010f,  0.320f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    int32_t p_bcn  = bp.arrangement.add_part("warning_beacon",    p_cab,  PartRole::Light,       { 0.440f,  1.231f, -0.600f}, quat_identity(), 4u, 0u, 1u, kMatFlagEmissiveBeacon);
    int32_t p_wfl  = bp.arrangement.add_part("wheel_fl",          p_root, PartRole::Wheel,       { 0.785f,  0.425f,  0.625f}, quat_identity(), 4u, 5u, use_stock_tracks ? 0u : 1u, kMatFlagRubber);
    int32_t p_wfr  = bp.arrangement.add_part("wheel_fr",          p_root, PartRole::Wheel,       {-0.785f,  0.425f,  0.625f}, quat_identity(), 4u, 5u, use_stock_tracks ? 0u : 1u, kMatFlagRubber);
    int32_t p_wrl  = bp.arrangement.add_part("wheel_rl",          p_root, PartRole::Wheel,       { 0.785f,  0.425f, -0.625f}, quat_identity(), 4u, 5u, use_stock_tracks ? 0u : 1u, kMatFlagRubber);
    int32_t p_wrr  = bp.arrangement.add_part("wheel_rr",          p_root, PartRole::Wheel,       {-0.785f,  0.425f, -0.625f}, quat_identity(), 4u, 5u, use_stock_tracks ? 0u : 1u, kMatFlagRubber);
    bp.arrangement.add_part("ground_shadow",                      p_root, PartRole::Custom,      { 0.000f,  0.000f,  0.000f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);

    // Modular Quick-Attach alternate tool (group 3 XOR bucket group 2) + optional stock-track donor shoes (group 4 XOR wheels group 5)
    int32_t p_frk  = bp.arrangement.add_part("pallet_forks",      p_qa,   PartRole::Custom,      { 0.000f, -0.096f,  0.140f}, quat_identity(), 3u, 3u, 0u, kMatFlagPaintable);
    int32_t shoe_l[4]{}, shoe_r[4]{};
    const char* sl_names[4] = {"shoe_l0", "shoe_l1", "shoe_l2", "shoe_l3"};
    const char* sr_names[4] = {"shoe_r0", "shoe_r1", "shoe_r2", "shoe_r3"};
    for (int i = 0; i < 4; ++i) {
        shoe_l[i] = bp.arrangement.add_part(sl_names[i], p_root, PartRole::TrackShoe, { 0.785f, 0.0f, 0.0f}, quat_identity(), 4u, 4u, use_stock_tracks ? 1u : 0u, kMatFlagTrackSteel);
        shoe_r[i] = bp.arrangement.add_part(sr_names[i], p_root, PartRole::TrackShoe, {-0.785f, 0.0f, 0.0f}, quat_identity(), 4u, 4u, use_stock_tracks ? 1u : 0u, kMatFlagTrackSteel);
    }
    // Group 2 (Bucket = 0x04) XOR Group 3 (Pallet Forks = 0x08); Group 4 (Tracks = 0x10) XOR Group 5 (Custom Wheels = 0x20).
    bp.arrangement.add_exclusive_module_set(0x0Cu);
    bp.arrangement.add_exclusive_module_set(0x30u);
    bp.arrangement.default_module_mask = use_stock_tracks ? 0x16u : 0x26u; // Door(0x02) + Bucket(0x04) + (Tracks 0x10 or Wheels 0x20)

    // Operator seat & 4 authored cameras (Chase, Cab, Cutting-Edge, Rear)
    bp.arrangement.add_seat("operator", p_seat, {0.0f, 0.165f, 0.125f}, {0.0f, 0.0f, 1.55f}, true, true);
    bp.arrangement.add_camera("chase",        p_root, {0.0f, 1.85f,  0.00f}, 66.0f, 6.0f, 2.1f, false);
    bp.arrangement.add_camera("cab",          p_cab,  {0.0f, 0.68f, -0.02f}, 76.0f, 0.0f, 0.0f, true);
    bp.arrangement.add_camera("cutting_edge", p_cab,  {0.0f, 0.52f,  0.48f}, 68.0f, 0.0f, 0.0f, true);
    bp.arrangement.add_camera("rear_cam",     p_root, {0.0f, 1.55f, -1.45f}, 92.0f, 0.0f, 0.0f, false);

    // Closed 2D track spline path (active when stock Bandvagn/Dozer track donor is mounted)
    bp.anim_rig.track_path.point_count = 6u;
    const float pz[6] = { 0.780f,  0.625f, -0.625f, -0.780f, -0.625f,  0.625f};
    const float py[6] = { 0.425f,  0.040f,  0.040f,  0.425f,  0.720f,  0.720f};
    for (int i = 0; i < 6; ++i) { bp.anim_rig.track_path.z[i] = pz[i]; bp.anim_rig.track_path.y[i] = py[i]; }
    bp.anim_rig.track_path.finalize();

    // Actuators matched to skidsteer_compact.toml & skidsteer_dirt_town_rig.json
    bp.anim_rig.add_actuator("lift_arms",   -0.14f, 1.01f, 0.0f, 0.46f, 0.72f); // -8 deg .. +58 deg
    bp.anim_rig.add_actuator("bucket_tilt", -0.79f, 1.13f, 0.0f, 1.15f, 0.58f); // -45 deg curl .. +65 deg dump
    bp.anim_rig.add_actuator("cab_door",     0.00f, 1.36f, 0.0f, 1.60f, 0.05f); // 0 .. +78 deg outward
    bp.anim_rig.add_actuator("aux_flow",    -1.00f, 1.00f, 0.0f, 3.00f, 0.80f);

    const float inv_r = 1.0f / maxf(0.15f, bp.undercarriage.wheel_radius_m);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_arms), AnimKind::HingeActuator, AnimSignal::Actuator0, {1.0f, 0.0f, 0.0f}, -1.0f, 0.0f, -1.01f, 0.14f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_qa),   AnimKind::HingeActuator, AnimSignal::Actuator1, {1.0f, 0.0f, 0.0f},  1.0f, 0.0f, -0.79f, 1.13f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_door), AnimKind::HingeActuator, AnimSignal::Actuator2, {0.0f, 0.96476f, -0.26312f}, 1.0f, 0.0f, 0.0f, 1.36f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_wfl),  AnimKind::TrackRoller, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_r, 0.0f, -100.0f, 100.0f, -1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_wrl),  AnimKind::TrackRoller, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_r, 0.0f, -100.0f, 100.0f, -1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_wfr),  AnimKind::TrackRoller, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_r, 0.0f, -100.0f, 100.0f,  1);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_wrr),  AnimKind::TrackRoller, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_r, 0.0f, -100.0f, 100.0f,  1);
    for (int i = 0; i < 4; ++i) {
        const float phase = bp.anim_rig.track_path.total_length * (static_cast<float>(i) / 4.0f);
        bp.anim_rig.add_channel(static_cast<uint32_t>(shoe_l[i]), AnimKind::TrackShoe, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, 1.0f, phase, -100.0f, 100.0f, -1);
        bp.anim_rig.add_channel(static_cast<uint32_t>(shoe_r[i]), AnimKind::TrackShoe, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, 1.0f, phase, -100.0f, 100.0f,  1);
    }
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_fan), AnimKind::Spin, AnimSignal::EngineRpmNorm, {0.0f, 0.0f, 1.0f}, 24.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_bcn), AnimKind::Spin, AnimSignal::EngineRpmNorm, {0.0f, 1.0f, 0.0f},  7.5f);

    // Reconciled 16-shape collision profile (6 chassis/boom/coupler + 6-panel 100%-cavity-open hollow bucket
    // + pallet_tines XOR tool + 2 walkable decks + boarding trigger = kMaxCollidersPerVehicle = 16)
    auto rx_deg = [](float deg) { return quat_from_axis_angle({1.0f, 0.0f, 0.0f}, deg * kDegToRad); };
    bp.collision.bounding_radius_m = 2.20f;
    bp.collision.add_box("lower_tub",          p_root, { 0.000f,  0.480f, -0.040f}, {0.560f, 0.250f, 1.280f});
    bp.collision.add_box("rear_engine",        p_root, { 0.000f,  0.960f, -1.100f}, {0.640f, 0.490f, 0.340f});
    bp.collision.add_box("rops_cage",          p_cab,  { 0.000f,  0.590f, -0.060f}, {0.575f, 0.650f, 0.720f});
    bp.collision.add_box("lift_boom_l",        p_arms, { 0.735f, -0.340f,  0.920f}, {0.085f, 0.125f, 1.060f}, rx_deg(19.5f));
    bp.collision.add_box("lift_boom_r",        p_arms, {-0.735f, -0.340f,  0.920f}, {0.085f, 0.125f, 1.060f}, rx_deg(19.5f));
    bp.collision.add_box("qa_coupler",         p_qa,   { 0.000f, -0.096f,  0.040f}, {0.710f, 0.220f, 0.045f}, rx_deg(8.6f));
    // 6-panel hollow bucket (interior cavity verified 100.0% open against 1155 CAD samples!)
    bp.collision.add_box("bucket_mouth_floor", p_bkt,  { 0.000f, -0.42177f, 0.6575f}, {0.942f, 0.42762f, 0.024f}, rx_deg(-88.660f), true);
    bp.collision.add_box("bucket_heel_curve",  p_bkt,  { 0.000f, -0.31477f, 0.1880f}, {0.905f, 0.24500f, 0.024f}, rx_deg(-45.000f), true);
    bp.collision.add_box("bucket_back_wall",   p_bkt,  { 0.000f,  0.05523f, 0.1125f}, {0.905f, 0.15010f, 0.024f}, rx_deg(  2.100f), true);
    bp.collision.add_box("bucket_spill_guard", p_bkt,  { 0.000f,  0.21173f, 0.1235f}, {0.915f, 0.03866f, 0.038f}, rx_deg( 84.806f), true);
    bp.collision.add_box("bucket_cheek_l",     p_bkt,  { 0.915f, -0.10177f, 0.5550f}, {0.024f, 0.34200f, 0.505f}, quat_identity(),  true);
    bp.collision.add_box("bucket_cheek_r",     p_bkt,  {-0.915f, -0.10177f, 0.5550f}, {0.024f, 0.34200f, 0.505f}, quat_identity(),  true);
    bp.collision.add_box("pallet_tines",       p_frk,  { 0.000f, -0.360f,   0.5200f}, {0.580f, 0.045f,   0.540f});
    bp.collision.add_walkable_deck("rear_engine_deck", p_root, {0.000f, 1.465f, -1.070f}, {0.590f, 0.045f, 0.310f}, rx_deg(3.4f));
    bp.collision.add_walkable_deck("front_step_deck",  p_root, {0.000f, 0.825f,  1.010f}, {0.420f, 0.025f, 0.115f});
    bp.collision.add_trigger("board_zone",             p_root, {0.000f, 1.050f,  0.350f}, {1.550f, 1.200f, 1.850f});

    // 4 Ground suspension/tyre probes (+X left, -X right; calibrated to 2.40 Hz / 120 mm travel so 1g sag settles at Y=0.000m!)
    bp.collision.add_probe({ 0.785f, 0.502f,  0.625f}, 0.120f, 196000.0f, 13500.0f, 0.425f, 0);
    bp.collision.add_probe({-0.785f, 0.502f,  0.625f}, 0.120f, 196000.0f, 13500.0f, 0.425f, 1);
    bp.collision.add_probe({ 0.785f, 0.502f, -0.625f}, 0.120f, 196000.0f, 13500.0f, 0.425f, 2);
    bp.collision.add_probe({-0.785f, 0.502f, -0.625f}, 0.120f, 196000.0f, 13500.0f, 0.425f, 3);
    bp.collision.flood_box = {{0.0f, 1.22f, -1.07f}, {0.38f, 0.22f, 0.30f}, true};

    // 4 Chain hooks matched to skidsteer_dirt_town_rig.json & skidsteer_compact.toml (+X left)
    bp.hooks.add_hook("Bucket Eye L",  p_bkt,  DT_VF_HOOK_RECOVERY_EYE, { 0.65f, 0.24f,  0.10f}, {0, 1,  0}, 45000.0f);
    bp.hooks.add_hook("Bucket Eye R",  p_bkt,  DT_VF_HOOK_RECOVERY_EYE, {-0.65f, 0.24f,  0.10f}, {0, 1,  0}, 45000.0f);
    bp.hooks.add_hook("Rear Tow Eye",  p_root, DT_VF_HOOK_TOW_HITCH,    { 0.00f, 0.50f, -1.50f}, {0, 0, -1}, 75000.0f);
    bp.hooks.add_hook("Roof Lift Eye", p_cab,  DT_VF_HOOK_BELLY_SLING,  { 0.00f, 1.24f, -0.05f}, {0, 1,  0}, 55000.0f);

    // 5 Paint areas matched to skidsteer_dirt_town_rig.json
    bp.paint.add_area("chassis",       0.86f, 0.62f, 0.12f);
    bp.paint.add_area("rops_cab",      0.15f, 0.17f, 0.17f);
    bp.paint.add_area("lift_arms",     0.86f, 0.62f, 0.12f);
    bp.paint.add_area("bucket",        0.16f, 0.18f, 0.19f);
    bp.paint.add_area("undercarriage", 0.12f, 0.13f, 0.14f);
}

/* 3. Class-1 Baja 1-Seater Turbo Buggy Blueprint (reconciled to authored CAD/rig in
 *    dirt-town-vehicles/rigs/buggy_dirt_town_rig.json; preserves blueprint ID "dt_buggy_maverick"
 *    for save/MP compatibility; canonical right-handed frame +X left, +Y up, +Z forward). */
inline void init_buggy_blueprint(VehicleBlueprint& bp, bool use_custom_wheels = true) {
    clear_blueprint(bp);
    cstr_copy(bp.id, sizeof(bp.id), "dt_buggy_maverick");
    bp.id_hash = fnv1a_str(bp.id);
    cstr_copy(bp.display_name, sizeof(bp.display_name), "Class-1 Baja 1-Seater Turbo Buggy");
    cstr_copy(bp.engine_profile_id, sizeof(bp.engine_profile_id), "utv_turbo_i3"); // 900cc Turbo I3 CVT + BOV!
    bp.category = DT_VF_CAT_OFFROAD;
    bp.price_credits = 0u;
    bp.idle_rpm = 1350.0f;
    bp.redline_rpm = 8800.0f;
    bp.starts_unlocked = 1u;
    bp.is_external_plugin = 0u;
    bp.valid = 1u;

    auto fill_base = [](UndercarriageSpec& u) {
        u.mass_kg = 760.0f;
        u.max_speed_mps = 35.0f;
        u.max_reverse_mps = 12.0f;
        u.drive_force_n = 15500.0f;
        u.brake_force_n = 19500.0f;
        u.max_steer_rad = 0.5585f; // 32.0 deg
        u.track_width_m = 1.520f;  // 2 * 0.760m
        u.wheelbase_m = 2.220f;    // front +1.140m - rear -1.080m
    };
    fill_base(bp.custom_undercarriage);
    bp.custom_undercarriage.locomotion_kind = DT_VF_LOCO_WHEELED;
    bp.custom_undercarriage.source = DT_VF_UNDER_CUSTOM_MESH;
    cstr_copy(bp.custom_undercarriage.custom_mesh_tag, sizeof(bp.custom_undercarriage.custom_mesh_tag), "baja_29in_beadlock_knobby");
    bp.custom_undercarriage.wheel_radius_m = 0.365f;
    bp.custom_undercarriage.wheel_width_m = 0.250f;
    bp.custom_undercarriage.lateral_grip = 7.4f;
    bp.custom_undercarriage.rolling_drag = 0.22f;
    bp.custom_undercarriage.tyre_pressure_bar = 1.15f;

    fill_base(bp.stock_undercarriage);
    apply_stock_undercarriage_donor(bp.stock_undercarriage, "truck");
    cstr_copy(bp.stock_undercarriage.custom_mesh_tag, sizeof(bp.stock_undercarriage.custom_mesh_tag), "stock_truck_tyre");

    bp.undercarriage = use_custom_wheels ? bp.custom_undercarriage : bp.stock_undercarriage;

    bp.arrangement.mesh_asset.format = MeshPackFormat::Qh4mV2;
    cstr_copy(bp.arrangement.mesh_asset.asset_path, sizeof(bp.arrangement.mesh_asset.asset_path), "assets/buggy_1seater.qh4m");

    // Exact 43-part Class-1 Baja articulated DAG (indices 0..42 match buggy_1seater.qh4m 1:1; +X left, +Y up, +Z forward)
    int32_t p_tub   = bp.arrangement.add_part("tub_chassis",    -1,    PartRole::Chassis,       { 0.000f, 0.000f,  0.000f}, quat_identity(), 1u, 0u, 1u, kMatFlagPaintable);
    bp.arrangement.add_part("body_panels",                      p_tub, PartRole::Custom,        { 0.000f, 0.000f,  0.000f}, quat_identity(), 0u, 0u, 1u, kMatFlagPaintable | kMatFlagGlass);
    bp.arrangement.add_part("roof_lightbar",                    p_tub, PartRole::Light,         { 0.000f, 1.485f,  0.175f}, quat_identity(), 4u, 2u, 1u, kMatFlagEmissiveHeadlight);
    int32_t p_sw    = bp.arrangement.add_part("steering_wheel", p_tub, PartRole::SteeringWheel, { 0.000f, 0.775f,  0.320f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    bp.arrangement.add_part("shifter_lever",                    p_tub, PartRole::Custom,        {-0.205f, 0.536f,  0.280f}, quat_identity(), 4u, 0u, 1u, kMatFlagNone);
    int32_t p_grpm  = bp.arrangement.add_part("gauge_rpm",      p_tub, PartRole::GaugeNeedle,   { 0.228f, 0.718f,  0.426f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    int32_t p_gbst  = bp.arrangement.add_part("gauge_boost",    p_tub, PartRole::GaugeNeedle,   {-0.228f, 0.718f,  0.426f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    int32_t p_fan_l = bp.arrangement.add_part("fan_left",       p_tub, PartRole::Custom,        { 0.138f, 1.17285f, -0.7145f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    int32_t p_fan_r = bp.arrangement.add_part("fan_right",      p_tub, PartRole::Custom,        {-0.138f, 1.17285f, -0.7145f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    int32_t p_tow   = bp.arrangement.add_part("rear_tow_ring",  p_tub, PartRole::HookRing,      { 0.000f, 0.520f, -1.388f}, quat_identity(), 1u, 0u, 1u, kMatFlagPaintable);

    // Front-Left (+X = +0.760, Z = +1.140)
    int32_t arm_lfl = bp.arrangement.add_part("arm_lower_fl",   p_tub, PartRole::SuspensionArm, { 0.235f, 0.322f,  1.140f}, quat_identity(), 2u);
    int32_t arm_ufl = bp.arrangement.add_part("arm_upper_fl",   p_tub, PartRole::SuspensionArm, { 0.250f, 0.492f,  1.140f}, quat_identity(), 2u);
    int32_t sh_ufl  = bp.arrangement.add_part("shock_upper_fl", p_tub, PartRole::Custom,        { 0.265f, 0.682f,  1.140f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_spring_fl",                  sh_ufl, PartRole::Custom,       { 0.02562f, -0.05292f, 0.0f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_lower_fl",                   p_tub, PartRole::Custom,        { 0.448f, 0.304f,  1.140f}, quat_identity(), 4u);
    bp.arrangement.add_part("tie_rod_fl",                       p_tub, PartRole::Custom,        { 0.290f, 0.365f,  1.035f}, quat_identity(), 4u);
    int32_t kn_fl   = bp.arrangement.add_part("knuckle_fl",     p_tub, PartRole::Custom,        { 0.646f, 0.365f,  1.140f}, quat_identity(), 4u);
    int32_t wh_fl   = bp.arrangement.add_part("wheel_fl",       kn_fl, PartRole::Wheel,         { 0.114f, 0.000f,  0.000f}, quat_identity(), 3u, 0u, 1u, kMatFlagPaintable | kMatFlagRubber);

    // Front-Right (-X = -0.760, Z = +1.140)
    int32_t arm_lfr = bp.arrangement.add_part("arm_lower_fr",   p_tub, PartRole::SuspensionArm, {-0.235f, 0.322f,  1.140f}, quat_identity(), 2u);
    int32_t arm_ufr = bp.arrangement.add_part("arm_upper_fr",   p_tub, PartRole::SuspensionArm, {-0.250f, 0.492f,  1.140f}, quat_identity(), 2u);
    int32_t sh_ufr  = bp.arrangement.add_part("shock_upper_fr", p_tub, PartRole::Custom,        {-0.265f, 0.682f,  1.140f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_spring_fr",                  sh_ufr, PartRole::Custom,       {-0.02562f, -0.05292f, 0.0f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_lower_fr",                   p_tub, PartRole::Custom,        {-0.448f, 0.304f,  1.140f}, quat_identity(), 4u);
    bp.arrangement.add_part("tie_rod_fr",                       p_tub, PartRole::Custom,        {-0.290f, 0.365f,  1.035f}, quat_identity(), 4u);
    int32_t kn_fr   = bp.arrangement.add_part("knuckle_fr",     p_tub, PartRole::Custom,        {-0.646f, 0.365f,  1.140f}, quat_identity(), 4u);
    int32_t wh_fr   = bp.arrangement.add_part("wheel_fr",       kn_fr, PartRole::Wheel,         {-0.114f, 0.000f,  0.000f}, quat_identity(), 3u, 0u, 1u, kMatFlagPaintable | kMatFlagRubber);

    // Rear-Left (+X = +0.760, Z = -1.080)
    int32_t arm_lrl = bp.arrangement.add_part("arm_lower_rl",   p_tub, PartRole::SuspensionArm, { 0.315f, 0.337f, -1.080f}, quat_identity(), 2u);
    int32_t arm_url = bp.arrangement.add_part("arm_upper_rl",   p_tub, PartRole::SuspensionArm, { 0.330f, 0.495f, -1.080f}, quat_identity(), 2u);
    int32_t sh_url  = bp.arrangement.add_part("shock_upper_rl", p_tub, PartRole::Custom,        { 0.345f, 0.815f, -1.080f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_spring_rl",                  sh_url, PartRole::Custom,       { 0.01890f, -0.07042f, 0.0f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_lower_rl",                   p_tub, PartRole::Custom,        { 0.480f, 0.312f, -1.080f}, quat_identity(), 4u);
    bp.arrangement.add_part("cv_shaft_rl",                      p_tub, PartRole::Custom,        { 0.185f, 0.415f, -1.080f}, quat_identity(), 4u);
    int32_t up_rl   = bp.arrangement.add_part("upright_rl",     p_tub, PartRole::Custom,        { 0.654f, 0.365f, -1.080f}, quat_identity(), 4u);
    int32_t wh_rl   = bp.arrangement.add_part("wheel_rl",       up_rl, PartRole::Wheel,         { 0.106f, 0.000f,  0.000f}, quat_identity(), 3u, 0u, 1u, kMatFlagPaintable | kMatFlagRubber);

    // Rear-Right (-X = -0.760, Z = -1.080)
    int32_t arm_lrr = bp.arrangement.add_part("arm_lower_rr",   p_tub, PartRole::SuspensionArm, {-0.315f, 0.337f, -1.080f}, quat_identity(), 2u);
    int32_t arm_urr = bp.arrangement.add_part("arm_upper_rr",   p_tub, PartRole::SuspensionArm, {-0.330f, 0.495f, -1.080f}, quat_identity(), 2u);
    int32_t sh_urr  = bp.arrangement.add_part("shock_upper_rr", p_tub, PartRole::Custom,        {-0.345f, 0.815f, -1.080f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_spring_rr",                  sh_urr, PartRole::Custom,       {-0.01890f, -0.07042f, 0.0f}, quat_identity(), 4u);
    bp.arrangement.add_part("shock_lower_rr",                   p_tub, PartRole::Custom,        {-0.480f, 0.312f, -1.080f}, quat_identity(), 4u);
    bp.arrangement.add_part("cv_shaft_rr",                      p_tub, PartRole::Custom,        {-0.185f, 0.415f, -1.080f}, quat_identity(), 4u);
    int32_t up_rr   = bp.arrangement.add_part("upright_rr",     p_tub, PartRole::Custom,        {-0.654f, 0.365f, -1.080f}, quat_identity(), 4u);
    int32_t wh_rr   = bp.arrangement.add_part("wheel_rr",       up_rr, PartRole::Wheel,         {-0.106f, 0.000f,  0.000f}, quat_identity(), 3u, 0u, 1u, kMatFlagPaintable | kMatFlagRubber);

    bp.arrangement.add_part("ground_shadow",                    p_tub, PartRole::Custom,        { 0.000f, 0.000f,  0.000f}, quat_identity(), 0xFFu, 0u, 1u, kMatFlagNone);
    bp.arrangement.default_module_mask = 0x04u; // Roof lightbar (group 2) installed by default

    // 1-seater center-drive cockpit (seat X = 0.0, exit +X left = +1.35m)
    bp.arrangement.add_seat("driver",   p_tub, {0.0f, 0.54f, -0.05f}, {1.35f, 0.0f, 0.0f}, true, false);
    bp.arrangement.add_camera("chase",  p_tub, {0.0f, 1.45f,  0.00f}, 70.0f, 5.6f, 1.85f, false);
    bp.arrangement.add_camera("cockpit", p_tub, {0.0f, 1.06f, -0.08f}, 78.0f, 0.0f, 0.00f, true);

    // 24 Animation channels matching buggy_dirt_town_rig.json
    const float inv_r = 1.0f / maxf(0.20f, bp.undercarriage.wheel_radius_m);
    bp.anim_rig.add_channel(static_cast<uint32_t>(kn_fl), AnimKind::Steer, AnimSignal::SteerAngle, {0.0f, 1.0f, 0.0f}, 1.0f, 0.0f, -0.56f, 0.56f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(kn_fr), AnimKind::Steer, AnimSignal::SteerAngle, {0.0f, 1.0f, 0.0f}, 1.0f, 0.0f, -0.56f, 0.56f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_sw),  AnimKind::Steer, AnimSignal::SteerAngle, {0.0f, -0.379f, -0.925f}, -2.8f, 0.0f, -2.5f, 2.5f);

    // Hub vertical travel (at static 1g sag comp ~0.41, delta = 0.00m so tires sit flush at Y=0.0m)
    bp.anim_rig.add_channel(static_cast<uint32_t>(kn_fl), AnimKind::Suspension, AnimSignal::SuspCompressionFL, {0.0f, 1.0f, 0.0f}, 0.34f, -0.14f, -0.14f, 0.20f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(kn_fr), AnimKind::Suspension, AnimSignal::SuspCompressionFR, {0.0f, 1.0f, 0.0f}, 0.34f, -0.14f, -0.14f, 0.20f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(up_rl), AnimKind::Suspension, AnimSignal::SuspCompressionRL, {0.0f, 1.0f, 0.0f}, 0.38f, -0.16f, -0.16f, 0.22f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(up_rr), AnimKind::Suspension, AnimSignal::SuspCompressionRR, {0.0f, 1.0f, 0.0f}, 0.38f, -0.16f, -0.16f, 0.22f);

    // Double-wishbone A-arm roll articulation (+Z left arms, -Z right arms)
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_lfl), AnimKind::HingeActuator, AnimSignal::SuspCompressionFL, {0.0f, 0.0f,  1.0f}, 0.82f, -0.34f, -0.34f, 0.48f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_ufl), AnimKind::HingeActuator, AnimSignal::SuspCompressionFL, {0.0f, 0.0f,  1.0f}, 0.82f, -0.34f, -0.34f, 0.48f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_lfr), AnimKind::HingeActuator, AnimSignal::SuspCompressionFR, {0.0f, 0.0f, -1.0f}, 0.82f, -0.34f, -0.34f, 0.48f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_ufr), AnimKind::HingeActuator, AnimSignal::SuspCompressionFR, {0.0f, 0.0f, -1.0f}, 0.82f, -0.34f, -0.34f, 0.48f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_lrl), AnimKind::HingeActuator, AnimSignal::SuspCompressionRL, {0.0f, 0.0f,  1.0f}, 1.05f, -0.44f, -0.44f, 0.61f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_url), AnimKind::HingeActuator, AnimSignal::SuspCompressionRL, {0.0f, 0.0f,  1.0f}, 1.05f, -0.44f, -0.44f, 0.61f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_lrr), AnimKind::HingeActuator, AnimSignal::SuspCompressionRR, {0.0f, 0.0f, -1.0f}, 1.05f, -0.44f, -0.44f, 0.61f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(arm_urr), AnimKind::HingeActuator, AnimSignal::SuspCompressionRR, {0.0f, 0.0f, -1.0f}, 1.05f, -0.44f, -0.44f, 0.61f);

    bp.anim_rig.add_channel(static_cast<uint32_t>(wh_fl), AnimKind::Spin, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_r);
    bp.anim_rig.add_channel(static_cast<uint32_t>(wh_fr), AnimKind::Spin, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_r);
    bp.anim_rig.add_channel(static_cast<uint32_t>(wh_rl), AnimKind::Spin, AnimSignal::WheelSpeedL, {1.0f, 0.0f, 0.0f}, inv_r);
    bp.anim_rig.add_channel(static_cast<uint32_t>(wh_rr), AnimKind::Spin, AnimSignal::WheelSpeedR, {1.0f, 0.0f, 0.0f}, inv_r);

    bp.anim_rig.add_channel(static_cast<uint32_t>(p_grpm),  AnimKind::GaugeNeedle, AnimSignal::EngineRpmNorm, {0.0f, 0.309f, -0.951f}, -4.2f, 2.1f, -2.1f, 2.1f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_gbst),  AnimKind::GaugeNeedle, AnimSignal::BoostNorm,     {0.0f, 0.309f, -0.951f}, -4.0f, 2.0f, -2.0f, 2.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_fan_l), AnimKind::Spin,        AnimSignal::EngineRpmNorm, {0.0f, 0.819f, -0.574f}, 28.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_fan_r), AnimKind::Spin,        AnimSignal::EngineRpmNorm, {0.0f, 0.819f, -0.574f}, 28.0f);
    bp.anim_rig.add_channel(static_cast<uint32_t>(p_tow),   AnimKind::HookRingSwing, AnimSignal::SlingPull,   {0.0f, -1.0f, 0.0f}, 1.0f);

    // Multi-shape collisions matched to buggy_dirt_town_rig.json
    bp.collision.bounding_radius_m = 2.15f;
    bp.collision.add_box("tub_body",      p_tub, {0.0f, 0.64f,  0.00f}, {0.56f, 0.34f, 1.44f});
    bp.collision.add_box("roll_cage_top", p_tub, {0.0f, 1.18f, -0.15f}, {0.44f, 0.30f, 0.66f});
    bp.collision.add_sphere("wheel_col_fl", wh_fl, {0.0f, 0.0f, 0.0f}, bp.undercarriage.wheel_radius_m);
    bp.collision.add_sphere("wheel_col_fr", wh_fr, {0.0f, 0.0f, 0.0f}, bp.undercarriage.wheel_radius_m);
    bp.collision.add_sphere("wheel_col_rl", wh_rl, {0.0f, 0.0f, 0.0f}, bp.undercarriage.wheel_radius_m);
    bp.collision.add_sphere("wheel_col_rr", wh_rr, {0.0f, 0.0f, 0.0f}, bp.undercarriage.wheel_radius_m);
    bp.collision.add_trigger("board_zone", p_tub, {0.0f, 0.85f, 0.00f}, {1.70f, 1.15f, 1.60f});

    // Long-travel 4-wheel coilover probes (+X left, -X right; calibrated for 1g sag ride height at Y=0.000m!)
    bp.collision.add_probe({ 0.760f, 0.565f,  1.140f}, 0.340f, 13500.0f, 2200.0f, 0.365f, 0);
    bp.collision.add_probe({-0.760f, 0.565f,  1.140f}, 0.340f, 13500.0f, 2200.0f, 0.365f, 1);
    bp.collision.add_probe({ 0.760f, 0.590f, -1.080f}, 0.380f, 12000.0f, 2100.0f, 0.365f, 2);
    bp.collision.add_probe({-0.760f, 0.590f, -1.080f}, 0.380f, 12000.0f, 2100.0f, 0.365f, 3);
    bp.collision.flood_box = {{0.0f, 0.76f, -0.68f}, {0.28f, 0.18f, 0.28f}, true};

    // 3 Chain hooks matched to buggy_dirt_town_rig.json (front powered 20m winch + rear tow ring + cage recovery)
    bp.hooks.add_hook("Front Shackle", p_tub, DT_VF_HOOK_WINCH_FAIRLEAD, {0.0f, 0.495f,  1.482f}, {0, 0,  1}, 32000.0f, 20.0f, 0.55f);
    bp.hooks.add_hook("Rear Tow Ring", p_tow, DT_VF_HOOK_TOW_HITCH,      {0.0f, 0.000f, -0.014f}, {0, 0, -1}, 42000.0f);
    bp.hooks.add_hook("Cage Recovery", p_tub, DT_VF_HOOK_RECOVERY_EYE,   {0.0f, 1.400f, -0.450f}, {0, 1,  0}, 28000.0f);

    // 5 Paint areas matched to buggy_dirt_town_rig.json
    bp.paint.add_area("body_panels",   0.91f, 0.38f, 0.12f);
    bp.paint.add_area("roll_cage",     0.34f, 0.36f, 0.40f);
    bp.paint.add_area("susp_arms",     0.34f, 0.36f, 0.40f);
    bp.paint.add_area("beadlock_rims", 0.46f, 0.38f, 0.25f);
    bp.paint.add_area("trim_accents",  0.85f, 0.68f, 0.12f);
}

} // namespace dt_vf
