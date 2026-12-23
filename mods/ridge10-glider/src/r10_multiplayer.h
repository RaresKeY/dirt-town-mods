#pragma once
// RIDGE 10 Hang Glider — Full 16-Player Co-op Sync Protocol, Remote Interpolation & 16p Avatar Safety.
//
// Designed for seamless coexistence with stock Dirt Town (8p), multiplayer-optimizations (16p),
// vehicle-framework, and qh400-helicopter:
//   - Supports all 16 player slots [0..15] simultaneously (Host = 0, peers = 1..15).
//   - Out-of-band wire opcodes 0xF9 (StateSync, 52 B) & 0xFA (SyncRequest, 8 B) with "RG" magic:
//       * Strictly disjoint from stock 0x00..0x31 (vanilla peers silently ignore > 0x31!)
//       * Strictly disjoint from multiplayer-optimizations 0xF1..0xF2
//       * Strictly disjoint from vehicle-framework 0xF3..0xF8
//   - Star-topology Host relay + direct-P2P deduplication via monotonic (epoch, seq) filter.
//   - Anti-spoofing sender validation, late-join full snapshot sync, disconnect cleanup & 3.5s stale timeout.
//   - Pure freestanding C++20 (zero CRT/STL, host-testable under ASan+UBSan).

#include "r10_flight.h"
#include "r10_math.h"
#include <stddef.h>
#include <stdint.h>

namespace r10_mp {

static constexpr uint32_t kMaxPlayers16 = 16u;
static constexpr uint8_t kOpStateSync = 0xF9u;
static constexpr uint8_t kOpSyncRequest = 0xFAu;
static constexpr uint8_t kProtoVer = 1u;
static constexpr uint16_t kProtoMagic = 0x4752u; // "RG"

static constexpr uint8_t kFlagTriggerDeploy    = 0x01u;
static constexpr uint8_t kFlagTriggerTouchdown = 0x02u;
static constexpr uint8_t kFlagLandedSoft       = 0x04u;
static constexpr uint8_t kFlagSnapshot         = 0x08u;
static constexpr uint8_t kFlagHostRelayed      = 0x10u;

static constexpr uint32_t kSyncIntervalTicks = 2u; // 30 Hz at 60 Hz World::step
static constexpr float kRemoteTimeoutSec = 3.5f;   // Auto-stow stale remote glider if peer silently drops
static constexpr float kMaxDeadReckonSec = 0.25f;

inline bool is_valid_slot(int32_t slot) {
    return slot >= 0 && static_cast<uint32_t>(slot) < kMaxPlayers16;
}

inline bool is_r10_opcode(uint8_t op) {
    return op == kOpStateSync || op == kOpSyncRequest;
}

#pragma pack(push, 1)

struct R10PacketHeader {
    uint8_t opcode;
    uint8_t version;
    uint16_t magic;
};

struct R10StatePacket {
    R10PacketHeader hdr;
    uint8_t player_slot;     // 0..15 authoritative owner slot
    uint8_t phase;           // 0=Stowed, 1=Deploying, 2=Flying
    uint8_t flags;           // kFlag*
    uint8_t deploy_u8;       // 0..255 -> [0..1]
    uint16_t epoch;          // Increments on every deploy or stow transition
    uint16_t seq;            // Monotonic wrapping sequence within epoch
    double pos[3];           // Exact world double position (24 B)
    int16_t vel_q[3];        // Velocity quantized at 1/256 m/s (range +/-127.99 m/s)
    int16_t yaw_q;           // [-pi..+pi] -> [-32767..+32767]
    int16_t pitch_q;         // [-pi/2..+pi/2] -> [-32767..+32767]
    int16_t bank_q;          // [-pi/2..+pi/2] -> [-32767..+32767]
    int8_t weight_pitch_q;   // [-1..+1] -> [-127..+127]
    int8_t weight_roll_q;    // [-1..+1] -> [-127..+127]
    uint8_t stall_u8;        // 0..255 -> [0..1]
    uint8_t lift_g_u8;       // lift_g * 64 -> [0..3.98 G]
};

struct R10SyncRequestPacket {
    R10PacketHeader hdr;
    uint8_t requester_slot;
    uint8_t pad[3];
};

#pragma pack(pop)

static_assert(sizeof(R10PacketHeader) == 4);
static_assert(sizeof(R10StatePacket) == 52);
static_assert(sizeof(R10SyncRequestPacket) == 8);

inline int16_t quant_vel(float v) {
    const float c = r10::clampf(v * 256.0f, -32767.0f, 32767.0f);
    return static_cast<int16_t>(c + (c >= 0.0f ? 0.5f : -0.5f));
}
inline float dequant_vel(int16_t q) {
    return static_cast<float>(q) * (1.0f / 256.0f);
}
inline int16_t quant_angle(float a, float max_abs) {
    const float norm = r10::clampf(a / max_abs, -1.0f, 1.0f) * 32767.0f;
    return static_cast<int16_t>(norm + (norm >= 0.0f ? 0.5f : -0.5f));
}
inline float dequant_angle(int16_t q, float max_abs) {
    return (static_cast<float>(q) / 32767.0f) * max_abs;
}
inline int8_t quant_s8(float v) {
    const float c = r10::clampf(v, -1.0f, 1.0f) * 127.0f;
    return static_cast<int8_t>(c + (c >= 0.0f ? 0.5f : -0.5f));
}
inline float dequant_s8(int8_t q) {
    return static_cast<float>(q) / 127.0f;
}
inline uint8_t quant_u8(float v) {
    return static_cast<uint8_t>(r10::clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}
inline float dequant_u8(uint8_t q) {
    return static_cast<float>(q) / 255.0f;
}

inline bool validate_header(const uint8_t* data, size_t len, uint8_t expected_op, size_t expected_size) {
    if (!data || len != expected_size) return false;
    R10PacketHeader h{};
    __builtin_memcpy_inline(&h, data, sizeof(h));
    return h.opcode == expected_op && h.version == kProtoVer && h.magic == kProtoMagic;
}

inline R10StatePacket encode_state_packet(
    int32_t player_slot,
    const r10::GliderState& g,
    uint16_t epoch,
    uint16_t seq,
    uint8_t flags) {
    R10StatePacket pkt{};
    pkt.hdr = {kOpStateSync, kProtoVer, kProtoMagic};
    pkt.player_slot = static_cast<uint8_t>(is_valid_slot(player_slot) ? player_slot : 0);
    pkt.phase = static_cast<uint8_t>(g.phase);
    pkt.flags = flags;
    pkt.deploy_u8 = quant_u8(g.deploy_t);
    pkt.epoch = epoch;
    pkt.seq = seq;
    pkt.pos[0] = g.pos.x;
    pkt.pos[1] = g.pos.y;
    pkt.pos[2] = g.pos.z;
    pkt.vel_q[0] = quant_vel(g.vel.x);
    pkt.vel_q[1] = quant_vel(g.vel.y);
    pkt.vel_q[2] = quant_vel(g.vel.z);
    pkt.yaw_q = quant_angle(r10::wrap_pi(g.yaw), r10::kPi);
    pkt.pitch_q = quant_angle(g.pitch, r10::kHalfPi);
    pkt.bank_q = quant_angle(g.bank, r10::kHalfPi);
    pkt.weight_pitch_q = quant_s8(g.weight_pitch);
    pkt.weight_roll_q = quant_s8(g.weight_roll);
    pkt.stall_u8 = quant_u8(g.stall_factor);
    pkt.lift_g_u8 = static_cast<uint8_t>(r10::clampf(g.lift_g * 64.0f, 0.0f, 255.0f) + 0.5f);
    return pkt;
}

inline R10SyncRequestPacket encode_sync_request(int32_t requester_slot) {
    R10SyncRequestPacket pkt{};
    pkt.hdr = {kOpSyncRequest, kProtoVer, kProtoMagic};
    pkt.requester_slot = static_cast<uint8_t>(is_valid_slot(requester_slot) ? requester_slot : 0);
    return pkt;
}

// Wrapping modular epoch + sequence monotonicity guard (deduplicates P2P + Host-relayed copies
// and guarantees stale out-of-order UDP packets from an older flight never resurrect a stowed glider).
inline bool accept_epoch_seq(bool has_epoch, uint16_t cur_epoch, uint16_t cur_seq,
                             uint16_t pkt_epoch, uint16_t pkt_seq, bool is_snapshot) {
    if (!has_epoch) return true;
    const int16_t ediff = static_cast<int16_t>(pkt_epoch - cur_epoch);
    if (ediff < 0) return false;
    if (ediff > 0) return true;
    if (is_snapshot && pkt_seq == cur_seq) return false; // Already have exact snapshot
    const int16_t sdiff = static_cast<int16_t>(pkt_seq - cur_seq);
    return sdiff > 0;
}

struct RemoteGliderSlot {
    r10::GliderState glider{};
    r10::Vec3d net_pos{0.0, 0.0, 0.0};
    r10::Vec3 net_vel{0.0f, 0.0f, 0.0f};
    float net_yaw = 0.0f;
    float net_pitch = 0.0f;
    float net_bank = 0.0f;
    float net_weight_pitch = 0.0f;
    float net_weight_roll = 0.0f;
    float net_deploy_t = 0.0f;
    float net_stall = 0.0f;
    float net_lift_g = 1.0f;

    uint16_t last_epoch = 0u;
    uint16_t last_seq = 0u;
    bool has_epoch = false;
    float time_since_rx = 0.0f;

    // Ground height cache for remote ground shadow & AGL (sampled at 15 Hz when near camera)
    float prev_ground_y = 0.0f;
    float last_ground_y = 0.0f;
    bool ground_valid = false;
    uint8_t ground_probe_tick = 0u;

    // Spatial audio one-shot flags consumed once per render frame
    bool pending_deploy_sfx = false;
    bool pending_touchdown_sfx = false;

    void reset_full() {
        glider.reset_stowed();
        net_pos = {};
        net_vel = {};
        net_yaw = net_pitch = net_bank = 0.0f;
        net_weight_pitch = net_weight_roll = 0.0f;
        net_deploy_t = net_stall = 0.0f;
        net_lift_g = 1.0f;
        last_epoch = 0u;
        last_seq = 0u;
        has_epoch = false;
        time_since_rx = 0.0f;
        prev_ground_y = last_ground_y = 0.0f;
        ground_valid = false;
        ground_probe_tick = 0u;
        pending_deploy_sfx = false;
        pending_touchdown_sfx = false;
    }

    void stow_keep_epoch() {
        glider.reset_stowed();
        time_since_rx = 0.0f;
        ground_valid = false;
    }
};

// Packet send callback matching vehicle-framework's transport contract:
//   target_slot >= 0  -> unicast to peer slot
//   target_slot < 0   -> broadcast to all peers != exclude_slot
//   reliable == true  -> lane 0 (reliable ordered); false -> lane 1 (unreliable 30 Hz)
using SendPacketFn = void (*)(int32_t target_slot, int32_t exclude_slot, bool reliable,
                              const uint8_t* data, size_t len, void* user);

struct GliderMpSession {
    int32_t local_slot = 0;
    uint16_t local_epoch = 0u;
    uint16_t local_seq = 0u;
    uint32_t sync_tick_accum = 0u;
    bool sync_requested = false;
    bool any_remote_active = false;
    uint32_t active_remote_count = 0u;
    RemoteGliderSlot remotes[kMaxPlayers16]{};

    SendPacketFn send_fn = nullptr;
    void* send_user = nullptr;

    void reset_session() {
        local_slot = 0;
        local_epoch = 0u;
        local_seq = 0u;
        sync_tick_accum = 0u;
        sync_requested = false;
        any_remote_active = false;
        active_remote_count = 0u;
        for (uint32_t i = 0u; i < kMaxPlayers16; ++i) {
            remotes[i].reset_full();
        }
    }

    void set_local_slot(int32_t slot) {
        if (is_valid_slot(slot)) {
            if (slot != local_slot) {
                remotes[slot].reset_full();
                local_slot = slot;
                recount_active_remotes();
            }
        }
    }

    bool local_is_host() const { return local_slot == 0; }

    void recount_active_remotes() {
        uint32_t n = 0u;
        for (uint32_t i = 0u; i < kMaxPlayers16; ++i) {
            if (static_cast<int32_t>(i) == local_slot) continue;
            if (remotes[i].glider.is_active()) ++n;
        }
        active_remote_count = n;
        any_remote_active = (n > 0u);
    }

    uint32_t total_active_gliders(const r10::GliderState& local_glider) const {
        return active_remote_count + (local_glider.is_active() ? 1u : 0u);
    }

    // Request full snapshot from Host (slot 0) once upon joining a multiplayer world as non-host.
    void maybe_request_late_join_sync() {
        if (sync_requested || local_is_host() || !send_fn) return;
        sync_requested = true;
        const R10SyncRequestPacket req = encode_sync_request(local_slot);
        send_fn(0, -1, true, reinterpret_cast<const uint8_t*>(&req), sizeof(req), send_user);
    }

    // Broadcast local deploy event reliably (increments epoch!).
    void notify_local_deploy(const r10::GliderState& local_glider) {
        ++local_epoch;
        if (local_epoch == 0u) local_epoch = 1u;
        local_seq = 1u;
        sync_tick_accum = 0u;
        if (!send_fn) return;
        const R10StatePacket pkt = encode_state_packet(
            local_slot, local_glider, local_epoch, local_seq, kFlagTriggerDeploy);
        send_fn(-1, local_slot, true, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), send_user);
    }

    // Broadcast local stow / landing event reliably (increments epoch!).
    void notify_local_stow(const r10::GliderState& local_glider, bool landed_soft) {
        ++local_epoch;
        if (local_epoch == 0u) local_epoch = 1u;
        local_seq = 1u;
        sync_tick_accum = 0u;
        if (!send_fn) return;
        const uint8_t flg = static_cast<uint8_t>(kFlagTriggerTouchdown | (landed_soft ? kFlagLandedSoft : 0u));
        const R10StatePacket pkt = encode_state_packet(local_slot, local_glider, local_epoch, local_seq, flg);
        send_fn(-1, local_slot, true, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), send_user);
    }

    // Periodic 30 Hz unreliable flight state broadcast while local glider is active.
    void maybe_send_local_tick(const r10::GliderState& local_glider) {
        if (!local_glider.is_active() || !send_fn) return;
        if (++sync_tick_accum < kSyncIntervalTicks) return;
        sync_tick_accum = 0u;
        ++local_seq;
        if (local_seq == 0u) local_seq = 1u;
        const R10StatePacket pkt = encode_state_packet(local_slot, local_glider, local_epoch, local_seq, 0u);
        send_fn(-1, local_slot, false, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt), send_user);
    }

    // Disconnect / session reset hook (called from ClearPlayerHoldPairs).
    void on_player_disconnected_or_reset(int32_t slot) {
        if (slot < 0) {
            reset_session();
            return;
        }
        if (is_valid_slot(slot)) {
            remotes[slot].reset_full();
            recount_active_remotes();
        }
    }

    // Handle an incoming packet from transport_sender (Peer + 0x08).
    // Returns true iff the packet was a RIDGE 10 packet (consumed cleanly, not passed to stock).
    bool handle_net_packet(int32_t transport_sender, const uint8_t* data, size_t len,
                           const r10::GliderState& local_glider) {
        if (!data || len < sizeof(R10PacketHeader)) return false;
        const uint8_t op = data[0];
        if (!is_r10_opcode(op)) return false;

        // 1) Late-join sync request (0xFA): Host responds with reliable snapshots of all active gliders.
        if (op == kOpSyncRequest) {
            if (!validate_header(data, len, kOpSyncRequest, sizeof(R10SyncRequestPacket))) return false;
            if (!local_is_host() || !send_fn) return true;
            if (!is_valid_slot(transport_sender) || transport_sender == 0) return true;

            if (local_glider.is_active()) {
                const R10StatePacket snap = encode_state_packet(
                    local_slot, local_glider, local_epoch, local_seq, kFlagSnapshot);
                send_fn(transport_sender, -1, true, reinterpret_cast<const uint8_t*>(&snap), sizeof(snap), send_user);
            }
            for (uint32_t i = 0u; i < kMaxPlayers16; ++i) {
                if (static_cast<int32_t>(i) == local_slot || static_cast<int32_t>(i) == transport_sender) continue;
                const auto& r = remotes[i];
                if (!r.glider.is_active()) continue;
                const R10StatePacket snap = encode_state_packet(
                    static_cast<int32_t>(i), r.glider, r.last_epoch, r.last_seq,
                    static_cast<uint8_t>(kFlagSnapshot | kFlagHostRelayed));
                send_fn(transport_sender, -1, true, reinterpret_cast<const uint8_t*>(&snap), sizeof(snap), send_user);
            }
            return true;
        }

        // 2) Glider flight state sync (0xF9).
        if (!validate_header(data, len, kOpStateSync, sizeof(R10StatePacket))) return false;
        R10StatePacket pkt{};
        __builtin_memcpy_inline(&pkt, data, sizeof(pkt));

        if (!is_valid_slot(transport_sender) || !is_valid_slot(static_cast<int32_t>(pkt.player_slot))) return true;
        if (pkt.phase > static_cast<uint8_t>(r10::GliderPhase::Flying)) return true;

        // Validate finite world coordinates (reject malformed/NaN packets before touching state).
        for (int i = 0; i < 3; ++i) {
            if (!r10::isfinite_d(pkt.pos[i]) || pkt.pos[i] < -1.0e7 || pkt.pos[i] > 1.0e7) return true;
        }

        const int32_t owner_slot = static_cast<int32_t>(pkt.player_slot);

        // Strict anti-spoofing: non-host peers may ONLY author packets for their own transport slot;
        // Host (transport_sender == 0) may author its own slot 0 or relay/snapshot slots 1..15.
        if (transport_sender != 0 && owner_slot != transport_sender) return true;
        if (transport_sender == 0 && owner_slot != 0 && (pkt.flags & (kFlagHostRelayed | kFlagSnapshot)) == 0u) return true;

        // Ignore self-echo (e.g. if a peer or Host somehow echoed our own slot back).
        if (owner_slot == local_slot) return true;

        RemoteGliderSlot& slot = remotes[owner_slot];
        const bool is_snapshot = (pkt.flags & kFlagSnapshot) != 0u;
        if (!accept_epoch_seq(slot.has_epoch, slot.last_epoch, slot.last_seq, pkt.epoch, pkt.seq, is_snapshot)) {
            return true; // Stale or duplicate (P2P + Host relay) — drop silently!
        }

        const bool was_active = slot.glider.is_active();
        slot.has_epoch = true;
        slot.last_epoch = pkt.epoch;
        slot.last_seq = pkt.seq;
        slot.time_since_rx = 0.0f;

        const auto next_phase = static_cast<r10::GliderPhase>(pkt.phase);
        if (next_phase == r10::GliderPhase::Stowed) {
            if (was_active && (pkt.flags & kFlagTriggerTouchdown) != 0u) {
                slot.pending_touchdown_sfx = true;
            }
            slot.stow_keep_epoch();
            recount_active_remotes();
        } else {
            slot.net_pos = {pkt.pos[0], pkt.pos[1], pkt.pos[2]};
            slot.net_vel = {dequant_vel(pkt.vel_q[0]), dequant_vel(pkt.vel_q[1]), dequant_vel(pkt.vel_q[2])};
            slot.net_yaw = r10::wrap_pi(dequant_angle(pkt.yaw_q, r10::kPi));
            slot.net_pitch = r10::clampf(dequant_angle(pkt.pitch_q, r10::kHalfPi), -0.85f, 0.65f);
            slot.net_bank = r10::clampf(dequant_angle(pkt.bank_q, r10::kHalfPi), -1.15f, 1.15f);
            slot.net_weight_pitch = r10::clampf(dequant_s8(pkt.weight_pitch_q), -1.0f, 1.0f);
            slot.net_weight_roll = r10::clampf(dequant_s8(pkt.weight_roll_q), -1.0f, 1.0f);
            slot.net_deploy_t = dequant_u8(pkt.deploy_u8);
            slot.net_stall = dequant_u8(pkt.stall_u8);
            slot.net_lift_g = static_cast<float>(pkt.lift_g_u8) * (1.0f / 64.0f);

            slot.glider.phase = next_phase;
            if (!was_active) {
                // First packet of a new flight or late-join snapshot: snap cleanly so there is zero streak!
                slot.glider.pos = slot.net_pos;
                slot.glider.vel = slot.net_vel;
                slot.glider.yaw = slot.net_yaw;
                slot.glider.pitch = slot.net_pitch;
                slot.glider.bank = slot.net_bank;
                slot.glider.weight_pitch = slot.net_weight_pitch;
                slot.glider.weight_roll = slot.net_weight_roll;
                slot.glider.deploy_t = slot.net_deploy_t;
                slot.glider.stall_factor = slot.net_stall;
                slot.glider.lift_g = slot.net_lift_g;
                slot.glider.airspeed_mps = r10::length(slot.net_vel);
                slot.glider.vertical_speed_mps = slot.net_vel.y;
                slot.glider.snap_prev_to_curr();
                if ((pkt.flags & kFlagTriggerDeploy) != 0u && !is_snapshot) {
                    slot.pending_deploy_sfx = true;
                }
            }
            recount_active_remotes();
        }

        // Star-topology Host relay: forward accepted non-host packet to all OTHER peers so peers
        // without direct P2P links still see every player's glider in 16-player co-op!
        if (local_is_host() && transport_sender != 0 && send_fn) {
            R10StatePacket relay = pkt;
            relay.flags |= kFlagHostRelayed;
            const bool reliable = (next_phase == r10::GliderPhase::Stowed)
                               || ((pkt.flags & (kFlagTriggerDeploy | kFlagTriggerTouchdown | kFlagSnapshot)) != 0u);
            send_fn(-1, transport_sender, reliable, reinterpret_cast<const uint8_t*>(&relay), sizeof(relay), send_user);
        }
        return true;
    }

    // Step all active remote gliders at fixed 60 Hz inside World::step (matches engine render_interp_alpha!).
    // Optional terrain_fn queries ground elevation at staggered 15 Hz only for nearby gliders (<= 65 m).
    using TerrainHeightFn = float (*)(double x, double z, float hint_y, void* user);

    void step_remotes_fixed_tick(float fixed_dt, const r10::Vec3d& ref_pos, bool have_ref_pos,
                                 TerrainHeightFn terrain_fn, void* terrain_user) {
        if (!any_remote_active) return;
        fixed_dt = r10::clampf(fixed_dt, 0.001f, 0.05f);
        bool changed_active = false;
        const float pos_k = r10::damp_factor(14.0f, fixed_dt);
        const float ang_k = r10::damp_factor(16.0f, fixed_dt);

        for (uint32_t i = 0u; i < kMaxPlayers16; ++i) {
            if (static_cast<int32_t>(i) == local_slot) continue;
            RemoteGliderSlot& r = remotes[i];
            if (!r.glider.is_active()) continue;

            r.time_since_rx += fixed_dt;
            if (r.time_since_rx >= kRemoteTimeoutSec) {
                r.stow_keep_epoch();
                changed_active = true;
                continue;
            }

            r.glider.snapshot_prev();
            r.prev_ground_y = r.last_ground_y;

            const float lead = r10::minf(r.time_since_rx, kMaxDeadReckonSec);
            const r10::Vec3d target_pos{
                r.net_pos.x + static_cast<double>(r.net_vel.x * lead),
                r.net_pos.y + static_cast<double>(r.net_vel.y * lead),
                r.net_pos.z + static_cast<double>(r.net_vel.z * lead),
            };
            const r10::Vec3 err = target_pos - r.glider.pos;
            if (r10::length_sq(err) > 36.0f) {
                // Large discontinuity (> 6 m): snap cleanly without visual streak
                r.glider.pos = target_pos;
                r.glider.vel = r.net_vel;
                r.glider.yaw = r.net_yaw;
                r.glider.pitch = r.net_pitch;
                r.glider.bank = r.net_bank;
                r.glider.weight_pitch = r.net_weight_pitch;
                r.glider.weight_roll = r.net_weight_roll;
                r.glider.deploy_t = r.net_deploy_t;
                r.glider.stall_factor = r.net_stall;
                r.glider.lift_g = r.net_lift_g;
                r.glider.snap_prev_to_curr();
            } else {
                r.glider.pos.x += static_cast<double>(err.x * pos_k);
                r.glider.pos.y += static_cast<double>(err.y * pos_k);
                r.glider.pos.z += static_cast<double>(err.z * pos_k);
                r.glider.vel = r10::lerpv(r.glider.vel, r.net_vel, pos_k);
                r.glider.yaw = r10::lerp_angle(r.glider.yaw, r.net_yaw, ang_k);
                r.glider.pitch = r10::lerpf(r.glider.pitch, r.net_pitch, ang_k);
                r.glider.bank = r10::lerpf(r.glider.bank, r.net_bank, ang_k);
                r.glider.weight_pitch = r10::lerpf(r.glider.weight_pitch, r.net_weight_pitch, ang_k);
                r.glider.weight_roll = r10::lerpf(r.glider.weight_roll, r.net_weight_roll, ang_k);
                r.glider.deploy_t = r10::lerpf(r.glider.deploy_t, r.net_deploy_t, ang_k);
                r.glider.stall_factor = r10::lerpf(r.glider.stall_factor, r.net_stall, ang_k);
                r.glider.lift_g = r10::lerpf(r.glider.lift_g, r.net_lift_g, ang_k);
            }

            r.glider.airspeed_mps = r10::length(r.glider.vel);
            r.glider.vertical_speed_mps = r.glider.vel.y;
            r.glider.sail_billow_phase += fixed_dt * (2.5f + r.glider.airspeed_mps * 0.35f + r.glider.stall_factor * 14.0f);
            if (r.glider.sail_billow_phase > 1000.0f) r.glider.sail_billow_phase -= 1000.0f;

            // Staggered 15 Hz terrain height query ONLY for nearby remote gliders (for crisp ground shadow!)
            if (terrain_fn) {
                bool near_cam = !have_ref_pos;
                if (have_ref_pos) {
                    const r10::Vec3 d = r.glider.pos - ref_pos;
                    near_cam = (d.x * d.x + d.y * d.y + d.z * d.z) <= (65.0f * 65.0f);
                }
                if (near_cam && ((r.ground_probe_tick++ & 3u) == (i & 3u) || !r.ground_valid)) {
                    const float h = terrain_fn(r.glider.pos.x, r.glider.pos.z,
                                               static_cast<float>(r.glider.pos.y) + 8.0f, terrain_user);
                    if (r10::isfinite_f(h)) {
                        if (!r.ground_valid) r.prev_ground_y = h;
                        r.last_ground_y = h;
                        r.ground_valid = true;
                    }
                }
            }
            if (r.ground_valid) {
                const float feet_y = static_cast<float>(r.glider.pos.y) - r10::GliderState::kPilotFootDropM;
                r.glider.agl_m = r10::maxf(0.0f, feet_y - r.last_ground_y);
            } else {
                r.glider.agl_m = 40.0f;
            }
        }
        if (changed_active) recount_active_remotes();
    }
};

// ============================================================================
// Hardened 8p/16p Avatar Lookup (bounds-checked libstdc++ std::deque<Walker> + slot_table)
// ============================================================================

struct AvatarLookupOffsets {
    uint32_t off_world_walker_pool;
    uint32_t off_world_slot_table;
    uint32_t off_world_first_walker;
    uint32_t off_world_machines;
    uint32_t walker_stride;
    bool vec_size_abi = false;
};

struct ResolvedAvatar {
    void* walker = nullptr;       // Walker* inside std::deque<Walker>
    void* machine = nullptr;      // World::machines[machine_idx] (Machine* / Walker machine proxy)
    size_t walker_idx = 0u;       // 0 .. walker_count - 1
    size_t machine_idx = 0u;      // first_walker + walker_idx
    int32_t player_slot = -1;     // 0..15
};

// Resolve any player slot [0..15] (local or remote) to its Walker* + Machine* safely under both
// stock 8-player and multiplayer-optimizations 16-player layouts. Validates every pointer,
// vector range, and deque node bound BEFORE dereferencing.
inline bool safe_find_avatar_for_slot(
    const void* world,
    const AvatarLookupOffsets& off,
    int32_t target_slot,
    ResolvedAvatar& out) {
    out = {};
    if (!r10::is_aligned_user_ptr(world) || !is_valid_slot(target_slot)
        || off.off_world_walker_pool == 0u || off.off_world_slot_table == 0u || off.walker_stride < 64u) {
        return false;
    }

    const auto* w = static_cast<const uint8_t*>(world);
    const uintptr_t dq_addr  = *reinterpret_cast<const uintptr_t*>(w + off.off_world_walker_pool);
    const uintptr_t slot_beg = *reinterpret_cast<const uintptr_t*>(w + off.off_world_slot_table);
    const uintptr_t slot_second = *reinterpret_cast<const uintptr_t*>(w + off.off_world_slot_table + 8u);
    const size_t first_walker = *reinterpret_cast<const size_t*>(w + off.off_world_first_walker);

    if (!r10::is_aligned_user_ptr(dq_addr) || !r10::is_aligned_user_ptr(slot_beg, 4u)) {
        return false;
    }
    size_t slot_count = 0u;
    if (off.vec_size_abi) {
        slot_count = static_cast<size_t>(slot_second);
    } else {
        if (!r10::is_aligned_user_ptr(slot_second, 4u) || slot_second <= slot_beg) {
            return false;
        }
        slot_count = static_cast<size_t>(slot_second - slot_beg) / sizeof(int32_t);
    }
    if (slot_count == 0u || slot_count > 4096u || first_walker >= slot_count) return false;

    const auto* dq = reinterpret_cast<const uint8_t*>(dq_addr);
    const uintptr_t map_addr = *reinterpret_cast<const uintptr_t*>(dq + 0x00u);
    const size_t map_size    = *reinterpret_cast<const size_t*>(dq + 0x08u);
    const uintptr_t s_cur    = *reinterpret_cast<const uintptr_t*>(dq + 0x10u);
    const uintptr_t s_first  = *reinterpret_cast<const uintptr_t*>(dq + 0x18u);
    const uintptr_t s_last   = *reinterpret_cast<const uintptr_t*>(dq + 0x20u);
    const uintptr_t s_node_a = *reinterpret_cast<const uintptr_t*>(dq + 0x28u);
    const uintptr_t f_cur    = *reinterpret_cast<const uintptr_t*>(dq + 0x30u);
    const uintptr_t f_first  = *reinterpret_cast<const uintptr_t*>(dq + 0x38u);
    const uintptr_t f_node_a = *reinterpret_cast<const uintptr_t*>(dq + 0x48u);

    if (!r10::is_aligned_user_ptr(map_addr) || map_size == 0u || map_size > 4096u) return false;
    if (!r10::is_aligned_user_ptr(s_node_a) || !r10::is_aligned_user_ptr(f_node_a) || f_node_a < s_node_a) return false;
    const uintptr_t map_end_a = map_addr + map_size * sizeof(void*);
    if (map_end_a < map_addr || s_node_a < map_addr || f_node_a >= map_end_a) return false;
    if (!r10::is_aligned_user_ptr(s_cur, 1u) || !r10::is_aligned_user_ptr(s_first, 1u)
        || !r10::is_aligned_user_ptr(s_last, 1u) || s_cur < s_first || s_last < s_cur) return false;
    if (!r10::is_aligned_user_ptr(f_cur, 1u) || !r10::is_aligned_user_ptr(f_first, 1u) || f_cur < f_first) return false;

    const size_t stride = off.walker_stride;
    const size_t buf_elems = (s_last > s_first) ? static_cast<size_t>((s_last - s_first) / stride) : 0u;
    if (buf_elems == 0u || buf_elems > 512u) return false;
    const size_t node_span = static_cast<size_t>((f_node_a - s_node_a) / sizeof(void*));
    if (node_span > 512u) return false;

    size_t count = 0u;
    if (node_span == 0u) {
        if (f_cur <= s_cur) return false;
        count = static_cast<size_t>((f_cur - s_cur) / stride);
    } else {
        const size_t head_elems = static_cast<size_t>((s_last - s_cur) / stride);
        const size_t tail_elems = static_cast<size_t>((f_cur - f_first) / stride);
        count = (node_span - 1u) * buf_elems + head_elems + tail_elems;
    }
    if (count == 0u || count > 512u) return false;

    const size_t slot_avail = slot_count - first_walker;
    const size_t check_count = (count < slot_avail) ? count : slot_avail;
    const size_t start_elem = static_cast<size_t>((s_cur - s_first) / stride);
    const auto* slot_table = reinterpret_cast<const int32_t*>(slot_beg);
    auto* const* s_node = reinterpret_cast<void* const*>(s_node_a);

    // Optional World::machines lookup for Walker's machine pointer
    uintptr_t mbeg = 0u, mend = 0u;
    size_t mcount = 0u;
    if (off.off_world_machines != 0u) {
        mbeg = *reinterpret_cast<const uintptr_t*>(w + off.off_world_machines);
        mend = *reinterpret_cast<const uintptr_t*>(w + off.off_world_machines + 8u);
        if (r10::is_aligned_user_ptr(mbeg)) {
            if (off.vec_size_abi) {
                mcount = static_cast<size_t>(mend);
            } else if (r10::is_aligned_user_ptr(mend) && mend > mbeg) {
                mcount = static_cast<size_t>(mend - mbeg) / sizeof(void*);
            }
            if (mcount > 4096u) mcount = 0u;
        }
    }

    for (size_t i = 0u; i < check_count; ++i) {
        const size_t m_idx = first_walker + i;
        if (slot_table[m_idx] != target_slot) continue;
        const size_t total_off = start_elem + i;
        const size_t node_off = total_off / buf_elems;
        const size_t elem_off = total_off % buf_elems;
        if (node_off > node_span) return false;
        if (s_node_a + node_off * sizeof(void*) >= map_end_a) return false;
        const uintptr_t node_buf = (node_off == 0u)
            ? s_first
            : reinterpret_cast<uintptr_t>(s_node[node_off]);
        if (!r10::is_aligned_user_ptr(node_buf, 1u)) return false;
        const uintptr_t walker_addr = node_buf + elem_off * stride;
        if (!r10::is_aligned_user_ptr(walker_addr, 8u)) return false;

        out.walker = reinterpret_cast<void*>(walker_addr);
        out.walker_idx = i;
        out.machine_idx = m_idx;
        out.player_slot = target_slot;
        if (m_idx < mcount) {
            void* cand = reinterpret_cast<void* const*>(mbeg)[m_idx];
            if (r10::is_aligned_user_ptr(cand)) out.machine = cand;
        }
        return true;
    }
    return false;
}

// Safely decode incoming raw packet vector bytes across both {begin, end, cap} and
// 27601761+ {data, size, cap} ABIs. Bounded by max_bytes to guard against corrupt lengths.
inline bool resolve_net_packet_bytes(
    const void* begin,
    const void* end_or_size,
    bool vec_size_abi,
    size_t max_bytes,
    const uint8_t*& out_data,
    size_t& out_len) {
    out_data = nullptr;
    out_len = 0u;
    if (!begin) return false;
    size_t len = 0u;
    if (vec_size_abi) {
        len = static_cast<size_t>(reinterpret_cast<uintptr_t>(end_or_size));
    } else {
        const uintptr_t b = reinterpret_cast<uintptr_t>(begin);
        const uintptr_t e = reinterpret_cast<uintptr_t>(end_or_size);
        if (e <= b) return false;
        len = static_cast<size_t>(e - b);
    }
    if (len == 0u || len > max_bytes) return false;
    out_data = static_cast<const uint8_t*>(begin);
    out_len = len;
    return true;
}

} // namespace r10_mp
