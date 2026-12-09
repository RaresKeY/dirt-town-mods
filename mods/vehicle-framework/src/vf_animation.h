#pragma once
/* Dirt Town Vehicle Framework — Procedural & Hydraulic Animation Engine (vf_animation.h)
 *
 * Supports:
 *   - Spin: wheels, main/tail rotors, cooling fans, aux hydraulic attachments
 *   - TrackBelt: closed 2D [z, y] spline track-shoe circulation (matching Dirt Town *_rig.toml)
 *     plus road-wheel / sprocket roller spin
 *   - Steer: Ackermann front/rear wheel steering & cab steering wheel
 *   - Suspension: wheel hub vertical travel + A-arm/bogie swing angle
 *   - HingeActuator: rate-limited hydraulic lift arms, bucket tilt/curl, doors, hood, blades
 *     with soft end-stops and hydraulic load-sense spike generation for engine-sounds
 *   - GaugeNeedle: live RPM, speed, boost, torque, fuel cockpit gauges
 *   - Oscillate: engine-idle chassis vibration & antenna sway
 *   - HookRingSwing: pendulum ring alignment to live chain pull vector
 */

#include "vf_arrangement.h"
#include "vf_math.h"
#include <stdint.h>

namespace dt_vf {

constexpr uint32_t kMaxAnimChannels = 48u;
constexpr uint32_t kMaxTrackPathPts = 12u;
constexpr uint32_t kMaxActuators = 6u;
constexpr uint32_t kMaxSplineLoops = 4u;
constexpr uint32_t kMaxSplineLoopInstances = 96u;

enum class AnimKind : uint8_t {
    None = 0u,
    Spin = 1u,
    Steer = 2u,
    Suspension = 3u,
    HingeActuator = 4u,
    TrackShoe = 5u,
    TrackRoller = 6u,
    GaugeNeedle = 7u,
    Oscillate = 8u,
    HookRingSwing = 9u,
};

enum class AnimSignal : uint8_t {
    WheelSpeedL = 0u,
    WheelSpeedR = 1u,
    SteerAngle = 2u,
    SuspCompressionFL = 3u,
    SuspCompressionFR = 4u,
    SuspCompressionRL = 5u,
    SuspCompressionRR = 6u,
    Actuator0 = 7u,   /* Lift arm / Boom */
    Actuator1 = 8u,   /* Bucket tilt / Stick */
    Actuator2 = 9u,   /* Aux hydraulic / Door */
    Actuator3 = 10u,  /* Blade / Dump bed */
    EngineRpmNorm = 11u,
    BoostNorm = 12u,
    SpeedNorm = 13u,
    MainRotorOmega = 14u,
    TailRotorOmega = 15u,
    SlingPull = 16u,
    Actuator4 = 17u,  /* Conveyor lateral shift / aux 2 */
    Actuator5 = 18u,  /* Safety lock / armrest interlock */
    ChainSpeed = 19u, /* Rock cutter chain linear speed (m/s) */
    ConveyorSpeed = 20u, /* Spoil cross-conveyor belt speed (m/s) */
};

enum class SplineLoopAxisMode : uint8_t {
    YZ_PitchX = 0u, /* Closed 2D (z, y) loop in parent YZ plane; rotated around +X (tracks, cutter chain) */
    XY_RollZ  = 1u, /* Closed 2D (x, y) loop in parent XY plane; rotated around +Z (transverse spoil conveyor) */
};

enum class SplineLoopPhaseSignal : uint8_t {
    None         = 0u,
    TrackDistL   = 1u,
    TrackDistR   = 2u,
    ChainDist    = 3u,
    ConveyorDist = 4u,
};

struct TrackSplinePath {
    float z[kMaxTrackPathPts];
    float y[kMaxTrackPathPts];
    uint32_t point_count;
    float total_length;

    void finalize() {
        total_length = 0.0f;
        if (point_count > kMaxTrackPathPts) point_count = kMaxTrackPathPts;
        if (point_count < 2u) return;
        for (uint32_t i = 0; i < point_count; ++i) {
            const uint32_t j = (i + 1u) % point_count;
            const float dz = z[j] - z[i];
            const float dy = y[j] - y[i];
            total_length += sqrtf_fast(dz * dz + dy * dy);
        }
    }

    /* Sample closed 2D track loop at distance s_m, returning (z, y) and tangent pitch angle. */
    void sample(float s_m, float& out_z, float& out_y, float& out_pitch_rad) const {
        out_z = 0.0f; out_y = 0.0f; out_pitch_rad = 0.0f;
        const uint32_t n = (point_count <= kMaxTrackPathPts) ? point_count : kMaxTrackPathPts;
        if (n < 2u || total_length <= 1e-4f || !isfinite_f(s_m)) return;
        const float s = wrap_mod(s_m, total_length);

        float acc = 0.0f;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t j = (i + 1u) % n;
            const float dz = z[j] - z[i];
            const float dy = y[j] - y[i];
            const float seg = sqrtf_fast(dz * dz + dy * dy);
            if (seg <= 1e-5f) continue;
            if (s <= acc + seg || i + 1u == n) {
                const float u = clampf((s - acc) / seg, 0.0f, 1.0f);
                out_z = lerpf(z[i], z[j], u);
                out_y = lerpf(y[i], y[j], u);
                out_pitch_rad = atan2f_fast(dy, dz);
                return;
            }
            acc += seg;
        }
    }
};

struct SplineLoopDef {
    uint32_t parent_part_idx;
    uint32_t template_part_idx;
    uint32_t instance_count;
    SplineLoopAxisMode axis_mode;
    SplineLoopPhaseSignal phase_signal;
    uint8_t enabled;
    uint8_t pad;
    float lateral_offset_m; /* Constant orthogonal offset (X for YZ_PitchX, Z for XY_RollZ) */
    float phase_offset_m;   /* Arc-length phase bias (m) */
    float pitch_offset_rad; /* Optional template alignment angle around loop normal axis */
    Vec3 instance_scale;    /* Per-instance template scale (default {1, 1, 1}) */
    TrackSplinePath path;   /* Closed 2D loop: (z, y) for YZ_PitchX or (x -> z[], y -> y[]) for XY_RollZ */

    Transform sample_instance_local(uint32_t idx, float travel_m) const {
        Transform out{};
        if (!enabled || instance_count == 0u || path.total_length <= 1e-4f) return out;
        const float safe_travel = isfinite_f(travel_m) ? travel_m : 0.0f;
        const float spacing = path.total_length / static_cast<float>(instance_count);
        const float s = safe_travel + phase_offset_m + static_cast<float>(idx) * spacing;
        float u = 0.0f, v = 0.0f, tang = 0.0f;
        path.sample(s, u, v, tang);
        if (axis_mode == SplineLoopAxisMode::XY_RollZ) {
            out.pos = {u, v, lateral_offset_m};
            out.rot = quat_from_axis_angle({0.0f, 0.0f, 1.0f}, tang + pitch_offset_rad);
        } else {
            out.pos = {lateral_offset_m, v, u};
            out.rot = quat_from_axis_angle({1.0f, 0.0f, 0.0f}, -tang + pitch_offset_rad);
        }
        out.scale = (instance_scale.x > 1e-4f && instance_scale.y > 1e-4f && instance_scale.z > 1e-4f)
            ? instance_scale
            : Vec3{1.0f, 1.0f, 1.0f};
        return out;
    }
};

struct ActuatorDef {
    char name[24];
    float min_val;
    float max_val;
    float default_val;
    float max_rate_per_s;
    float hydraulic_load_weight; /* Contribution to engine external_load while moving */
};

struct AnimChannelDef {
    uint32_t part_idx;
    AnimKind kind;
    AnimSignal signal;
    int8_t side;        /* -1 = left, +1 = right, 0 = center */
    uint8_t pad;
    Vec3 axis;          /* Rotation or translation axis in part-local space */
    float scale;        /* Radians or meters per unit signal (or 1/radius for spin) */
    float offset;       /* Phase_m for TrackShoe, rest angle for GaugeNeedle */
    float min_clamp;
    float max_clamp;
};

struct AnimationRigDef {
    AnimChannelDef channels[kMaxAnimChannels];
    uint32_t channel_count;
    ActuatorDef actuators[kMaxActuators];
    uint32_t actuator_count;
    TrackSplinePath track_path;
    SplineLoopDef spline_loops[kMaxSplineLoops];
    uint32_t spline_loop_count;

    bool add_channel(uint32_t part_idx, AnimKind kind, AnimSignal sig, Vec3 axis,
                     float scale, float offset = 0.0f, float lo = -100.0f, float hi = 100.0f, int8_t side = 0) {
        if (channel_count >= kMaxAnimChannels || part_idx >= kMaxPartsPerVehicle) return false;
        auto& c = channels[channel_count++];
        c.part_idx = part_idx;
        c.kind = kind;
        c.signal = sig;
        c.side = side;
        c.axis = normalize_or(axis, {1.0f, 0.0f, 0.0f});
        c.scale = scale;
        c.offset = offset;
        c.min_clamp = lo;
        c.max_clamp = hi;
        return true;
    }

    int32_t add_actuator(const char* name, float min_v, float max_v, float def_v, float rate, float hyd_load) {
        if (actuator_count >= kMaxActuators) return -1;
        auto& a = actuators[actuator_count];
        cstr_copy(a.name, sizeof(a.name), name);
        a.min_val = min_v;
        a.max_val = max_v;
        a.default_val = clampf(def_v, min_v, max_v);
        a.max_rate_per_s = maxf(0.05f, rate);
        a.hydraulic_load_weight = clampf(hyd_load, 0.0f, 1.0f);
        return static_cast<int32_t>(actuator_count++);
    }

    int32_t add_spline_loop(uint32_t parent_part_idx, uint32_t template_part_idx,
                            uint32_t instance_count, SplineLoopAxisMode axis_mode,
                            SplineLoopPhaseSignal phase_signal, float lateral_offset_m,
                            const float* pts_u, const float* pts_v, uint32_t pt_count,
                            float phase_offset_m = 0.0f, float pitch_offset_rad = 0.0f,
                            Vec3 inst_scale = {1.0f, 1.0f, 1.0f}) {
        if (spline_loop_count >= kMaxSplineLoops) return -1;
        if (parent_part_idx >= kMaxPartsPerVehicle || template_part_idx >= kMaxPartsPerVehicle) return -1;
        if (instance_count == 0u || instance_count > kMaxSplineLoopInstances) return -1;
        if (!pts_u || !pts_v || pt_count < 2u || pt_count > kMaxTrackPathPts) return -1;
        auto& loop = spline_loops[spline_loop_count];
        loop = SplineLoopDef{};
        loop.parent_part_idx = parent_part_idx;
        loop.template_part_idx = template_part_idx;
        loop.instance_count = instance_count;
        loop.axis_mode = axis_mode;
        loop.phase_signal = phase_signal;
        loop.enabled = 1u;
        loop.lateral_offset_m = lateral_offset_m;
        loop.phase_offset_m = phase_offset_m;
        loop.pitch_offset_rad = pitch_offset_rad;
        loop.instance_scale = inst_scale;
        loop.path.point_count = pt_count;
        for (uint32_t i = 0u; i < pt_count; ++i) {
            loop.path.z[i] = pts_u[i];
            loop.path.y[i] = pts_v[i];
        }
        loop.path.finalize();
        if (loop.path.total_length <= 1e-4f) {
            loop.enabled = 0u;
            return -1;
        }
        return static_cast<int32_t>(spline_loop_count++);
    }

    bool is_spline_loop_template(uint32_t part_idx) const {
        for (uint32_t i = 0u; i < spline_loop_count && i < kMaxSplineLoops; ++i) {
            if (spline_loops[i].enabled && spline_loops[i].template_part_idx == part_idx) return true;
        }
        return false;
    }

    bool validate(uint32_t part_count) const {
        if (channel_count > kMaxAnimChannels || actuator_count > kMaxActuators || spline_loop_count > kMaxSplineLoops)
            return false;
        for (uint32_t i = 0; i < channel_count; ++i) {
            if (channels[i].part_idx >= part_count) return false;
        }
        for (uint32_t i = 0; i < spline_loop_count; ++i) {
            const auto& sl = spline_loops[i];
            if (!sl.enabled) continue;
            if (sl.parent_part_idx >= part_count || sl.template_part_idx >= part_count) return false;
            if (sl.instance_count == 0u || sl.instance_count > kMaxSplineLoopInstances) return false;
            if (sl.path.point_count < 2u || sl.path.point_count > kMaxTrackPathPts || sl.path.total_length <= 1e-4f)
                return false;
        }
        return true;
    }
};

/* Shortest-arc wrapped linear interpolation in [0, period) for smooth high-Hz spline-belt animation. */
inline float lerp_wrap(float prev, float cur, float alpha, float period) {
    if (!isfinite_f(prev) || !isfinite_f(cur) || !isfinite_f(period) || period <= 1e-4f) {
        return isfinite_f(cur) ? cur : 0.0f;
    }
    const float a = clampf(isfinite_f(alpha) ? alpha : 1.0f, 0.0f, 1.0f);
    float d = cur - prev;
    const float half_p = period * 0.5f;
    if (d > half_p) d -= period;
    else if (d < -half_p) d += period;
    return wrap_mod(prev + d * a, period);
}

/* Build a clean 12-point closed stadium loop wrapping two end circles (u_lo, v_lo) -> (u_hi, v_hi).
 * Winding places outward (+Y) normal strictly away from loop interior on top/bottom runs & end arcs:
 *   Top run goes from (u_lo, v_lo) -> (u_hi, v_hi); Bottom run returns from (u_hi, v_hi) -> (u_lo, v_lo). */
inline void build_stadium_loop_12(float u_lo, float v_lo, float u_hi, float v_hi, float radius,
                                  float out_u[12], float out_v[12]) {
    const float du = u_hi - u_lo;
    const float dv = v_hi - v_lo;
    const float len = maxf(1e-4f, sqrtf_fast(du * du + dv * dv));
    const float tu = du / len;
    const float tv = dv / len;
    const float nu = -tv;
    const float nv =  tu;
    auto pt = [&](float cu, float cv, float ca, float sa, int idx) {
        out_u[idx] = cu + (ca * tu + sa * nu) * radius;
        out_v[idx] = cv + (ca * tv + sa * nv) * radius;
    };
    for (int k = 0; k < 6; ++k) {
        const float a = kHalfPi - (static_cast<float>(k) / 5.0f) * kPi;
        pt(u_hi, v_hi, cosf_fast(a), sinf_fast(a), k);
    }
    for (int k = 0; k < 6; ++k) {
        const float a = -kHalfPi - (static_cast<float>(k) / 5.0f) * kPi;
        pt(u_lo, v_lo, cosf_fast(a), sinf_fast(a), 6 + k);
    }
}

struct AnimInputSignals {
    float wheel_speed_l = 0.0f;    /* m/s ground linear speed on left side */
    float wheel_speed_r = 0.0f;    /* m/s ground linear speed on right side */
    float steer_rad = 0.0f;
    float steer_rad_l = 0.0f;      /* Optional Ackermann left front wheel angle (rad) */
    float steer_rad_r = 0.0f;      /* Optional Ackermann right front wheel angle (rad) */
    uint8_t has_ackermann = 0u;
    float live_wheel_radius_m = 0.0f; /* If > 0.05, overrides wheel/roller spin 1/radius dynamically */
    float susp_comp[4] = {0.0f, 0.0f, 0.0f, 0.0f}; /* FL, FR, RL, RR [0..1] */
    float actuator_cmd[kMaxActuators] = {};         /* [-1..+1] rate command */
    float engine_rpm_norm = 0.0f;
    float boost_norm = 0.0f;
    float speed_norm = 0.0f;
    float main_rotor_omega = 0.0f; /* rad/s */
    float tail_rotor_omega = 0.0f; /* rad/s */
    float chain_speed_mps = 0.0f;  /* m/s rock cutter chain belt speed */
    float conveyor_speed_mps = 0.0f; /* m/s transverse spoil conveyor belt speed */
    Vec3 sling_pull_local{0.0f, -1.0f, 0.0f};
};

struct AnimationState {
    float spin_phase[kMaxAnimChannels];
    float actuator_val[kMaxActuators];
    float track_dist_l;
    float track_dist_r;
    float prev_track_dist_l;
    float prev_track_dist_r;
    float osc_clock;
    float hydraulic_load_out; /* Peak instantaneous hydraulic load [0..1] for engine governor surge */

    void reset(const AnimationRigDef& rig) {
        for (uint32_t i = 0; i < kMaxAnimChannels; ++i) spin_phase[i] = 0.0f;
        for (uint32_t i = 0; i < kMaxActuators; ++i) {
            actuator_val[i] = (i < rig.actuator_count) ? rig.actuators[i].default_val : 0.0f;
        }
        track_dist_l = 0.0f;
        track_dist_r = 0.0f;
        prev_track_dist_l = 0.0f;
        prev_track_dist_r = 0.0f;
        osc_clock = 0.0f;
        hydraulic_load_out = 0.0f;
    }

    void snapshot_prev_track() {
        prev_track_dist_l = track_dist_l;
        prev_track_dist_r = track_dist_r;
    }

    void step_and_apply(const AnimationRigDef& rig, const ArrangementDef& arr,
                        const AnimInputSignals& in, float dt, ArrangementPose& io_pose) {
        dt = clampf(dt, 0.0f, 0.05f);
        osc_clock = wrap_mod(osc_clock + dt, 3600.0f);
        if (rig.track_path.total_length > 1e-4f) {
            track_dist_l = wrap_mod(track_dist_l + in.wheel_speed_l * dt, rig.track_path.total_length);
            track_dist_r = wrap_mod(track_dist_r + in.wheel_speed_r * dt, rig.track_path.total_length);
        } else {
            track_dist_l = wrap_mod(track_dist_l + in.wheel_speed_l * dt, 1000.0f);
            track_dist_r = wrap_mod(track_dist_r + in.wheel_speed_r * dt, 1000.0f);
        }

        // Advance rate-limited hydraulic actuators and compute load-sense spike
        float hyd_load = 0.0f;
        for (uint32_t a = 0; a < rig.actuator_count && a < kMaxActuators; ++a) {
            const auto& def = rig.actuators[a];
            const float cmd = clampf(in.actuator_cmd[a], -1.0f, 1.0f);
            const float prev = actuator_val[a];
            const float next = clampf(prev + cmd * def.max_rate_per_s * dt, def.min_val, def.max_val);
            actuator_val[a] = next;
            const float moved = absf(next - prev) / (def.max_rate_per_s * dt + 1e-6f);
            // Pushing against hydraulic relief end-stop also loads the pump!
            const bool relief = (absf(cmd) > 0.25f && moved < 0.05f);
            const float contrib = (relief ? 0.85f : moved) * def.hydraulic_load_weight;
            if (contrib > hyd_load) hyd_load = contrib;
        }
        hydraulic_load_out = exp_smooth(hydraulic_load_out, clampf(hyd_load, 0.0f, 1.0f), 10.0f, dt);

        // Reset local_delta before accumulating channels (multiple channels may target same part, e.g. steer + spin!)
        for (uint32_t i = 0; i < arr.part_count && i < kMaxPartsPerVehicle; ++i) {
            io_pose.local_delta[i] = Transform{};
        }

        auto read_signal = [&](AnimSignal s) -> float {
            switch (s) {
            case AnimSignal::WheelSpeedL: return in.wheel_speed_l;
            case AnimSignal::WheelSpeedR: return in.wheel_speed_r;
            case AnimSignal::SteerAngle: return in.steer_rad;
            case AnimSignal::SuspCompressionFL: return in.susp_comp[0];
            case AnimSignal::SuspCompressionFR: return in.susp_comp[1];
            case AnimSignal::SuspCompressionRL: return in.susp_comp[2];
            case AnimSignal::SuspCompressionRR: return in.susp_comp[3];
            case AnimSignal::Actuator0: return actuator_val[0];
            case AnimSignal::Actuator1: return actuator_val[1];
            case AnimSignal::Actuator2: return actuator_val[2];
            case AnimSignal::Actuator3: return actuator_val[3];
            case AnimSignal::Actuator4: return actuator_val[4];
            case AnimSignal::Actuator5: return actuator_val[5];
            case AnimSignal::EngineRpmNorm: return in.engine_rpm_norm;
            case AnimSignal::BoostNorm: return in.boost_norm;
            case AnimSignal::SpeedNorm: return in.speed_norm;
            case AnimSignal::MainRotorOmega: return in.main_rotor_omega;
            case AnimSignal::TailRotorOmega: return in.tail_rotor_omega;
            case AnimSignal::ChainSpeed: return in.chain_speed_mps;
            case AnimSignal::ConveyorSpeed: return in.conveyor_speed_mps;
            default: return 0.0f;
            }
        };

        for (uint32_t ci = 0; ci < rig.channel_count && ci < kMaxAnimChannels; ++ci) {
            const auto& ch = rig.channels[ci];
            if (ch.part_idx >= arr.part_count) continue;
            auto& d = io_pose.local_delta[ch.part_idx];
            const float sig = read_signal(ch.signal);

            switch (ch.kind) {
            case AnimKind::Spin:
            case AnimKind::TrackRoller: {
                float eff_scale = ch.scale;
                if (ch.kind == AnimKind::Spin && in.live_wheel_radius_m > 0.05f
                    && (ch.signal == AnimSignal::WheelSpeedL || ch.signal == AnimSignal::WheelSpeedR)) {
                    const float sign = (ch.scale < 0.0f) ? -1.0f : 1.0f;
                    eff_scale = sign / in.live_wheel_radius_m;
                }
                spin_phase[ci] = wrap_pi(spin_phase[ci] + sig * eff_scale * dt);
                d.rot = quat_normalize(quat_mul(d.rot, quat_from_axis_angle(ch.axis, spin_phase[ci])));
                break;
            }
            case AnimKind::Steer: {
                float eff_sig = sig;
                if (ch.signal == AnimSignal::SteerAngle && in.has_ackermann != 0u) {
                    if (ch.side < 0) eff_sig = in.steer_rad_l;
                    else if (ch.side > 0) eff_sig = in.steer_rad_r;
                }
                const float angle = clampf(ch.offset + eff_sig * ch.scale, ch.min_clamp, ch.max_clamp);
                d.rot = quat_normalize(quat_mul(d.rot, quat_from_axis_angle(ch.axis, angle)));
                break;
            }
            case AnimKind::HingeActuator:
            case AnimKind::GaugeNeedle: {
                const float angle = clampf(ch.offset + sig * ch.scale, ch.min_clamp, ch.max_clamp);
                d.rot = quat_normalize(quat_mul(d.rot, quat_from_axis_angle(ch.axis, angle)));
                break;
            }
            case AnimKind::Suspension: {
                const float val = clampf(ch.offset + sig * ch.scale, ch.min_clamp, ch.max_clamp);
                d.pos += ch.axis * val;
                break;
            }
            case AnimKind::TrackShoe: {
                const float dist = (ch.side < 0) ? track_dist_l : track_dist_r;
                float sz = 0.0f, sy = 0.0f, pitch = 0.0f;
                rig.track_path.sample(dist + ch.offset, sz, sy, pitch);
                d.pos.z = sz;
                d.pos.y = sy;
                // Rotating +Z toward tangent (0, dy, dz) around +X requires -atan2(dy, dz)
                // so outward (+Y) grouser cleats face away from the track loop on all sides.
                d.rot = quat_normalize(quat_mul(d.rot, quat_from_axis_angle({1.0f, 0.0f, 0.0f}, -pitch)));
                break;
            }
            case AnimKind::Oscillate: {
                const float freq = maxf(6.0f, 12.0f + 36.0f * clampf(sig, 0.0f, 2.0f));
                const float amp = ch.scale * (0.35f + 0.65f * clampf(sig, 0.0f, 2.0f));
                spin_phase[ci] = wrap_pi(spin_phase[ci] + freq * dt);
                d.pos += ch.axis * (sinf_fast(spin_phase[ci] + ch.offset) * amp);
                break;
            }
            case AnimKind::HookRingSwing: {
                const Vec3 p = normalize_or(in.sling_pull_local, {0.0f, -1.0f, 0.0f});
                const float pitch = clampf(atan2f_fast(p.z, -p.y), -0.9f, 0.9f);
                const float roll = clampf(atan2f_fast(-p.x, -p.y), -0.9f, 0.9f);
                d.rot = quat_normalize(quat_mul(d.rot, quat_from_euler_yxz(0.0f, pitch, roll)));
                break;
            }
            default:
                break;
            }
        }

        io_pose.evaluate(arr);
    }
};

} // namespace dt_vf
