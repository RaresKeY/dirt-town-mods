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
constexpr uint32_t kMaxActuators = 4u;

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

    bool validate(uint32_t part_count) const {
        if (channel_count > kMaxAnimChannels || actuator_count > kMaxActuators) return false;
        for (uint32_t i = 0; i < channel_count; ++i) {
            if (channels[i].part_idx >= part_count) return false;
        }
        return true;
    }
};

struct AnimInputSignals {
    float wheel_speed_l = 0.0f;    /* m/s ground linear speed on left side */
    float wheel_speed_r = 0.0f;    /* m/s ground linear speed on right side */
    float steer_rad = 0.0f;
    float live_wheel_radius_m = 0.0f; /* If > 0.05, overrides wheel/roller spin 1/radius dynamically */
    float susp_comp[4] = {0.0f, 0.0f, 0.0f, 0.0f}; /* FL, FR, RL, RR [0..1] */
    float actuator_cmd[kMaxActuators] = {};         /* [-1..+1] rate command */
    float engine_rpm_norm = 0.0f;
    float boost_norm = 0.0f;
    float speed_norm = 0.0f;
    float main_rotor_omega = 0.0f; /* rad/s */
    float tail_rotor_omega = 0.0f; /* rad/s */
    Vec3 sling_pull_local{0.0f, -1.0f, 0.0f};
};

struct AnimationState {
    float spin_phase[kMaxAnimChannels];
    float actuator_val[kMaxActuators];
    float track_dist_l;
    float track_dist_r;
    float osc_clock;
    float hydraulic_load_out; /* Peak instantaneous hydraulic load [0..1] for engine governor surge */

    void reset(const AnimationRigDef& rig) {
        for (uint32_t i = 0; i < kMaxAnimChannels; ++i) spin_phase[i] = 0.0f;
        for (uint32_t i = 0; i < kMaxActuators; ++i) {
            actuator_val[i] = (i < rig.actuator_count) ? rig.actuators[i].default_val : 0.0f;
        }
        track_dist_l = 0.0f;
        track_dist_r = 0.0f;
        osc_clock = 0.0f;
        hydraulic_load_out = 0.0f;
    }

    void step_and_apply(const AnimationRigDef& rig, const ArrangementDef& arr,
                        const AnimInputSignals& in, float dt, ArrangementPose& io_pose) {
        dt = clampf(dt, 1.0f / 240.0f, 0.05f);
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
            case AnimSignal::EngineRpmNorm: return in.engine_rpm_norm;
            case AnimSignal::BoostNorm: return in.boost_norm;
            case AnimSignal::SpeedNorm: return in.speed_norm;
            case AnimSignal::MainRotorOmega: return in.main_rotor_omega;
            case AnimSignal::TailRotorOmega: return in.tail_rotor_omega;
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
                if (in.live_wheel_radius_m > 0.05f
                    && (ch.signal == AnimSignal::WheelSpeedL || ch.signal == AnimSignal::WheelSpeedR)) {
                    const float sign = (ch.scale < 0.0f) ? -1.0f : 1.0f;
                    eff_scale = sign / in.live_wheel_radius_m;
                }
                spin_phase[ci] = wrap_pi(spin_phase[ci] + sig * eff_scale * dt);
                d.rot = quat_normalize(quat_mul(d.rot, quat_from_axis_angle(ch.axis, spin_phase[ci])));
                break;
            }
            case AnimKind::Steer:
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
